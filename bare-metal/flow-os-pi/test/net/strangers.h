// What the one who means harm does. Part of net.cpp
static u32 invented(void) { return 0x0A000064 + rnd(150); }    // an address in our network that nobody has
static void sends(struct frame f, unsigned from, std::initializer_list<int> bytes, bool checksums = true)      // with these bytes from there on
{
    for (int b : bytes) f.b[from++] = (u8)b;
    if (checksums) { fix_ip(&f); if (g16(f.b + 16) == f.n - 14) fix_inner(&f); }
    send(f);
}

// Opens a connection; its numbers are in flows[i] then
static struct flow *opens(unsigned i, u32 from, unsigned port, unsigned window = 65535, const void *options = "", unsigned bytes = 0)
{
    struct flow *w = &flows[i];
    *w = { from, port, rnd(0xFFFFFFFF), 0 };
    for (unsigned k = 0; k < 500 && !w->ack; k++) {
        if (k % 100 == 0) send(tcp(from, port, w->seq, 0, SYN, "", 0, window, options, bytes));
        round();
    }
    if (!w->ack) stop("nobody opens");
    send(tcp(from, port, w->seq, w->ack, ACK, "", 0, window));
    return w;
}
static void says(struct flow *w, const char *text, int flags = ACK | PSH, unsigned window = 65535)
{
    send(tcp(w->from, w->port, w->seq, w->ack, flags, text, strlen(text), window));
    w->seq += strlen(text);
}

static void print(const Reader &r)
{
    printf("  port %u: %u bytes, room %u, stops after %u for %u ms, mss %u%s%s%s%s\n", r.port, r.bytes, r.room, r.pause_after, r.pause_for, r.mss, r.keeps ? ", keeps" : "",
        r.lazy ? ", lazy" : "", r.half ? ", half" : "", r.says_open ? "" : ", does not say when there is room again");
}
static void all_kinds(unsigned many, unsigned lost, unsigned messy)
{
    static Reader r[8];
    unsigned unlucky = 0;                                      // the same thing lost six times in a row; or his question, for the 20 seconds that the Pi waits
    loss = lost; mess = messy;
    for (unsigned i = 0; i < many; ) {
        for (Reader &v : r) {
            v = Reader();
            v.room = one_in(3) ? 65535 : one_in(2) ? 1460 + rnd(6000) : 200 + rnd(1400);
            v.mss = one_in(2) ? 1460 : one_in(2) ? 536 : 100 + rnd(1300);
            if (one_in(2)) { v.pause_after = rnd(5000); v.pause_for = rnd(lost ? 3000 : 20000); }
            v.keeps = !one_in(3); v.lazy = one_in(2); v.half = one_in(4); v.early = one_in(4); v.says_open = !one_in(3);
            v.start(rnd(7900));
            i++;
        }
        for (unsigned k = 0; k < 8; k++) readers[k] = &r[k];
        u64 start = now;
        for (bool all = false; !all; ) {
            round();
            all = true;
            for (Reader &v : r) {
                if (lost && !v.gone && now - start > (v.wrong && v.empty ? 20000000 : 115000000) && ++unlucky <= many / 100) v.gone = true, v.wrong = 0;
                all &= v.gone;
                if (v.wrong || (!v.gone && now - start > 115000000)) { print(v); stop(v.wrong ? v.wrong : v.done ? "the Pi does not hang up" : "the page does not come"); }
            }
        }
        memset(readers, 0, sizeof readers);
    }
    loss = mess = 0;
}

// The Pi opens a connection to this server, sends what it takes, and waits for the answer. Returns what Connect or the rest said.
// off, on: at these milliseconds the cable gets pulled out, and put in again
static int calls(Server &to, unsigned seconds, unsigned off = 0, unsigned on = 0)
{
    static unsigned next = 100;
    if (!to.me) to.me = ROUTER + 50;
    to.port = 9000 + next++ % 100;
    server_there = &to;
    Caller::done = false; Caller::heard = 0; Caller::result = 0;
    new Caller(net, to);
    for (u64 start = now; !Caller::done && !to.wrong; ) {
        round();
        link = !off || now - start < off * 1000ull || now - start > on * 1000ull;
        if (now - start > seconds * 1000000ull) stop("the Pi's own call does not end");
    }
    link = true;
    for (unsigned i = 0; i < 100 && !Caller::result && !to.all && !to.wrong; i++) rounds(1000);         // the Pi has hung up already, but the rest is still on its way
    if (to.wrong) stop(to.wrong);
    rounds(3000);
    return Caller::result;
}
static void long_way(unsigned lost, unsigned messy, bool busy)
{
    static Server s;
    u64 worst = 0, all = 0;
    unsigned unlucky = 0;
    for (unsigned i = 0; i < 25; i++) {
        s = Server();
        s.takes = 100000 + rnd(400000); s.answers = 1 + rnd(3000);
        s.room = one_in(3) ? 3000 + rnd(9000) : 65535; s.mss = one_in(3) ? 536 : 1460;
        if (one_in(3)) { s.pause_after = rnd(90000); s.pause_for = rnd(20000); }
        s.keeps = !one_in(4); s.lazy = one_in(2); s.says_open = !one_in(4); s.with_syn = one_in(4);
        loss = lost; mess = messy; chaos = busy;
        u64 start = now;
        int r = calls(s, 1000);
        if (r && lost && !s.got) { i--; if (++unlucky > 3) stop("it cannot open a connection"); continue; }       // the knock was lost twice
        loss = mess = 0; chaos = false;
        all += now - start;
        if (talk) printf("  %u bytes, room %u, mss %u, pause %u%s%s%s: %lu ms, without anything new for %lu ms\n", s.takes, s.room, s.mss, s.pause_for,
            s.keeps ? "" : ", drops", s.lazy ? ", lazy" : "", s.says_open ? "" : ", silent", (unsigned long)(now - start) / 1000 - 3000, (unsigned long)s.longest / 1000);
        if (r) { printf("  %d after %u of %u bytes, room %u, mss %u, pause %u%s%s%s\n", r, s.got, s.takes, s.room, s.mss, s.pause_for,
            s.keeps ? "" : ", drops", s.lazy ? ", lazy" : "", s.says_open ? "" : ", silent"); stop("the Pi could not send everything"); }
        if (!s.all || Caller::heard != s.answers) stop("not everything came");
        if (s.longest > worst) worst = s.longest;
    }
    if (talk) printf("  the longest time without anything new: %lu ms; all of them: %lu ms\n", (unsigned long)worst / 1000, (unsigned long)all / 1000);
    if (lost && !messy && all > 1000000000) stop("it takes too long");           // 550 to 700 seconds as it is; 1300, when each loss waits for the clock
}

static int cannot_call(void)                                   // a server behind the router
{
    static Server s;
    s = Server(); s.me = 0xC0000205; s.takes = 100; s.answers = 10;
    return calls(s, 100);
}

