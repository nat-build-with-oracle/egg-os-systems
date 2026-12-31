// A guess at a phrase that is stopped (ears_stop, for src/pi/listen.cpp): at any moment, while three others are in the middle of it. The next phrase, whose
// sound lies in the same place, has to come out as if nothing had happened, to the last bit of what the network thought
#define main tests_of_ears
#include "ears.c"
#undef main

static void whole(struct ears *e) { while (ears_done(e) < 1) if (!ears_help(e)) sched_yield(); }

static bool stopped(int k, bool with_words, int *early)
{
    enum { MOST = 40000, ROUNDS = 24 };
    static char a[4096], b[4096];
    static int16_t copy[MOST];
    static uint32_t moment = 1;
    size_t n, bytes;
    uint8_t *model = make_model(&shapes[k].s, packings[13].p, 3, &n), *file = NULL;
    struct ears *alone = start(model, n, MOST), *shared = start(model, n, MOST);
    void *memory[2] = { };
    bool good = true;
    if (with_words) {
        file = make_words(model, shapes[k].s.tokens, 4, &bytes);
        for (int i = 0; i < 2; i++) {
            struct ears *e = i ? shared : alone;
            memory[i] = aligned_alloc(64, (ears_words_size(e, file, bytes) + 63) / 64 * 64);
            good &= ears_words(e, memory[i], file, bytes);
            ears_quick(e, true);
        }
    }
    struct crew crew = { shared, 0 };
    pthread_t helper[EARS_HANDS - 1];
    for (int i = 0; i < EARS_HANDS - 1; i++) pthread_create(&helper[i], NULL, help, &crew);
    ears_prepare(alone), whole(alone);
    ears_prepare(shared), whole(shared);
    for (int i = 0; i < ROUNDS; i++) {
        moment = moment * 1664525 + 1013904223;
        const int samples = (int[]){ MOST, 20000, 39000, 5000 }[i % 4], next = (int[]){ 16000, MOST, 1300 }[i % 3];
        memcpy(copy, sound, sizeof copy);
        ears_hear(shared, copy, samples);
        for (int left = (int)(moment >> 16) % (i % 3 ? 12 : 400); left > 0 && ears_done(shared) < 1; left--) ears_help(shared);
        *early += ears_done(shared) < 1;
        ears_stop(shared), whole(shared);                      // it may be ready already
        memset(copy, 0x55, sizeof copy);
        memcpy(copy, sound, (size_t)next * sizeof *copy);
        ears_hear(shared, copy, next), whole(shared);
        ears_hear(alone, sound, next), whole(alone);
        ears_text(alone, a, sizeof a), ears_text(shared, b, sizeof b);
        good &= !strcmp(a, b) && ears_seen(alone) == ears_seen(shared);
    }
    __atomic_store_n(&crew.over, 1, __ATOMIC_RELEASE);
    for (int i = 0; i < EARS_HANDS - 1; i++) pthread_join(helper[i], NULL);
    free(alone), free(shared), free(model), free(file), free(memory[0]), free(memory[1]);
    return good;
}

int main(void)
{
    make_sound(sound, 60000);
    for (int k = 0; k < SHAPES; k++)
        for (int words = 0; words <= (shapes[k].s.ways & 1); words++) {
            char what[200];
            int early = 0;
            const bool good = stopped(k, words, &early);
            snprintf(what, sizeof what, "%s%s: stopped %d times before its end, and the next phrase is as always", shapes[k].name, words ? ", with words" : "", early);
            check(good && early > 12, what);
        }
    return failed;
}
