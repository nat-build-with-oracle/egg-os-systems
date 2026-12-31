#include "door.h"
#include "sha256.h"                                            // of ../../net-boot-pi/src
#include "json.h"
#include "monitor.h"
#include "state.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stb_image.h"

enum { SESSIONS = 6, KEY = 48, HEAD = 16 << 10, BODY = 2 << 20, ANSWER = 24 << 20 };

struct session {                                               // one browser of one agent. The browser program does one call at a time for each
    char key[KEY];
    bool modern;                                               // MCP of 2026-07-28: the key travels in the arguments, not in a header
    int busy;
    bool look;                                                 // something may look different now
    bool full;                                                 // it has a page, which takes memory
    int64_t last;
};
static struct session sessions[SESSIONS];
static int table;                                              // held for moments only

// Works with threads and with tasks that take turns
static void hold(int *lock) { while (__atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE)) pause_ms(2); }
static void release(int *lock) { __atomic_store_n(lock, 0, __ATOMIC_RELEASE); }

struct bytes { char *at; size_t n, room; };
static bool add(struct bytes *b, const char *from, size_t n, size_t most)
{
    if (b->n + n > most) return false;
    if (b->n + n + 1 > b->room) {
        const size_t room = (b->n + n + 1) * 3 / 2 + 4096;
        char *at = realloc(b->at, room);
        if (!at) return false;
        b->at = at, b->room = room;
    }
    memcpy(b->at + b->n, from, n);
    b->n += n;
    b->at[b->n] = 0;
    return true;
}

// ---- HTTP

static bool same(const char *a, const char *b, size_t n)       // letters large or small
{
    for (size_t i = 0; i < n; i++)
        if ((a[i] | (a[i] >= 'A' && a[i] <= 'Z' ? 32 : 0)) != b[i]) return false;
    return true;
}

static bool header(const char *head, const char *name, char *to, size_t size)       // name: small letters. The head ends with a 0
{
    const size_t n = strlen(name);
    *to = 0;
    for (const char *p = strstr(head, "\r\n"); p && p[2]; p = strstr(p + 2, "\r\n")) {
        const char *line = p + 2;
        if (strlen(line) <= n || line[n] != ':' || !same(line, name, n)) continue;
        for (line += n + 1; *line == ' ' || *line == '\t'; line++);
        size_t m = strcspn(line, "\r\n");
        while (m && (line[m - 1] == ' ' || line[m - 1] == '\t')) m--;
        if (m >= size) m = size - 1;
        memcpy(to, line, m), to[m] = 0;
        return true;
    }
    return false;
}

static void answer(struct wire *w, const char *status, const char *more, const char *text)
{
    char head[400];
    const int n = snprintf(head, sizeof head, "HTTP/1.1 %s\r\nContent-Type: text/plain\r\nContent-Length: %zu\r\n%sConnection: close\r\n\r\n", status, strlen(text), more);
    if (wire_write(w, head, (size_t)n)) wire_write(w, text, strlen(text));
}

static bool read_head(struct wire *w, struct bytes *in, size_t *end)           // until the empty line. in: also what came behind it
{
    char some[4096];
    const int64_t until = now_ms() + 10000;
    while (now_ms() < until) {
        const long n = wire_read(w, some, sizeof some, 2000);
        if (n == -2) continue;
        if (n <= 0 || !add(in, some, (size_t)n, HEAD + sizeof some) || memchr(some, 0, (size_t)n)) return false;
        const char *stop = strstr(in->at, "\r\n\r\n");
        if (stop) return *end = (size_t)(stop - in->at) + 4, *end <= HEAD;
        if (in->n > HEAD) return false;
    }
    return false;
}

static bool more(struct wire *w, struct bytes *in)
{
    char some[8192];
    const long n = wire_read(w, some, sizeof some, 10000);
    return n > 0 && add(in, some, (size_t)n, BODY + HEAD * 4);
}