struct known_one { const char *name; void (*run)(void); };
static const struct known_one list[] = {
    { "a packet that says it is 0 bytes long", [] {
        sends(echo(ROUTER), 16, { 0, 0 });
        sends(echo(ROUTER), 16, { 0, 20 });
        sends(echo(ROUTER), 16, { 0, 19 });
    } },
    { "a TCP option of length 0", [] { send(tcp(ROUTER, 1111, 1, 0, SYN, "", 0, 9999, "\x05\0\0\0", 4)); } },
    { "a TCP header that says it is longer or shorter than it is", [] {
        for (int size = 0; size < 16; size++) sends(tcp(ROUTER, 1112 + size, 1, 0, SYN), 46, { size << 4 });
        struct flow *w = opens(0, ROUTER, 1200);
        for (int size = 0; size < 16; size++) sends(tcp(ROUTER, 1200, w->seq, w->ack, ACK), 46, { size << 4 });
    } },
    { "pings from 60 addresses that nobody has", [] { for (u32 i = 0; i < 60; i++) { send(echo(0x0A000064 + i)); round(); } } },
    { "100,000 pings from one such address", [] {
        for (unsigned i = 0; i < 1000; i++) { for (unsigned k = 0; k < 100; k++) send(echo(0x0A0000C8)); round(); }
        if (peak > normal + (20 << 20)) stop("they cost more than 20 MB");
    } },
    { "100,000 pings of a kind that does not exist", [] { for (unsigned i = 0; i < 1000; i++) { for (unsigned k = 0; k < 100; k++) send(echo(ROUTER, 1)); round(); } } },
    { "a connection that is opened and broken off, 20,000 times", [] {
        for (unsigned i = 0; i < 20000; i++) {
            send(tcp(ROUTER, 1300, i * 99, 0, SYN));
            send(tcp(ROUTER, 1300, i * 99 + 1, 0, RST));
            round();
        }
    } },
    { "3000 who knock and say nothing more", [] {
        for (unsigned i = 0; i < 3000; i++) { send(tcp(ROUTER + 2 + i % 90, 3000 + i, i, 0, SYN)); round(i % 4 ? 100 : 2000); }
        peace(60);
    } },
    { "1200 who ask for a page, never read it, and are gone", [] {
        for (unsigned i = 0; i < 1200; i++) {
            struct flow *w = opens(0, ROUTER + 2 + i % 90, 3000 + i, 0);
            says(w, "GET /8000 HTTP/1.1\r\n\r\n", ACK | PSH, 0);
            rounds(20, 10000);
        }
        peace(120);
    } },
    { "1200 who ask for a page, hang up, never read it, and are gone", [] {
        for (unsigned i = 0; i < 1200; i++) {
            struct flow *w = opens(0, ROUTER + 2 + i % 90, 3000 + i, 0);
            says(w, "GET /8000 HTTP/1.1\r\n\r\n", ACK | PSH | FIN, 0);
            rounds(20, 10000);
        }
        peace(120);
    } },
    { "60 who never read their page, and say all the time that they are still there", [] {
        for (unsigned i = 0; i < 60; i++) {
            struct flow *w = opens(i, ROUTER + 2 + i, 3000 + i, 0);
            says(w, "GET /8000 HTTP/1.1\r\n\r\n", ACK | PSH | (i % 2 ? FIN : 0), 0);
            w->seq += i % 2;
            rounds(20);
        }
        for (unsigned i = 0; i < 150; i++) {
            rounds(50, 20000);
            for (unsigned k = 0; k < 60; k++) if (flows[k].port) send(tcp(flows[k].from, flows[k].port, flows[k].seq, flows[k].ack, ACK, "", 0, 0));
        }
        if (live > normal + 60000) stop("it still waits for them");
    } },
    { "1200 who read their page, say yes to its end, and never hang up", [] {
        for (unsigned i = 0; i < 1200; i++) {
            struct flow *w = opens(0, ROUTER + 2 + i % 90, 3000 + i);
            says(w, "GET /1000 HTTP/1.1\r\n\r\n");
            for (unsigned k = 0; k < 20; k++) {
                u32 had = w->ack;
                round(10000);
                if (w->ack != had) send(tcp(w->from, w->port, w->seq, w->ack, ACK));
            }
        }
        peace(60);
        if (live > normal + 60000) stop("it still waits for them");
    } },
    { "60 who knock with addresses that nobody has, and then a visitor", [] {
        for (u32 i = 0; i < 60; i++) { send(tcp(0x0A000064 + i, 1000 + i, i, 0, SYN)); round(); }
    } },
    { "30 knocks, each with the message that this one cannot be reached, and then 8 visitors at once", [] {
        for (u32 i = 0; i < 30; i++) {
            struct frame of = ip(address, 0x0A000064 + i, IPPROTO_TCP, "\0\x50\0\0\0\0\0\0", 8);
            p16(of.b + 36, 1000 + i);
            u8 b[36] = { 3, 1 };
            memcpy(b + 8, of.b + 14, 28);
            send(tcp(0x0A000064 + i, 1000 + i, i, 0, SYN));
            send(ip(ROUTER, address, IPPROTO_ICMP, b, sizeof b));
            if (i % 10 == 9) rounds(20);
        }
        static Visitor v[8];
        for (unsigned k = 0; k < 8; k++) { v[k] = Visitor(); v[k].start(500 + k); visitors[k] = &v[k]; }
        rounds(5000);
        memset(visitors, 0, sizeof visitors);
        for (Visitor &one : v) if (one.wrong || one.at != Visitor::DONE) stop(one.wrong ? one.wrong : "no page came");
    } },
    { "messages that nobody can be reached, while pages are on their way", [] {
        static Reader r[8];
        for (unsigned turn = 0; turn < 20; turn++) {
            for (unsigned k = 0; k < 8; k++) {
                r[k] = Reader();
                r[k].room = 3000; r[k].pause_after = 100; r[k].pause_for = 3000; r[k].keeps = r[k].says_open = true; r[k].early = r[k].lazy = r[k].half = false;
                r[k].start(7000);
                readers[k] = &r[k];
            }
            for (unsigned i = 0; i < 8000; i++) {
                round();
                if (i % 50 || i < 10) continue;
                for (Reader &v : r) {
                    struct frame of = ip(address, v.from, IPPROTO_TCP, "\0\x50\0\0\0\0\0\0", 8);      // what the Pi is said to have sent
                    p16(of.b + 36, v.port);
                    u8 b[36] = { (u8)(one_in(3) ? 11 : one_in(2) ? 12 : 3), (u8)rnd(6) };
                    memcpy(b + 8, of.b + 14, 28);
                    send(ip(one_in(2) ? v.from : (u32)ROUTER, address, IPPROTO_ICMP, b, sizeof b));
                }
            }
            for (Reader &v : r) if (v.wrong || !v.gone) stop(v.wrong ? v.wrong : "the page does not come");
            memset(readers, 0, sizeof readers);
        }
    } },
    { "somebody breaks off, and asks again from the same port at once", [] {
        for (unsigned i = 0; i < 200; i++) {
            static Visitor v;
            struct flow *w = opens(0, ROUTER + 9, 1400);
            if (i % 2) { says(w, "GET /8000 HTTP/1.1\r\n\r\n"); rounds(rnd(4)); }
            send(tcp(w->from, w->port, w->seq, w->ack, RST | ACK));
            flows[0].port = 0;
            v = Visitor();
            v.start(1000 + i, false, 1400);
            visitors[0] = &v;
            for (unsigned k = 0; k < 3000 && v.at != Visitor::DONE && !v.wrong; k++) round();
            visitors[0] = 0;
            if (v.wrong || v.at != Visitor::DONE) stop(v.wrong ? v.wrong : "no page came");
            rounds(20);
            v.leave();
            rounds(20);
        }
    } },
    { "a door that gets closed while many knock", [] {
        for (unsigned i = 0; i < 300; i++) {
            new Door(net);
            rounds(500);
            for (unsigned k = 0; k < 6; k++) { flows[k] = { ROUTER + 2 + k, 5000 + i, rnd(0xFFFFFFFF), 0 }; send(tcp(flows[k].from, 5000 + i, flows[k].seq, 0, SYN, "", 0, 65535, "", 0, 81)); }
            rounds(1000);
            for (unsigned k = 0; k < 6; k++) if (flows[k].ack && k % 3) send(tcp(flows[k].from, 5000 + i, flows[k].seq, flows[k].ack, k % 3 == 1 ? RST : ACK, "", 0, 65535, "", 0, 81));
            rounds(100);
            knocks = 0;
            flows[0] = { ROUTER + 2, 5500 + i, 77, 0 };
            send(tcp(ROUTER + 2, 5500 + i, 77, 0, SYN, "", 0, 65535, "", 0, 81));
            rounds(20);
            if (knocks) stop("somebody opens, but the door is closed");
        }
        memset(flows, 0, sizeof flows);
        peace(130);
        if (live > normal + 60000) stop("the doors are still there");
    } },
    { "their time is over, while packets come from them, and interrupts come at any time", [] {
        for (unsigned turn = 0; turn < 12; turn++) {
            for (unsigned i = 0; i < 60; i++) {
                struct flow *w = opens(i, ROUTER + 2 + i, 3000 + 100 * turn + i, 0);
                says(w, "GET /3000 HTTP/1.1\r\n\r\n", ACK | PSH, 0);
            }
            chaos = true;
            for (unsigned i = 0; i < 6400; i++) {              // 128 seconds: it gives up after 120
                round(20000);
                for (struct flow &w : flows) if (w.port && (i > 5800 || i % 100 == 0)) send(tcp(w.from, w.port, w.seq, w.ack, ACK, "", 0, 0));
            }
            chaos = false;
            memset(flows, 0, sizeof flows);
        }
    } },
    { "1100 who hang up together with the Pi, and go on saying yes", [] {
        static struct flow held[1100];
        for (unsigned i = 0; i < 1600; i++) {
            if (i < 1100) {
                struct flow *w = opens(0, ROUTER + 2 + i % 90, 3000 + i);
                says(w, "GET /1000 HTTP/1.1\r\n\r\n");
                rounds(15);
                send(tcp(w->from, w->port, w->seq, w->ack, ACK));              // to the page; the Pi hangs up then
                rounds(5);
                send(tcp(w->from, w->port, w->seq, w->ack - 1, ACK | FIN));    // has not heard that yet
                rounds(5);
                held[i] = { w->from, w->port, w->seq + 1, w->ack };
            } else rounds(25);
            for (unsigned k = i % 100; k < 1100 && k <= i; k += 100) send(tcp(held[k].from, held[k].port, held[k].seq, held[k].ack, ACK));
        }
        must(visit());
    } },
    { "a second SYN that wants small packets, while a page waits, with an old number", [] {
        struct flow *w = opens(0, ROUTER, 1500, 100);
        u32 first = w->seq - 1;
        says(w, "GET /8000 HTTP/1.1\r\n\r\n", ACK | PSH, 100);
        rounds(200);
        send(tcp(ROUTER, 1500, first, w->ack, SYN, "", 0, 65535, "\x02\x04\0\x40", 4));
        send(tcp(ROUTER, 1500, first, w->ack, SYN | ACK, "", 0, 65535, "\x02\x04\0\x40", 4));
        send(tcp(ROUTER, 1500, w->seq, w->ack, ACK, "", 0, 65535, "\x02\x04\0\x40", 4));
        rounds(10);
        send(tcp(ROUTER, 1500, w->seq, w->ack, ACK));
        rounds(100);
    } },
    { "pings from an address that stands for all", [] {
        answers = 0;
        for (u32 who : { 0xFFFFFFFFu, 0x0A0000FFu, 0xE0000001u, 0xEFFFFFFAu }) for (unsigned i = 0; i < 10; i++) { send(echo(who)); round(); }
        rounds(20);
        if (answers) stop("the Pi answers to all");
    } },
    { "a second SYN that wants small packets, while a page waits", [] {
        struct flow *w = opens(0, ROUTER, 1500, 100);
        says(w, "GET /8000 HTTP/1.1\r\n\r\n", ACK | PSH, 100);
        rounds(200);
        send(tcp(ROUTER, 1500, w->seq, w->ack, SYN, "", 0, 65535, "\x02\x04\0\x40", 4));
        rounds(10);
        send(tcp(ROUTER, 1500, w->seq, w->ack, ACK));
    } },
    { "a router that answers to the address it offers, and not to all as it was asked to", [] {
        for (auto how : { TO_ALL, TO_ONE, TO_ONE }) {
            answers_go = how;
            link = false; peace(8); link = true;
            for (unsigned i = 0; i < 3000 && net->IsRunning(); i++) round();
            if (net->IsRunning()) stop("the Pi did not ask for an address again");
            for (unsigned i = 0; i < 1000 && !net->IsRunning(); i++) round();
            if (!net->IsRunning()) stop("no address after one second");
            must(visit());
        }
    } },
    { "200,000 datagrams for the DHCP client in one second", [] {
        for (unsigned i = 0; i < 1000; i++) { for (unsigned k = 0; k < 200; k++) send(udp(ROUTER, address, 67, 68, "?", 1)); round(); }
        if (peak > normal + (20 << 20)) stop("they cost more than 20 MB");
    } },
    { "a new address, while a packet waits for its way", [] {
        send(echo(0x0A0000C8));
        rounds(20);
        u8 other[] = { 10, 0, 0, 3 };
        net->GetConfig()->SetIPAddress(other);
        rounds(4000);
        u8 first[] = { 10, 0, 0, 2 };
        net->GetConfig()->SetIPAddress(first);
    } },
    { "somebody who asks and hangs up in one packet still gets his page", [] { for (unsigned i = 0; i < 50; i++) must(visit(3000, 5, true)); } },
    { "the answer to a knock gets lost: the second one is answered", [] {
        send(tcp(ROUTER, 1600, 5, 0, SYN));
        rounds(5);
        flows[0] = { ROUTER, 1600, 5, 0 };
        knocks = 0;
        send(tcp(ROUTER, 1600, 5, 0, SYN));
        rounds(20);
        if (!knocks) stop("it is not");
    } },
    { "the network port takes nothing for an hour", [] {
        send(echo(ROUTER));                                    // so that the Pi knows the way there
        rounds(20);
        stuck = true;
        for (unsigned i = 0; i < 180000; i++) { if (i < 60000) send(echo(ROUTER)); round(20000); }
        if (peak > normal + (20 << 20)) stop("that costs more than 20 MB");
        stuck = false;
    } },
    { "frames come faster than anybody can look at them", [] {
        endless = echo(ROUTER);
        rounds(300);
        endless.n = 0;
    } },
    { "connections that are broken off do not disturb others", [] {
        for (unsigned i = 0; i < 1500; i++) {
            static Visitor v;
            v = Visitor();
            v.start(6000);
            visitors[0] = &v;
            u32 one[4];
            for (unsigned k = 0; k < 4; k++) send(tcp(ROUTER + 60 + k, 20000 + i, one[k] = rnd(1u << 31), 0, SYN));
            rounds(1 + i % 3);
            for (unsigned k = 0; k < 4; k++) send(tcp(ROUTER + 60 + k, 20000 + i, one[k] + 1, 0, RST | (k & 1 ? ACK : 0)));
            for (unsigned t = 0; t < 8000 && v.at != Visitor::DONE && !v.wrong; t++) round();
            visitors[0] = 0;
            if (v.wrong || v.at != Visitor::DONE) stop(v.wrong ? v.wrong : "a page does not come");
            if (i % 20 == 0) peace(3);
        }
    } },
    { "pages that are broken off do not disturb others", [] {
        for (unsigned i = 0; i < 600; i++) {
            struct flow *w[3];
            for (unsigned k = 0; k < 3; k++) w[k] = opens(k, ROUTER + 60 + k, 20000 + i, 65535);
            static Visitor v;
            v = Visitor();
            v.start(6000);
            visitors[0] = &v;
            for (unsigned k = 0; k < 3; k++) says(w[k], "GET /8000 HTTP/1.1\r\n\r\n");
            rounds(i % 4);
            for (unsigned k = 0; k < 3; k++) send(tcp(w[k]->from, w[k]->port, w[k]->seq, 0, RST));
            for (unsigned t = 0; t < 8000 && v.at != Visitor::DONE && !v.wrong; t++) round();
            visitors[0] = 0;
            if (v.wrong || v.at != Visitor::DONE) stop(v.wrong ? v.wrong : "a page does not come");
            if (i % 10 == 0) peace(3);
        }
    } },
    { "one frame of ten gets lost: the pages come, and no connection breaks", [] {
        unsigned again = 0;
        loss = 10;
        for (unsigned i = 0; i < 400; i++) {
            const char *wrong = visit(5000, 100);
            if (wrong && strcmp(wrong, "the page does not come") && strcmp(wrong, "nobody opens")) stop(wrong);
            again += !!wrong;                                  // six losses in a row, one page of 3000: a browser asks again, too
        }
        loss = 0;
        if (again > 2) stop("too many pages did not come");
    } },
    { "the answer to a knock gets lost: a piece of the page that gets lost later is sent again after a second or two", [] {
        struct flow *w = &flows[0];
        *w = { ROUTER + 9, 1601, 5, 0 };
        send(echo(w->from));                                   // so that the Pi knows the way there
        rounds(20);
        send(tcp(w->from, w->port, 5, 0, SYN));
        loss = 100; rounds(4000);
        loss = 0; send(tcp(w->from, w->port, 5, 0, SYN));
        rounds(20);
        const u32 opened = w->ack;
        if (!opened) stop("nobody opens");
        w->seq = 6;
        says(w, "GET /5000 HTTP/1.1\r\n\r\n");
        loss = 100; rounds(100);
        loss = 0;
        u64 start = now;
        while (w->ack == opened && now - start < 60000000) round();
        char s[40];
        snprintf(s, sizeof s, "it took %lu seconds", (now - start) / 1000000);
        if (now - start > 3000000) stop(s);
    } },
    { "somebody takes only a part of a packet: the rest comes again, and it is the right one", [] {
        struct flow *w = opens(0, ROUTER, 1700, 1460);
        u32 begins = w->ack;
        says(w, "GET /4000 HTTP/1.1\r\n\r\n", ACK | PSH, 1460);
        rounds(50);
        u32 all = w->ack - begins;
        send(tcp(ROUTER, 1700, w->seq, begins + 1, ACK));
        rounds(20);
        w->ack = 0;
        rounds(3000);
        if (all < 100) stop("no page came");
    } },
    { "another device has this address now", [] {
        send(echo(ROUTER + 70));                               // now the Pi knows its way
        rounds(20);
        send(arp(1, ROUTER + 70, address, ROUTER + 71));
        rounds(5);
        send(echo(ROUTER + 70));
        for (unsigned i = 0; i < 20; i++) {
            pass(1000);
            CScheduler::Get()->Yield();
            struct frame f;
            while (take(from_pi, &f)) if (f.b[13] == 0 && f.b[23] == IPPROTO_ICMP && g32(f.b + 30) == ROUTER + 70) {
                if (g32(f.b + 2) != ROUTER + 71) stop("the answers still go to the old one");
                return;
            }
        }
        stop("no answer");
    } },
    { "100,000 wrong signposts", [] {
        for (unsigned i = 0; i < 100000; i++) {
            u8 p[8 + 28] = { 5, 1, 0, 0, 10, 0, 0, (u8)(3 + i % 200), 0x45 };
            p[8 + 9] = IPPROTO_UDP;
            p32(p + 8 + 12, address);
            p32(p + 8 + 16, 0x50000000 + i * 7);
            send(ip(ROUTER, address, IPPROTO_ICMP, p, sizeof p));
            if (i % 100 == 99) round();
        }
    } },
    { "100,000 frames of a kind that has no number", [] {
        struct frame f = echo(ROUTER);
        p16(f.b + 12, 0);
        for (unsigned i = 0; i < 1000; i++) { for (unsigned k = 0; k < 100; k++) send(f); round(); }
        if (peak > normal + (20 << 20)) stop("they cost more than 20 MB");
    } },
    { "100,000 frames for the door keeper of the Wi-Fi, who looks only now and then", [] {
        net->GetLinkLayer()->EnableReceiveRaw(0x888E);
        struct frame f = echo(ROUTER);
        p16(f.b + 12, 0x888E);
        for (unsigned i = 0; i < 1000; i++) { for (unsigned k = 0; k < 100; k++) send(f); round(); }
        if (peak > normal + (20 << 20)) stop("they cost more than 20 MB");
        u8 b[FRAME_BUFFER_SIZE];
        unsigned n = 0, all = 0;
        while (net->GetLinkLayer()->ReceiveRaw(b, &n)) if (n != f.n - 14) stop("a frame of a wrong length"); else all++;
        if (!all) stop("he gets none at all");
        rounds(10);
        while (net->GetLinkLayer()->ReceiveRaw(b, &n)) ;
    } },
    { "60,000 single bytes after the request, for a worker that reads no more", [] {
        for (unsigned c = 0; c < 2; c++) {
            struct flow *w = opens(c, ROUTER + 2 + c, 5000 + c);
            says(w, "GET /8000 HTTP/1.1\r\n\r\n");
            rounds(20);
            for (u32 i = 0, seq = w->seq; i < 60000; i++) { send(tcp(w->from, w->port, seq + i, w->ack, ACK, "x", 1)); if (i % 60 == 59) round(); }
        }
        if (peak > normal + (20 << 20)) stop("they cost more than 20 MB");
    } },
    { "60,000 single bytes behind a hole", [] {
        for (unsigned c = 0; c < 2; c++) {
            struct flow *w = opens(c, ROUTER + 2 + c, 5100 + c);
            for (u32 i = 0, seq = w->seq; i < 60000; i++) { send(tcp(w->from, w->port, seq + 1 + i, w->ack, ACK, "x", 1)); if (i % 60 == 59) round(); }
        }
        if (peak > normal + (20 << 20)) stop("they cost more than 20 MB");
    } },
    { "300 who ask, go on talking in single bytes, and never read the answer", [] {
        for (unsigned i = 0; i < 300; i++) {
            struct flow *w = opens(0, ROUTER + 2 + i % 90, 3000 + i, 0);
            says(w, "GET /3000 HTTP/1.1\r\n\r\n", ACK | PSH, 0);
            for (unsigned part = 0; part < 3; part++) {        // before the Pi has answered, after that, and behind a hole
                for (unsigned k = 0; k < 60; k++) says(w, "x", ACK | PSH, 0);
                rounds(50);
                w->seq += part;
            }
        }
        if (peak > normal + (12 << 20)) stop("they cost more than 12 MB");
    } },
    { "a lease without a router, from a server in another network", [] {
        server = 0xC0000201; no_way = true;
        link = false; peace(8); link = true;                   // the Pi asks for an address again
        peace(2000);                                           // and after 1800 seconds for more time
        server = ROUTER; no_way = false;
        peace(3600);
    } },
    { "another router: the DHCP server says so when the Pi asks for more time", [] {
        for (auto how : { TO_ONE, TO_ALL }) {
            answers_go = how;
            way_out += 7;
            peace(2000);                                       // it asks after 1800 seconds
            send(echo(0xC0000205));                            // from another network
            rounds(100);
            if (went_to != way_out) stop(how == TO_ALL ? "the Pi does not listen when the answer goes to all" : "the Pi still sends everything to the old one");
        }
        way_out = ROUTER;
    } },
    { "a DHCP server that names strange times, or only some of them", [] {
        static const u32 times[][3] = { { 3600, 0, 1800 }, { 3600, 0, 900 }, { 3600, 3000, 2000 }, { 3600, 9999, 0 }, { 3600, 3500, 0 }, { 3600, 0, 9999 }, { 0xFFFFFFFF }, { 1 } };
        for (auto &t : times) {
            lease = t[0], renew = t[1], rebind = t[2];
            link = false; peace(8); link = true;               // the Pi asks for an address again
            peace(60);
            if (!net->IsRunning()) stop("the Pi takes no address from it");
            unsigned before = asked_first + asked_more;
            peace(4000);
            unsigned asked = asked_first + asked_more - before;
            if (talk) printf("  %u, %u, %u s: in 4000 seconds the Pi asks %u times\n", lease, renew, rebind, asked);
            if (asked > (lease == 1 ? 450 : 6)) stop("the Pi asks for more time all the time");
        }
        lease = 3600, renew = rebind = 0;
        link = false; peace(8); link = true;
        peace(200);
    } },
    { "the cable is out for a minute, and then it is in another network", [] {
        answers_go = TO_ONE;
        for (unsigned when : { 600, 1770 }) {                  // seconds after the Pi has got more time. After 1800 it asks again
            for (unsigned i = 0, was = asked_more; i < 400000 && asked_more == was; i++) round(20000);
            peace(when);
            unsigned was = asked_first;
            link = false; peace(60); link = true;
            strange_net = deaf = true;                         // nobody has the old addresses there
            peace(30);
            strange_net = deaf = false;
            if (asked_first == was) stop(when == 600 ? "the Pi goes on with its old address" : "the Pi goes on with its old address, because the cable was out just when it wanted more time");
            peace(30);
            if (!net->IsRunning()) stop("no address any more");
        }
        answers_go = ANYHOW;
    } },
    { "ARP: the answer comes when the Pi has just given up waiting for it", [] {
        for (unsigned i = 0; i < 50; i++) {
            u32 who = 0x0A000064 + i;
            send(echo(who));
            round();
            pass(799000);
            send(arp(2, who, address, who));                   // in the port already, when the timer rings
            pass(2000);
            round();
            rounds(5);
        }
    } },
    { "readers of all kinds: small windows, closed ones, requests in changing pieces, early and late ends", [] {
        all_kinds(400, 0, 0);
    } },
    { "readers of all kinds, and frames get lost, or come late or twice", [] {
        all_kinds(400, 8, 8);
    } },
    { "readers of all kinds, and one frame of ten arrives damaged", [] {
        damage = 10;
        all_kinds(200, 2, 0);
        damage = 0;
    } },
    { "readers of all kinds, frames get lost, or come late or twice, and interrupts come at any time", [] {
        chaos = true;
        all_kinds(200, 3, 5);
        chaos = false;
    } },
    { "readers of all kinds, a tenth of a second away, and frames get lost, or come late", [] {
        far = 50;
        all_kinds(200, 5, 5);
        far = 0;
    } },
    { "somebody who never has room for more than 200 bytes gets his page without waiting", [] {
        static Reader r;
        r = Reader();
        r.room = 200; r.pause_for = 0; r.keeps = r.says_open = true; r.early = r.lazy = r.half = false;
        r.start(7900);
        readers[0] = &r;
        u64 start = now;
        while (!r.gone && !r.wrong && now - start < 10000000) round();
        readers[0] = 0;
        if (r.wrong || !r.gone) stop(r.wrong ? r.wrong : "it takes longer than 10 seconds");
    } },
    { "the same knock twice: both get the same answer", [] {
        for (unsigned i = 0; i < 30; i++) {
            flows[0] = { ROUTER, 1610 + i, 5, 0 };
            send(tcp(ROUTER, 1610 + i, 5, 0, SYN));
            rounds(20);
            u32 first = flows[0].ack;
            send(tcp(ROUTER, 1610 + i, 5, 0, SYN));
            rounds(20);
            if (flows[0].ack != first) stop("the second one opens another connection");
            send(tcp(ROUTER, 1610 + i, 6, 0, RST));
            must(visit());
        }
    } },
    { "the same port again, after the page", [] {
        for (unsigned i = 0; i < 60; i++) {
            static Visitor v;
            v = Visitor();
            v.start(3000, false, 1650);
            visitors[0] = &v;
            unsigned t = 0;
            while (t < 5000 && v.at != Visitor::DONE && !v.wrong) round(), t++;
            rounds(i % 9 * 400 + 5);
            visitors[0] = 0;
            if (v.wrong || v.at != Visitor::DONE) stop(v.wrong ? v.wrong : "a page does not come");
            if (t > 900) stop("he has to knock again");
        }
    } },
    { "a window that was closed is open again, and nobody has heard of it", [] {
        for (unsigned room : { 300, 1000, 3000 }) {
            static Reader v;
            v = Reader();
            v.room = room; v.pause_after = 1; v.pause_for = 5000;
            v.keeps = true; v.lazy = v.half = v.early = v.says_open = false;
            v.start(5000);
            readers[0] = &v;
            for (u64 start = now; !v.done && !v.wrong && now - start < 60000000; ) round();
            readers[0] = 0;
            if (v.wrong || !v.done) { print(v); stop(v.wrong ? v.wrong : "the rest of the page never comes"); }
        }
    } },
    { "somebody reads nothing for 100 seconds, and says all the time that he is still there", [] {
        struct flow *w = opens(0, ROUTER + 5, 1710, 500);
        says(w, "GET /5000 HTTP/1.1\r\n\r\n", ACK | PSH, 500);
        rounds(200);
        u32 before = w->ack;
        for (unsigned i = 0; i < 1000; i++) { rounds(100); send(tcp(w->from, w->port, w->seq, w->ack, ACK, "", 0, 0)); }
        if (w->ack - before > 2) stop("it sends into a closed window");
        send(tcp(w->from, w->port, w->seq, w->ack, ACK, "", 0, 65535));
        for (unsigned i = 0; i < 3000 && w->ack - before < 4000; i++) { round(); if (i % 20 == 0) send(tcp(w->from, w->port, w->seq, w->ack, ACK, "", 0, 65535)); }
        if (w->ack - before < 4000) stop("the rest does not come any more");
    } },
    { "the last yes comes at the moment when the clock for sending again rings", [] {
        for (unsigned i = 0; i < 20; i++) {
            struct flow *w = opens(0, ROUTER + 6, 1720 + i, 1460);
            u32 from = w->ack;
            says(w, "GET /5000 HTTP/1.1\r\n\r\n", ACK | PSH, 1460);
            rounds(20 + i);
            for (unsigned k = 0; k < 40 && w->ack - from < 5000; k++) {
                u32 most = w->ack;
                send(tcp(w->from, w->port, w->seq, w->ack, ACK, "", 0, 1460));
                round(3000000);                                // the timer first, then the packet
                rounds(3);
                if ((s32)(w->ack - most) > 1460) stop("it sends more than there is room for");
            }
            if (w->ack - from < 5000) stop("the page does not come");
            send(tcp(w->from, w->port, w->seq, w->ack, RST));
        }
    } },
    { "a request that comes again in one piece with its end", [] {
        for (unsigned i = 0; i < 20; i++) {
            struct flow *w = opens(0, ROUTER + 7, 1750 + i);
            const char *all = "GET /500 HTTP/1.1\r\nHost: pi\r\n\r\n";
            unsigned n = strlen(all), part = 1 + i;
            u32 from = w->ack, seq = w->seq;
            send(tcp(w->from, w->port, seq, w->ack, ACK | PSH, all, part));
            rounds(5);
            if (i % 2) { send(tcp(w->from, w->port, seq + part + 3, w->ack, ACK | PSH, all + part + 3, n - part - 3)); rounds(5); }
            send(tcp(w->from, w->port, seq, w->ack, ACK | PSH | FIN, all, n));
            rounds(100);
            if (w->ack - from < 500) stop("no page came");
            if (w->seq != seq + n + 1) stop("the end of the request was not heard");
        }
    } },
    { "800 who want tiny pieces of a page, and never say yes", [] {
        static const u8 mss[] = { 2, 4, 0, 64 };
        for (unsigned i = 0; i < 800; i++) {
            struct flow *w = opens(i % 64, ROUTER + 2 + i % 90, 6000 + i, 65535, mss, sizeof mss);
            says(w, "GET /7800 HTTP/1.1\r\n\r\n");
            rounds(4);
        }
        if (talk) printf("  %zu KB for all of them\n", (peak - normal) >> 10);
    } },
    { "the cable and Wi-Fi in the same network", [] {
        second = true;
        new Wire(true);
        CNetSubSystem *wifi = new CNetSubSystem(0, 0, 0, 0, "flow", NetDeviceTypeWLAN);
        wifi->Initialize(FALSE);
        new Web(wifi);
        for (unsigned i = 0; i < 10000 && !wifi->IsRunning(); i++) round();
        if (!wifi->IsRunning() || !net->IsRunning()) stop("no address");
        if (g32(net->GetConfig()->GetIPAddress()->Get()) != PI || g32(wifi->GetConfig()->GetIPAddress()->Get()) != PI_AIR) stop("a wrong address");
        for (unsigned i = 0; i < 40; i++) for (u32 to : { PI, PI_AIR }) { address = to; must(visit()); }
        peace(200);
        normal = peak = live;
        static Visitor v[8];
        for (unsigned turn = 0; turn < 60; turn++) {           // both at once, and one of the two goes away and comes back
            if (turn == 20) link = false;
            if (turn == 30) link = true;
            if (turn == 40) air = false;
            if (turn == 50) air = true;
            if (turn == 30 || turn == 50) rounds(8000);
            loss = turn % 10 == 5 ? 10 : 0;
            for (unsigned i = 0; i < 8; i++) { v[i] = Visitor(); address = i & 1 ? PI_AIR : PI; v[i].start(rnd(7900), one_in(4)); visitors[i] = &v[i]; }
            for (unsigned i = 0; i < 9000; i++) { round(); if (i == 100) loss = 0; }
            memset(visitors, 0, sizeof visitors);
            for (unsigned i = 0; i < 8; i++) if (i & 1 ? air : link) if (v[i].wrong || v[i].at != Visitor::DONE) stop(v[i].wrong ? v[i].wrong : "a page does not come");
        }
        for (u32 to : { PI, PI_AIR }) {                        // who has this address? One answer, from the right one
            unsigned heard = 0;
            struct frame q = arp(1, ROUTER + 5, to, ROUTER + 5), f;
            memset(q.b, 255, 6);
            send(q);
            for (unsigned i = 0; i < 20; i++) {
                pass(1000);
                CScheduler::Get()->Yield();
                while (take(from_pi, &f)) if (g16(f.b + 12) == 0x806 && f.b[21] == 2) {
                    heard++;
                    if (g32(f.b + 28) != to || f.b[11] != (to == PI ? 2 : 3)) stop("a wrong answer to: who has this address?");
                }
            }
            if (heard != 1) stop("not one answer to: who has this address?");
        }
        address = PI;
    } },
    { "the Pi calls: nobody has this address, nobody listens there, nobody says anything", [] {
        static Server s;
        for (unsigned i = 0; i < 6; i++) {
            s = Server(); s.takes = 1000; s.answers = 10;
            s.refuses = i % 3 == 1; s.silent = i % 3 == 2;
            if (i % 3 == 0) s.me = 0x0A000064 + i;
            int r = calls(s, 100);
            if (talk) printf("  %d\n", r);
            if (r >= 0) stop("the Pi thinks that it has a connection");
        }
    } },
    { "the Pi calls 200 times, and nobody listens there", [] {
        static Server s;
        for (unsigned i = 0; i < 200; i++) {
            s = Server(); s.takes = 1000; s.answers = 10; s.refuses = true;
            if (calls(s, 100) != -NET_ERROR_CONNECTION_REFUSED) stop("it does not notice");
        }
    } },
    { "the Pi sends a datagram, and has not chosen a port of its own", [] {
        for (unsigned i = 0; i < 3; i++) { new Teller(net); rounds(500); }
        if (datagrams != 3) stop("it did not come");
    } },
    { "the Pi calls: the answer comes with the first yes", [] {
        static Server s;
        for (unsigned i = 0; i < 20; i++) {
            s = Server(); s.takes = i % 2; s.answers = 1 + i * 100; s.with_syn = true;
            if (calls(s, 100)) stop("it did not get it");
        }
    } },
    { "the Pi gets a lot from a server, and reads it slowly", [] {
        static Server s;
        for (unsigned slow : { 0, 1, 20, 50, 200 }) for (unsigned lost : { 0, 3 }) {
            s = Server(); s.takes = 100; s.answers = slow == 200 ? 100000 : 300000; s.slow = slow;
            loss = lost;
            int r = calls(s, 900);
            loss = 0;
            if (talk) printf("  %u ms: %d, %u of %u bytes\n", slow, r, Caller::heard, s.answers);
            if (r || Caller::heard != s.answers) stop("not everything came");
        }
    } },
    { "the Pi gets 10,000 single bytes from a server, and does not read them at once", [] {
        static Server s;
        s = Server(); s.takes = 100; s.answers = 10000; s.first = 20000; s.most = 1;
        if (calls(s, 900) || Caller::heard != s.answers) stop("not everything came");
        if (peak > normal + (2 << 20)) stop("they cost more than 2 MB");
    } },
    { "the Pi sends a lot to a server, and the cable gets pulled out for a while", [] {
        static Server s;
        for (unsigned away : { 500, 2000, 6000, 20000, 200000 }) for (unsigned at : { 2, 40, 300 }) {
            s = Server(); s.takes = 500000; s.answers = 10; s.room = 5000; s.lazy = true;
            int r = calls(s, 400, at, at + away);
            if (talk) printf("  away for %u ms: %d after %u of %u bytes\n", away, r, s.got, s.takes);
            if (r && away <= 2000) stop("that is no reason to give up");
            for (unsigned i = 0; i < 20000 && !net->IsRunning(); i++) round();
            if (!net->IsRunning()) stop("no address any more");
        }
    } },
    { "the Pi sends a lot to a server", [] { long_way(0, 0, false); } },
    { "the Pi sends a lot to a server, and one frame of twenty gets lost", [] { long_way(5, 0, false); } },
    { "the Pi sends a lot to a server, and only a few pieces get lost: they come again at once", [] {
        far = 20;
        static const struct hole tries[][3] = {
            { { 100000, 1 } },
            { { 100000, 1 }, { 101500, 1 }, { 103000, 1 } },   // side by side
            { { 100000, 1 }, { 150000, 1 } },                  // in one flight, far from each other
            { { 100000, 1 }, { 200000, 1 }, { 300000, 1 } },   // one after the other
            { { 100000, 2 }, { 200000, 1 } },                  // one gets lost again
        };
        static Server s;
        for (auto &t : tries) {
            s = Server(); s.takes = 400000; s.answers = 1; s.keeps = s.says_open = true;
            memcpy(holes, t, sizeof holes);
            int r = calls(s, 100);
            if (talk) printf("  %d after %u bytes, without anything new for %lu ms\n", r, s.got, (unsigned long)s.longest / 1000);
            for (struct hole &h : holes) if (h.times) stop("the test has lost nothing");
            if (r || !s.all) stop("the Pi could not send everything");
            if (s.longest > 500000) stop("it takes too long until a lost piece comes again");
        }
        far = 0;
    } },
    { "the Pi sends a lot to a server a tenth of a second away, and one frame of fifty gets lost", [] {
        far = 50;
        long_way(2, 0, false);
        far = 0;
    } },
    { "the Pi sends a lot to a server, and frames get lost, or come late or twice, and interrupts come at any time", [] { long_way(2, 5, true); } },
    { "the longest frame that a driver may hand over", [] {
        struct frame f = echo(ROUTER);
        memset(f.b + f.n, 0, sizeof f.b - f.n);
        add(to_pi, f.b, 1599);
        rounds(20);
    } },
    { "the last piece of a datagram, without the others", [] {
        struct frame f = echo(ROUTER);
        unsigned before = answers;
        for (int at : { 1, 185, 255, 256, 8191 }) sends(f, 20, { at >> 8, at & 255 });
        rounds(50);
        if (answers != before) stop("the Pi takes it for a whole one");
    } },
    { "somebody knocks with our own address and port", [] {
        for (unsigned i = 0; i < 20; i++) {
            for (unsigned port : { 80u, 81u, 1234 + i }) send(tcp(address, port, rnd(0xFFFFFFFF), 0, SYN, "", 0, 65535, "", 0, port == 81 ? 81 : 80));
            send(echo(address));
            rounds(20);
        }
        must(visit());
    } },
    { "another router: the signposts of the old one do not count any more", [] {
        for (bool cable_out : { false, true }) {
            send(echo(0xC0000205));
            rounds(50);
            if (went_to != way_out) stop("the test is wrong: this address is behind the router");
            u8 p[8 + 28] = { 5, 1, 0, 0, 10, 0, 0, 4, 0x45 };  // from the old one: there is a better way to 192.0.2.5, by 10.0.0.4
            p[8 + 9] = IPPROTO_UDP;
            p32(p + 8 + 12, address);
            p32(p + 8 + 16, 0xC0000205);
            send(ip(way_out, address, IPPROTO_ICMP, p, sizeof p));
            rounds(50);
            send(echo(0xC0000205));
            rounds(50);
            if (went_to != 0x0A000004) stop("the test is wrong: nobody follows the signpost");
            way_out += 7;
            if (cable_out) { link = false; peace(8); link = true; }
            peace(cable_out ? 200 : 2000);
            send(echo(0xC0000205));
            rounds(50);
            if (went_to != way_out) stop(cable_out ? "after the cable was out" : "after the Pi has asked for more time");
        }
        way_out = ROUTER;
        peace(4000);
    } },
    { "another router with the same address, and it tells that to everybody", [] {
        for (int op : { 1, 2 }) {                              // some do it with a question about themselves, others with an answer
            if (cannot_call()) stop("the test is wrong: the Pi does not find the first one");
            new_router = 0x0A0000F0 + op;
            struct frame f = arp(op, ROUTER, ROUTER, new_router);
            memset(f.b, 255, 6);
            send(f);
            rounds(20);
            if (cannot_call()) stop("the Pi goes on sending to the old one");
        }
        new_router = 0;
        peace(700);
    } },
    { "the cable goes into another network, and its router has the same address", [] {
        for (unsigned out : { 2, 8 }) {                        // seconds. After 3 of them the Pi asks for an address again
            if (cannot_call()) stop("the test is wrong: the Pi does not find the first one");
            link = false; peace(out); link = true;
            new_router = 0x0A0000F0 + out;
            peace(20);
            if (cannot_call()) stop(out == 2 ? "the Pi goes on sending to the old one" : "the Pi has asked for an address, and goes on sending to the old router");
        }
        new_router = 0;
        peace(700);
    } },
    { "somebody says that the router has a hardware address that stands for all", [] {
        send(echo(ROUTER));
        rounds(20);
        if (went_to != ROUTER) stop("the test is wrong: no answer");
        for (int op : { 1, 2 }) for (u8 all : { 0xFF, 0x01 }) {
            struct frame f = arp(op, ROUTER, address, ROUTER);
            memset(f.b + 22, all, 6);
            send(f);
            rounds(20);
            went_to = 0;
            send(echo(ROUTER));
            rounds(20);
            if (went_to != ROUTER) stop("the Pi believes it");
        }
    } },
    { "is this address free? The Pi says no", [] {             // RFC 5227: the one who asks has none yet
        rounds(20);
        send(arp(1, 0, address, 0x0A0000F5));
        for (unsigned i = 0; i < 20; i++) {
            pass(1000);
            CScheduler::Get()->Yield();
            struct frame f;
            while (take(from_pi, &f)) if (f.b[13] == 6 && f.b[21] == 2 && g32(f.b + 2) == 0x0A0000F5 && g32(f.b + 28) == address) return;
        }
        stop("no answer");
    } },
    { "another router with the same address: after ten minutes the Pi has found it", [] {
        static Server s;
        unsigned failed = 0;
        for (unsigned i = 0; i < 12; i++) {                    // an hour, and it calls every five minutes
            s = Server(); s.me = 0xC0000205; s.takes = 100; s.answers = 10;
            failed += !!calls(s, 100);
            new_router = 0x0A0000F0;
            peace(300);
        }
        new_router = 0;
        if (failed > 3) stop("the Pi goes on sending to one that is not there");
        peace(700);
    } },
    { "the Pi sends a lot to a server that reads nothing for a while", [] {
        for (unsigned ms : { 20000, 40000, 90000 }) for (bool strict : { false, true }) {
            static Server s;
            s = Server(); s.takes = 300000; s.answers = 10; s.strict = strict; s.pause_after = 20000; s.pause_for = ms;
            if (calls(s, 900)) stop("the Pi gives up, although the server has answered all the time");
            if (s.after > 5000000) stop("the server reads on, and for more than 5 seconds the Pi does not notice");
        }
    } },
    { "somebody knocks all the time and never comes in, and now and then there is a visitor", [] {
        for (unsigned ms : { 1000, 50 }) {                     // from one knock to the next
            const unsigned visitor = ms == 1000 ? 60 : 200;    // each so many knocks
            unsigned sent_away = 0;
            for (unsigned k = 1; k <= 30 * visitor; k++) {
                send(tcp(ROUTER + 2 + k % 90, 3000 + k, rnd(0xFFFFFFFF), 0, SYN));
                rounds(50, ms * 20);
                if (k % visitor == 0) sent_away += !!visit(1000, 10);
            }
            if (talk) printf("  one knock in %u ms: %u of 30 visitors got no page\n", ms, sent_away);
            if (sent_away > 3) stop("he keeps everybody else out");
        }
    } },
    { "ten who send their request byte by byte, one in 15 seconds", [] {
        struct flow *w[10];
        for (unsigned i = 0; i < 10; i++) { w[i] = opens(i, ROUTER + 2 + i, 5000 + i); says(w[i], "GET / HTTP/1.1\r\nA: "); }
        unsigned sent_away = 0;
        for (unsigned t = 0; t < 40; t++) {
            rounds(750, 20000);
            for (struct flow *f : w) says(f, "x");
            rounds(20);
            if (t % 4 == 3) sent_away += !!visit(1000, 10);
        }
        if (sent_away > 1) stop("they keep everybody else out");
    } },
    { "the Pi calls, and the server calls at the same moment", [] {
        static Server s;
        s = Server(); s.calls_too = true;
        server_there = &s;
        s.me = ROUTER + 50; s.port = 9100;
        Caller::done = false; Caller::heard = 0; Caller::result = 0;
        new Caller(net, s);
        for (u64 start = now; !Caller::done && now - start < 600000000; ) round();
        server_there = 0;
        if (!Caller::done) stop("after ten minutes Connect() has not come back, although the connection is open");
    } },
    { "the Pi sends a lot over a way that takes only 1492 bytes in a packet", [] {
        static Server s;
        way_takes = 1492; cut = 0;
        s = Server(); s.me = 0xC0000205; s.takes = 50000; s.answers = 10;
        int r = calls(s, 900);
        way_takes = 0;
        if (r || !cut) stop("nothing longer than that gets through");
    } },
    { "the Pi looks for the address of a name, and the first question gets lost", [] {
        const u8 router[] = { 10, 0, 0, 1 };
        net->GetConfig()->SetDNSServer(router);
        for (names_lost = 0; names_lost < 2; names_lost++) {
            names_asked = 0; Asker::done = false;
            new Asker(net);
            for (unsigned i = 0; i < 20000 && !Asker::done; i++) round();
            if (!Asker::found) stop(names_lost ? "it does not ask again" : "it does not understand the answer");
        }
        names_lost = 0;
    } },
    { "addresses of pages that are too long", [] {
        for (unsigned n : { 200, 257, 300, 1400, 2000, 2030, 2100 }) for (char c : { 'x', '?', '/' }) {
            static char s[2300];
            memset(s, c, sizeof s);
            memcpy(s, "GET /", 5);
            memcpy(s + 5 + n, " HTTP/1.1\r\n\r\n", 14);
            struct flow *w = opens(0, ROUTER, 5000 + n + c);
            for (char *p = s; *p; p += 1000) { char part[1001] = { }; strncpy(part, p, 1000); says(w, part); if (strlen(p) <= 1000) break; }
            rounds(100);
        }
    } },
};

