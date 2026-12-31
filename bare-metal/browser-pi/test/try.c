// The door and the monitor on this computer, without a board: beside a browser on port 9223, in a container. Writes /out/monitor.ppm.
// try WIDTHxHEIGHT; the token is in BLOOD_BROWSER_TOKEN
#define main keeper
#include "../src/linux/main.c"
#undef main

static void *watch(void *with)
{
    (void)with;
    for (;; pause_ms(50)) {
        const uint32_t *p = monitor_draw();
        if (!p) continue;
        FILE *f = fopen("/out/new.ppm", "wb");
        fprintf(f, "P6 %d %d 255\n", screen.w, screen.h);
        for (int i = 0; i < screen.w * screen.h; i++) fputc(p[i] >> 16 & 255, f), fputc(p[i] >> 8 & 255, f), fputc(p[i] & 255, f);
        fclose(f);
        rename("/out/new.ppm", "/out/monitor.ppm");
    }
    return NULL;
}

int main(int n, char **a)
{
    static struct state now;
    state = &now;
    if (n < 2 || sscanf(a[1], "%dx%d", &screen.w, &screen.h) != 2) return 2;
    state->port = PORT, state->phase = READY, state->browser_starts = 1;
    strcpy(state->address, "192.0.2.50");
    strcpy(state->token, getenv("BLOOD_BROWSER_TOKEN"));
    struct sha256 s;
    sha256_begin(&s), sha256_more(&s, state->token, strlen(state->token)), sha256_end(&s, state->pass), state->has_pass = true;
    if (n > 3) state->phase = atoi(a[2]), snprintf(state->detail, sizeof state->detail, "%s", a[3]);      // only a picture of this phase
    signal(SIGPIPE, SIG_IGN);
    if (!monitor_start(screen.w, screen.h)) return 1;
    in_background(watch, NULL);
    if (n > 3) return pause_ms(800), 0;
    in_background(paint, NULL);
    const int listener = socket(AF_INET, SOCK_STREAM, 0), yes = 1;
    struct sockaddr_in me = { .sin_family = AF_INET, .sin_port = htons(PORT) };
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    if (bind(listener, (struct sockaddr *)&me, sizeof me) || listen(listener, 16)) return 1;
    for (;;) {
        struct guest *g = malloc(sizeof *g);
        g->w = wire(accept(listener, NULL, NULL));
        strcpy(g->from, "192.0.2.20");
        in_background(visit, g);
    }
}