// The body behind the head, into "body". false: something is wrong with it
static bool read_body(struct wire *w, struct bytes *in, size_t at, const char *head, struct bytes *body)
{
    char value[32], *stop;
    if (header(head, "transfer-encoding", value, sizeof value)) {
        if (!same(value, "chunked", 8)) return false;
        for (;;) {
            char *line;
            while (!(line = strstr(in->at + at, "\r\n"))) if (!more(w, in)) return false;
            const unsigned long n = strtoul(in->at + at, &stop, 16);
            if (stop == in->at + at || n > BODY) return false;
            at = (size_t)(line - in->at) + 2;
            while (in->n < at + n + 2) if (!more(w, in)) return false;
            if (!add(body, in->at + at, n, BODY)) return false;
            at += n;
            if (!n) return true;                               // a trailer would be read and thrown away
            if (memcmp(in->at + at, "\r\n", 2)) return false;
            at += 2;
        }
    }
    const unsigned long n = header(head, "content-length", value, sizeof value) ? strtoul(value, &stop, 10) : 0;
    if (n > BODY || (*value && *stop)) return false;
    while (in->n < at + n) if (!more(w, in)) return false;
    return add(body, in->at + at, n, BODY);
}

static bool right(const char *is)                              // takes as long for every wrong token
{
    struct sha256 s;
    uint8_t sum[32], wrong = 0;
    sha256_begin(&s), sha256_more(&s, is, strlen(is)), sha256_end(&s, sum);
    for (size_t i = 0; i < sizeof sum; i++) wrong |= sum[i] ^ state->pass[i];
    return state->has_pass && !wrong;
}

static struct json result_of(const struct bytes *all)          // of an answer: plain JSON, or the last event of a stream
{
    const char *body = all->at ? strstr(all->at, "\r\n\r\n") : NULL;
    if (!body) return (struct json){ 0 };
    body += 4;
    for (const char *p = body; (p = strstr(p, "data: ")); p += 6)
        if (p == body || p[-1] == '\n') body = p + 6;
    return json_member(json_whole(body, (size_t)(all->at + all->n - body)), "result");
}

// ---- sessions

static struct session *find(const char *key)                   // with the table held
{
    for (int i = 0; i < SESSIONS && *key; i++)
        if (!strcmp(sessions[i].key, key)) return &sessions[i];
    return NULL;
}

static void count(void)
{
    int n = 0;
    for (int i = 0; i < SESSIONS; i++) n += *sessions[i].key != 0;
    state->sessions = n;
    changed();
}

static bool call(const char *request, size_t n, struct bytes *out)             // of our own
{
    struct wire *b = wire_to_browser();
    char some[8192];
    long got = -1;
    if (!b) return false;
    if (wire_write(b, request, n))
        while ((got = wire_read(b, some, sizeof some, 40000)) > 0)
            if (!add(out, some, (size_t)got, ANSWER)) got = -1;
    wire_close(b);
    return !got && out->n;
}

static void close_session(const char *key)
{
    char request[400];
    struct bytes out = { 0 };
    const int n = snprintf(request, sizeof request, "DELETE /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer %s\r\nMcp-Session-Id: %s\r\nConnection: close\r\n\r\n", state->token, key);
    call(request, (size_t)n, &out);
    free(out.at);
}

static bool plain(const char *key)                             // goes into our own requests
{
    const size_t n = strlen(key);
    return n && n < KEY && strspn(key, "0123456789ABCDEFabcdef-") == n;
}

// A new browser. If there are too many, the one that was quiet for the longest time goes: each may need some ten MB
static void begin(const char *key, bool modern)
{
    char gone[KEY] = "";
    if (!plain(key)) return;
    hold(&table);
    struct session *s = find(key);
    if (!s) {
        for (int i = 0; i < SESSIONS; i++) {
            struct session *o = &sessions[i];
            if (!*o->key) { s = o; break; }
            if (!__atomic_load_n(&o->busy, __ATOMIC_ACQUIRE) && (!s || o->last < s->last)) s = o;
        }
        if (s) {
            strcpy(gone, s->key);
            memset(s, 0, sizeof *s);
            strcpy(s->key, key);
            s->modern = modern;
        }
    }
    if (s) s->last = now_ms();
    release(&table);
    if (!s || *gone) close_session(s ? gone : key);
    if (*gone) say("DOOR: too many agents, the quietest one lost its browser");
    count();
}