static void one(const struct known_one *k)
{
    doing = k->name;
    alarm(90);                                                 // seconds of a real clock
    begin();
    k->run();
    endless.n = 0;
    rounds(5000);
    must(visit());
    memory_is_back();
    must(visit());
    printf("ok     %s\n", k->name);
    fflush(0);
    _exit(0);
}
static int known(const char *word)
{
    int bad = 0;
    for (const struct known_one &k : list) {
        if (word && !strstr(k.name, word)) continue;
        int status = 0, id = fork();
        if (!id) one(&k);
        waitpid(id, &status, 0);
        if (status) bad++;
        if (status == 14) printf("FAILED %s: the system hangs\n", k.name);
        else if (status && status != 256) printf("FAILED %s: stopped by the sanitizer (%x)\n", k.name, status);
        fflush(0);
    }
    printf("%d of %u failed\n", bad, (unsigned)(sizeof list / sizeof *list));
    return !!bad;
}

// ---------------------------------------------------------------- by chance
static u32 some_address(void)
{
    static const u32 odd[] = { 0, ALL, 0x7F000001, 0xE0000001, 0x0A0000FF, 0x0A000000, 0x08080808, PI, ROUTER, 0xE00000FB };
    return one_in(3) ? odd[rnd(sizeof odd / sizeof *odd)] : one_in(2) ? invented() : ROUTER + rnd(99);
}
static unsigned some_number(void) { static const u32 odd[] = { 0, 1, 2, 7, 8, 19, 20, 21, 255, 256, 1460, 0x7FFF, 0x8000, 0xFFFF }; return one_in(2) ? odd[rnd(14)] : rnd(65536); }
static unsigned junk(u8 *p, unsigned most) { unsigned n = one_in(3) ? 0 : one_in(2) ? rnd(40) : rnd(most); for (unsigned i = 0; i < n; i++) p[i] = (u8)rnd(256); return n; }