// The agent with a page that was quiet for the longest time gives its browser up. Never the one with the key "but", and never the last one. false: there is none
static bool make_room(const char *but, int left)
{
    char gone[KEY] = "";
    int n = 0;
    hold(&table);
    struct session *s = NULL;
    for (int i = 0; i < SESSIONS; i++) {
        struct session *o = &sessions[i];
        if (!*o->key) continue;
        n++;
        if (o->full && strcmp(o->key, but) && !__atomic_load_n(&o->busy, __ATOMIC_ACQUIRE) && (!s || o->last < s->last)) s = o;
    }
    if (s && n > 1) strcpy(gone, s->key), memset(s->key, 0, KEY), s->look = s->full = false;
    release(&table);
    if (!*gone) return false;
    close_session(gone);
    say("DOOR: %d MB left, the quietest agent lost its browser", left);
    count();
    pause_ms(1500);                                            // until its memory is back
    return true;
}

void door_guard(void)                                          // for what grows without a call. Before a page is loaded, my_turn() has made room
{
    enum { SHORT = 72 };
    for (;; pause_ms(250)) {
        const int left = free_mb();
        if (left < SHORT) make_room("", left);
    }
}

// ---- one page is loaded at a time: that is what 512 MB carry. The others wait, the first one first

static int64_t line_of[32], last_number;                       // who waits or loads, by number
static bool loads(const char *tool) { return !strcmp(tool, "goto") || !strcmp(tool, "search") || !strcmp(tool, "click") || !strcmp(tool, "press"); }

static void my_turn_ends(int place)
{
    hold(&table);
    line_of[place] = 0;
    release(&table);
}

static int my_turn(const char *key, struct wire *w)            // the place in the line; -1: it took too long, or who asked has gone
{
    enum { ROOM = 130, WAIT = 60000 };                         // MB: a long page takes up to that much while it loads
    const int64_t until = now_ms() + WAIT;
    int place = -1;
    hold(&table);
    for (int i = 0; i < 32 && place < 0; i++) if (!line_of[i]) place = i;
    if (place >= 0) line_of[place] = ++last_number;
    release(&table);
    if (place < 0) return -1;
    for (;; pause_ms(20)) {
        bool first = true;
        hold(&table);
        for (int i = 0; i < 32; i++) first &= !line_of[i] || line_of[i] >= line_of[place];
        release(&table);
        if (first) break;
        if (now_ms() > until || wire_gone(w)) return my_turn_ends(place), -1;
    }
    for (int i = 0, left; i < SESSIONS && (left = free_mb()) < ROOM && make_room(key, left); i++) {}
    return place;
}

static void end(const char *key)
{
    hold(&table);
    struct session *s = find(key);
    if (s) memset(s->key, 0, KEY), s->look = false;            // "busy" stays with who holds it
    release(&table);
    if (s) count();
}

void door_forget(void)
{
    hold(&table);
    for (int i = 0; i < SESSIONS; i++) memset(sessions[i].key, 0, KEY), sessions[i].look = false;
    release(&table);
    state->page = false;
    *state->title = *state->url = *state->did = 0;
    monitor_page(NULL, 0, 0);
    count();
}

static struct session *take(const char *key)                   // waits until nobody uses this browser
{
    const int64_t until = now_ms() + 70000;
    do {
        hold(&table);
        struct session *s = find(key);
        const bool mine = s && !__atomic_exchange_n(&s->busy, 1, __ATOMIC_ACQUIRE);
        if (mine) s->last = now_ms();
        release(&table);
        if (!s || mine) return s;
        pause_ms(10);
    } while (now_ms() < until);
    return NULL;
}

static void give_back(struct session *s, bool look)
{
    s->last = now_ms();
    if (look && *s->key) s->look = true;
    __atomic_store_n(&s->busy, 0, __ATOMIC_RELEASE);
}

// ---- pictures

static int value64(char c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
}