static unsigned some_options(u8 *o)
{
    unsigned n = 0;
    while (!one_in(3) && n < 32) switch (rnd(6)) {
    case 0: o[n++] = 1; break;
    case 1: o[n++] = 0; break;
    case 2: { u8 m[] = { 2, 4, (u8)rnd(6), (u8)rnd(256) }; memcpy(o + n, m, 4); n += 4; break; }
    case 3: { u8 w[] = { 3, 3, (u8)rnd(15) }; memcpy(o + n, w, 3); n += 3; break; }
    case 4: o[n++] = (u8)rnd(256); break;
    default: o[n++] = (u8)rnd(9); o[n++] = (u8)rnd(12); break;
    }
    while (n % 4) o[n++] = 1;
    return n;
}

static void some_tcp(void)
{
    static const char *const text[] = { "GET /3000 HTTP/1.1\r\n", "\r\n", "GET / HTTP/1.1\r\n\r\n", "HEAD /77 HTTP/1.0\r\n\r\n", "POST /1 HTTP/1.1\r\n", "Content-Length: 5\r\n",
        "Content-Length: 99999999999\r\n", "Content-Type: application/x-www-form-urlencoded\r\n", "Content-Type: multipart/form-data; boundary=xyz\r\n", ":", "\n", "GET", " ", "??", "\0\0" };
    struct flow *w = &flows[rnd(one_in(4) ? 64 : 6)];
    u8 o[60], d[1600];
    const void *data = d;
    unsigned n = 0, bytes = 0, window = one_in(3) ? some_number() : 65535;
    int flags = ACK;
    if (!w->port || one_in(25)) *w = { one_in(9) ? some_address() : ROUTER + 60 + rnd(9), 30000 + rnd(400), rnd(0xFFFFFFFF), 0 };
    switch (rnd(9)) {
    case 0: case 1: flags = SYN; w->ack = 0; if (one_in(2)) bytes = some_options(o); break;
    case 2: break;
    case 3: case 4: case 5: { const char *t = text[rnd(15)]; data = t; n = strlen(t); flags |= PSH; break; }
    case 6: n = junk(d, 1400); break;
    case 7: flags |= FIN; break;
    case 8: flags = one_in(2) ? RST : RST | ACK; break;
    }
    u32 seq = w->seq, ack = w->ack;
    if (one_in(6)) seq += rnd(3000) - 1500;
    if (one_in(6)) ack += rnd(3000) - 1500;
    if (one_in(12)) flags = (int)rnd(64);
    if (one_in(15)) bytes = some_options(o);
    struct frame f = tcp(w->from, w->port, seq, ack, flags, data, n, window, o, bytes, one_in(20) ? some_number() : 80);
    if (flags & SYN) w->seq++;
    else if (!one_in(8)) w->seq += n + !!(flags & FIN);
    if (one_in(12)) { f.b[46] = (u8)rnd(256); fix_inner(&f); }
    send(f);
    if (one_in(12)) send(f);
}

static void something(void)
{
    u8 p[1600];
    unsigned n;
    struct frame f;
    switch (rnd(16)) {
    default: some_tcp(); return;
    case 0: f = echo(some_address(), one_in(4) ? rnd(3) : 0); break;
    case 1: f = arp(one_in(9) ? (int)rnd(4) : 1 + (int)rnd(2), some_address(), one_in(5) ? some_address() : address, one_in(3) ? rnd(99) : ROUTER + rnd(99)); break;
    case 2: f = udp(one_in(2) ? ROUTER : some_address(), one_in(3) ? ALL : address, 67, 68, p, junk(p, 700)); break;
    case 3: {                                                  // about one of our own packets, as it seems
        static const u8 types[] = { 3, 4, 5, 11, 12, 0, 13 };
        u8 q[8 + 28] = { types[rnd(7)], (u8)rnd(6), 0, 0, (u8)rnd(20), 0, 0, (u8)rnd(255), (u8)(one_in(8) ? rnd(256) : 0x45) };
        struct flow *w = &flows[rnd(6)];
        q[17] = one_in(4) ? (u8)rnd(256) : IPPROTO_TCP;
        p32(q + 20, one_in(6) ? some_address() : address);
        p32(q + 24, one_in(3) ? some_address() : w->from);
        p16(q + 28, 80);
        p16(q + 30, w->port);
        f = ip(one_in(3) ? some_address() : ROUTER, address, IPPROTO_ICMP, q, one_in(6) ? rnd(sizeof q) : sizeof q);
        break;
    }
    case 4: { u8 q[8] = { (u8)(one_in(3) ? rnd(256) : 0x11), (u8)rnd(256), 0, 0 }; if (one_in(2)) p32(q + 4, 0xE0000000 + rnd(300)); f = ip(some_address(), 0xE0000001, IPPROTO_IGMP, q, 8); break; }
    case 5: n = junk(p, 1400); f = ip(some_address(), one_in(3) ? some_address() : address, one_in(2) ? (int)rnd(256) : IPPROTO_TCP, p, n); break;
    case 6: f = udp(some_address(), one_in(3) ? some_address() : address, some_number(), some_number(), p, junk(p, 1400)); break;
    }
    if (g16(f.b + 12) == 0x800) {
        if (one_in(10)) p16(f.b + 16, some_number());          // its length
        if (one_in(20)) f.b[14] = (u8)rnd(256);                // version and length of the header
        if (one_in(30)) p16(f.b + 20, some_number());          // fragments
        if (f.b[14] & 15) fix_ip(&f);
    }
    if (one_in(20)) for (unsigned k = 1 + rnd(5); k; k--) f.b[rnd(f.n)] ^= (u8)(1 << rnd(8));
    if (one_in(25)) f.n = 1 + rnd(f.n);
    if (one_in(40)) f.n += rnd(1590 - f.n > 1500 ? 1 : 1590 - f.n);
    send(f);
}