static bool show(struct json result)                           // a screenshot's result
{
    struct json image = { 0 }, item;
    for (int i = 0; (item = json_item(json_member(result, "content"), i)).at; i++)
        if (json_is(json_member(item, "mimeType"), "image/png")) image = json_member(item, "data");
    if (!image.at || *image.at != '"') return false;
    uint8_t *png = malloc((size_t)(image.end - image.at));
    size_t n = 0;
    unsigned bits = 0, have = 0;
    if (!png) return false;
    for (const char *p = image.at + 1; p < image.end - 1; p++) {
        const int v = value64(*p);
        if (v < 0) continue;                                   // "\/" is allowed in JSON, "=" ends it
        bits = bits << 6 | (unsigned)v, have += 6;
        if (have >= 8) have -= 8, png[n++] = (uint8_t)(bits >> have);
    }
    int w = 0, h = 0, parts = 0;
    uint8_t *px = NULL;
    if (stbi_info_from_memory(png, (int)n, &w, &h, &parts) && w > 0 && h > 0 && w <= 4096 && h <= 4096) px = stbi_load_from_memory(png, (int)n, &w, &h, &parts, 3);
    free(png);
    if (!px) return false;
    monitor_page(px, w, h);
    free(px);
    state->page = true;
    changed();
    return true;
}

static bool own_tool(const struct session *s, const char *tool, struct bytes *out)
{
    char body[600], request[1200], more[200];
    int n;
    if (s->modern) {
        n = snprintf(body, sizeof body, "{\"jsonrpc\":\"2.0\",\"id\":\"monitor\",\"method\":\"tools/call\",\"params\":{\"name\":\"%s\",\"arguments\":{\"browser\":\"%s\"},\"_meta\":{"
            "\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\",\"io.modelcontextprotocol/clientInfo\":{\"name\":\"monitor\",\"version\":\"1\"},"
            "\"io.modelcontextprotocol/clientCapabilities\":{}}}}", tool, s->key);
        snprintf(more, sizeof more, "MCP-Protocol-Version: 2026-07-28\r\nMcp-Method: tools/call\r\nMcp-Name: %s\r\n", tool);
    } else {
        n = snprintf(body, sizeof body, "{\"jsonrpc\":\"2.0\",\"id\":\"monitor\",\"method\":\"tools/call\",\"params\":{\"name\":\"%s\",\"arguments\":{}}}", tool);
        snprintf(more, sizeof more, "Mcp-Session-Id: %s\r\n", s->key);
    }
    n = snprintf(request, sizeof request, "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer %s\r\nContent-Type: application/json\r\n"
        "Accept: application/json, text/event-stream\r\n%sContent-Length: %d\r\nConnection: close\r\n\r\n%s", state->token, more, n, body);
    return n < (int)sizeof request && call(request, (size_t)n, out);
}

static void readable(char *url)                                // %E0%B9%81 becomes the letter that it stands for. What is below 0x80 stays as it is
{
    char *to = url;
    for (const char *p = url; *p; p++) {
        unsigned v;
        if (*p == '%' && p[1] >= '8' && sscanf(p + 1, "%2x", &v) == 1 && v >= 0x80) *to++ = (char)v, p += 2;
        else *to++ = *p;
    }
    *to = 0;
}

static void where(struct json result)                          // the text of "tabs": the open one is "* NUMBER ADDRESS TITLE"
{
    char text[4000];
    json_text(json_member(json_item(json_member(result, "content"), 0), "text"), text, sizeof text);
    char *p = strstr(text, "* ");
    if (!p || !(p = strchr(p + 2, ' '))) return;
    p[strcspn(p, "\n")] = 0;
    char *title = strchr(++p, ' ');
    if (title) *title++ = 0;
    p[strcspn(p, "?#")] = 0;                                   // what stands behind these may be a secret, and a monitor is for everybody in the room
    snprintf(state->url, sizeof state->url, "%s", p);
    readable(state->url);
    snprintf(state->title, sizeof state->title, "%s", title ? title : "");
    changed();
}

void door_paint(void)
{
    for (;;) {
        char key[KEY] = "";
        int64_t newest = 0;
        hold(&table);
        for (int i = 0; i < SESSIONS; i++) {
            const struct session *s = &sessions[i];
            if (s->look && *s->key && s->last > newest && now_ms() - s->last > 150) strcpy(key, s->key), newest = s->last;
        }
        release(&table);
        struct session *s = *key ? take(key) : NULL;
        if (!s) {
            pause_ms(50);
            continue;
        }
        s->look = false;
        const int64_t from = now_ms();
        struct bytes tabs = { 0 }, shot = { 0 };
        if (own_tool(s, "tabs", &tabs)) where(result_of(&tabs));
        const bool good = own_tool(s, "screenshot", &shot);
        give_back(s, false);
        if (good && show(result_of(&shot))) say("MONITOR: %s after %d ms", state->url, (int)(now_ms() - from));
        else say("MONITOR: no picture");
        free(tabs.at), free(shot.at);
    }
}

// ---- a visit

static bool only_looks(const char *tool)
{
    static const char *const list[] = { "cookies", "elements", "extract", "find", "forms", "html", "links", "markdown", "screenshot", "structured_data", "tree" };
    for (size_t i = 0; i < sizeof list / sizeof *list; i++)
        if (!strcmp(tool, list[i])) return true;
    return false;
}

static bool pass(const char *head, size_t line, const struct bytes *body, struct wire *b)      // the request, to the browser
{
    static const char *const ours[] = { "host:", "connection:", "content-length:", "transfer-encoding:", "expect:", "keep-alive:", "upgrade:", "authorization:" };
    struct bytes out = { 0 };
    char more[240];
    bool good = add(&out, head, line, HEAD * 2);
    for (const char *p = head + line; good && *p && *p != '\r';) {
        const size_t n = strcspn(p, "\n") + 1;
        bool skip = false;
        for (size_t i = 0; i < sizeof ours / sizeof *ours; i++) skip |= n > strlen(ours[i]) && same(p, ours[i], strlen(ours[i]));
        if (!skip) good = add(&out, p, n, HEAD * 2);
        p += n;
    }
    const int n = snprintf(more, sizeof more, "Host: 127.0.0.1\r\nAuthorization: Bearer %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n", state->token, body->n);
    good = good && add(&out, more, (size_t)n, HEAD * 2) && wire_write(b, out.at, out.n) && (!body->n || wire_write(b, body->at, body->n));
    free(out.at);
    return good;
}