static int by_chance(int seconds, unsigned seed)
{
    char s[60];
    snprintf(s, sizeof s, "by chance, seed %u", seed);
    doing = s;
    dice = seed * 0x9E3779B97F4A7C15ull + 1;
    begin();
    static long after[2000];
    unsigned long frames = 0, attacks = 0, virtual_start = now / 1000000;
    for (long end = time(0) + seconds; time(0) < end; attacks++) {
        unsigned many = 1 + rnd(one_in(5) ? 200 : 8), long_for = 200 + rnd(6000), us = one_in(3) ? 20000 : 1 + rnd(3000);
        loss = one_in(3) ? rnd(40) : 0;
        chaos = one_in(2);
        deaf = one_in(6);
        bad_router = one_in(4);
        mess = one_in(3) ? rnd(20) : 0;
        far = one_in(4) ? rnd(200) : 0;
        static Visitor v[8];
        static Reader x[8];
        for (unsigned i = 0; i < long_for; i++) {
            for (unsigned k = rnd(many + 1); k; k--, frames++) something();
            if (one_in(3000)) link = !link;
            if (one_in(2000)) stuck = !stuck;
            if (one_in(400)) {
                unsigned k = rnd(8);
                x[k] = Reader();
                x[k].room = one_in(2) ? 65535 : 200 + rnd(7000); x[k].mss = one_in(2) ? 1460 : 100 + rnd(1300);
                x[k].pause_after = rnd(5000); x[k].pause_for = rnd(20000);
                x[k].keeps = one_in(2); x[k].lazy = one_in(2); x[k].half = one_in(4); x[k].early = one_in(4); x[k].says_open = one_in(2);
                x[k].start(rnd(7900));
                readers[k] = &x[k];
            }
            for (Reader &r : x) if (r.wrong && !strstr(r.wrong, "refused") && !strstr(r.wrong, "not a page")) { print(r); stop(r.wrong); }
            if (one_in(200)) { unsigned k = rnd(8); v[k] = Visitor(); v[k].start(rnd(8000), one_in(5)); visitors[1 + k] = &v[k]; }
            round(us);
        }
        loss = 0; chaos = deaf = bad_router = stuck = false;
        memset(visitors, 0, sizeof visitors);
        memset(readers, 0, sizeof readers);
        mess = far = 0;
        memset(flows, 0, sizeof flows);
        link = false; peace(8); link = true;                   // so the Pi asks for an address again
        peace(200);
        if (!net->IsRunning()) stop("no address any more");
        must(visit());
        peace(200);
        long more = (long)(live - normal);
        if (attacks < 2000) after[attacks] = more;
        if (talk) printf("attack %lu: %ld bytes more than at the start\n", attacks, more);
        if (more > 60000) stop("after 200 quiet seconds more than 60 KB are not back");
    }
    if (__lsan_do_recoverable_leak_check()) stop("memory that nobody knows any more, see above");
    printf("ok     by chance: %lu frames in %lu attacks, %lu hours for the Pi, seed %u\n", frames, attacks, (now / 1000000 - virtual_start) / 3600, seed);
    printf("Done %lu runs in %d second(s)\n", frames, seconds);
    return 0;
}