static void visit(struct wire *w, const char *from, struct bytes *in, struct bytes *body, struct bytes *out)
{
    size_t end_of_head;
    char value[256], key[KEY], tool[40] = "", method[40] = "";
    if (!read_head(w, in, &end_of_head)) return;
    char *head = malloc(end_of_head + 1);
    if (!head) return;
    memcpy(head, in->at, end_of_head), head[end_of_head] = 0;

    const bool given = header(head, "authorization", value, sizeof value) && same(value, "bearer ", 7);
    if (!given || !right(value + 7)) {
        snprintf(state->warning, sizeof state->warning, "%s: %s knocked at the door and was not let in", given ? "WRONG TOKEN" : "NO TOKEN", from);
        state->warning_until = now_ms() + 20000;
        changed();
        say("DOOR: %s from %s", given ? "WRONG TOKEN" : "NO TOKEN", from);
        pause_ms(300);
        answer(w, "401 Unauthorized", "WWW-Authenticate: Bearer\r\n", "The token is missing or wrong.\n");
        free(head);
        return;
    }
    if (header(head, "expect", value, sizeof value)) wire_write(w, "HTTP/1.1 100 Continue\r\n\r\n", 25);
    if (!read_body(w, in, end_of_head, head, body)) {
        answer(w, "400 Bad Request", "", "This request is broken or too long.\n");
        free(head);
        return;
    }
    const struct json request = json_whole(body->at ? body->at : "", body->n), params = json_member(request, "params");
    json_text(json_member(request, "method"), method, sizeof method);
    if (!strcmp(method, "tools/call")) json_text(json_member(params, "name"), tool, sizeof tool);
    header(head, "mcp-session-id", key, sizeof key);
    if (!*key) json_text(json_member(json_member(params, "arguments"), "browser"), key, sizeof key);

    const int place = loads(tool) ? my_turn(key, w) : -1;
    if (loads(tool) && place < 0) {                            // as the result of the tool, so that the agent can read it
        const struct json id = json_member(request, "id");
        char text[500], more[600];
        const int n = snprintf(text, sizeof text, "{\"jsonrpc\":\"2.0\",\"id\":%.*s,\"result\":{\"isError\":true,\"content\":[{\"type\":\"text\",\"text\":"
            "\"Busy: other agents load pages on this small board. Nothing was done. Try again in a few seconds.\"}]}}", id.at && id.end - id.at < 100 ? (int)(id.end - id.at) : 4, id.at && id.end - id.at < 100 ? id.at : "null");
        const int h = snprintf(more, sizeof more, "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s", n, text);
        wire_write(w, more, (size_t)h);
        say("DOOR: busy, %s %s was not done", from, tool);
        free(head);
        return;
    }
    struct session *s = *tool && *key ? take(key) : NULL;
    const int64_t began = now_ms();
    struct wire *b = wire_to_browser();
    char some[8192];
    long n = -1;
    bool there = true;
    if (*tool) {
        snprintf(state->agent, sizeof state->agent, "%s", from);
        snprintf(state->did, sizeof state->did, "%s \xe2\x80\xa6", tool);
        changed();
    }
    if (b && pass(head, strcspn(head, "\n") + 1, body, b)) {
        const int64_t until = now_ms() + 75000;
        while (there && now_ms() < until) {
            n = wire_read(b, some, sizeof some, 500);
            if (n == -2) { there = !wire_gone(w); continue; }  // who asked has gone away: closing the other side stops the call
            if (n <= 0) break;
            there = wire_write(w, some, (size_t)n) && add(out, some, (size_t)n, ANSWER);
        }
    }
    if (b) wire_close(b);
    const bool told = out->n, unknown = told && !strncmp(out->at, "HTTP/1.1 404", 12);
    const struct json result = result_of(out);
    if (place >= 0) my_turn_ends(place);
    if (s && place >= 0) s->full = true;
    if (s) give_back(s, told && !only_looks(tool));
    if (*tool) {
        snprintf(state->did, sizeof state->did, "%s  %d.%d s", tool, (int)(now_ms() - began) / 1000, (int)(now_ms() - began) / 100 % 10);
        changed();
        const struct json wrong = json_member(result, "isError");
        say("DOOR: %s %s %d ms%s", from, tool, (int)(now_ms() - began), !told ? ", no answer" : wrong.at && *wrong.at == 't' ? ", with an error" : "");
    }
    if (!told && there) answer(w, "503 Service Unavailable", "Retry-After: 3\r\n", "The browser on this board does not answer. It starts again by itself: try once more in a few seconds, with a new session.\n");

    if (told && !strcmp(method, "initialize")) {
        char *stop = strstr(out->at, "\r\n\r\n");
        if (stop) stop[2] = 0;                                 // the head alone
        if (stop && header(out->at, "mcp-session-id", key, sizeof key)) begin(key, false);
    } else if (told && *tool && !s) {                          // MCP of 2026-07-28: the first call makes the browser, and its text begins with the key
        char text[KEY + 16];
        json_text(json_member(json_item(json_member(result, "content"), 0), "text"), text, sizeof text);
        if (!strncmp(text, "browser=", 8)) {
            text[strcspn(text, "\n")] = 0;
            begin(text + 8, true);
            if ((s = take(text + 8))) s->full = place >= 0, give_back(s, !only_looks(tool));
        }
    } else if (told && *key && (unknown || !strncmp(head, "DELETE ", 7))) end(key);
    free(head);
}

void door_visit(struct wire *w, const char *from)
{
    struct bytes in = { 0 }, body = { 0 }, out = { 0 };
    visit(w, from, &in, &body, &out);
    wire_close(w);
    free(in.at), free(body.at), free(out.at);
}
