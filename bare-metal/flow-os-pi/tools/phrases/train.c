// Trains the net of phrase.c, on one core of a PC in a few minutes, without any library:
// train OUT EPOCHS SEED FOLDER VALID FILE...      reads FOLDER/NAME.f16 (what phrase.c shows to its net) and FOLDER/NAME.u8 (whether
// somebody spoke) compiled with -DIN=49 -DWIDE=32 -DLAYERS=6 -DAPART=1,2,4,8,16,32 -DAHEAD=16. A net of any other size is a net for
// another phrase.h. "train check" compares the derivatives with what really happens when a weight moves a little.
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>

// SKIP: the first second of a piece has no past
enum { STEPS = 3000, BATCH = 16, LONG = 600, ROWS = BATCH * LONG, SKIP = 100, VALID = 100 };
static const int apart[LAYERS] = { APART };
typedef float V __attribute__((vector_size(32), aligned(4)));
typedef int32_t VI __attribute__((vector_size(32), aligned(4)));
enum { VS = WIDE / 8 };
_Static_assert(WIDE % 8 == 0, "eight at a time");

struct net {                                                   // nothing but floats: the optimizer sees one long row of them
    float first[IN][WIDE], first_plus[WIDE], deep[LAYERS][3][WIDE], wide[LAYERS][WIDE][WIDE], gain[LAYERS][WIDE], plus[LAYERS][WIDE],
        last[WIDE], last_plus;
};
enum { SIZE = sizeof(struct net) / sizeof(float) };
static struct net net, slope, mean1, mean2, best;
static float norm_mean[LAYERS][WIDE], norm_var[LAYERS][WIDE];  // of the training, for the use afterwards

static float in[ROWS][IN], truth[ROWS], x[LAYERS + 1][ROWS][WIDE], mixed[LAYERS][ROWS][WIDE], z[LAYERS][ROWS][WIDE], out[ROWS],
    turned[WIDE][WIDE], back[ROWS][WIDE], d[ROWS][WIDE], dm[ROWS][WIDE];
static float spread_[LAYERS][WIDE];

// to = a w + plus
static void times(const float *restrict a, int columns, int stride, const float *restrict w, const float *restrict plus, float *restrict to,
    int rows)
{
    for (int r = 0; r < rows; r += 2) {                        // two rows at a time: the processor adds eight sums at once
        V s[VS], q[VS];
        const float *b = r + 1 < rows ? a + stride : a;
        for (int v = 0; v < VS; v++) s[v] = q[v] = plus ? *(const V *)(plus + v * 8) : (V){0};
        for (int k = 0; k < columns; k++)
            for (int v = 0; v < VS; v++) {
                const V weight = *(const V *)(w + k * WIDE + v * 8);
                s[v] += a[k] * weight, q[v] += b[k] * weight;
            }
        for (int v = 0; v < VS; v++) *(V *)(to + v * 8) = s[v];
        if (r + 1 < rows) for (int v = 0; v < VS; v++) *(V *)(to + WIDE + v * 8) = q[v];
        a += 2 * stride, to += 2 * WIDE;
    }
}

// w += a' e, over all rows
static void gather(const float *restrict a, int columns, int stride, const float *restrict e, float *restrict w)
{
    enum { SOME = 96 };                                        // so many rows stay in the first cache
    for (int from = 0; from < ROWS; from += SOME)
        for (int k = 0; k < columns; k += 2) {
            V s[VS] = {{0}}, q[VS] = {{0}};
            const int other = k + 1 < columns ? k + 1 : k;
            for (int r = from; r < from + SOME; r++)
                for (int v = 0; v < VS; v++) {
                    const V one = *(const V *)(e + r * WIDE + v * 8);
                    s[v] += a[r * stride + k] * one, q[v] += a[r * stride + other] * one;
                }
            for (int v = 0; v < VS; v++) *(V *)(w + k * WIDE + v * 8) += s[v];
            if (other > k) for (int v = 0; v < VS; v++) *(V *)(w + other * WIDE + v * 8) += q[v];
        }
}

#define EACH for (int v = 0; v < VS; v++)
#define AT(a) (*(V *)((float *)(a) + 8 * v))                   // eight of the WIDE numbers of a row
static inline V only(V where, V a) { return (V)((where > (V){0}) & (VI)a); }            // a where "where" is above 0, else 0

static double forward(void)                                    // -> how wrong it is, on average
{
    static float lin[ROWS][WIDE];
    times(in[0], IN, IN, net.first[0], net.first_plus, x[0][0], ROWS);
    for (int r = 0; r < ROWS; r++) EACH AT(x[0][r]) = only(AT(x[0][r]), AT(x[0][r]));
    for (int l = 0; l < LAYERS; l++) {
        const int a = apart[l];
        for (int r = 0; r < ROWS; r++) {
            const int t = r % LONG;
            EACH AT(mixed[l][r]) = AT(net.deep[l][2]) * AT(x[l][r]);
            if (t >= a) EACH AT(mixed[l][r]) += AT(net.deep[l][1]) * AT(x[l][r - a]);
            if (t >= 2 * a) EACH AT(mixed[l][r]) += AT(net.deep[l][0]) * AT(x[l][r - 2 * a]);
        }
        times(mixed[l][0], WIDE, WIDE, net.wide[l][0], NULL, lin[0], ROWS);
        V m[VS] = {{0}}, s[VS] = {{0}};
        for (int r = 0; r < ROWS; r++) EACH m[v] += AT(lin[r]);
        EACH m[v] /= (float)ROWS;
        for (int r = 0; r < ROWS; r++) EACH { const V q = AT(lin[r]) - m[v]; s[v] += q * q; }
        for (int c = 0; c < WIDE; c++) {
            const float var = ((float *)s)[c] / ROWS + 1e-5f;
            spread_[l][c] = 1 / sqrtf(var);
            norm_mean[l][c] += 0.05f * (((float *)m)[c] - norm_mean[l][c]);
            norm_var[l][c] += 0.05f * (var - norm_var[l][c]);
        }
        for (int r = 0; r < ROWS; r++)
            EACH {
                AT(z[l][r]) = (AT(lin[r]) - m[v]) * AT(spread_[l]);
                const V n = AT(z[l][r]) * AT(net.gain[l]) + AT(net.plus[l]);
                AT(x[l + 1][r]) = AT(x[l][r]) + only(n, n);
            }
    }
    double sum = 0;
    int n = 0;
    for (int r = 0; r < ROWS; r++) {
        const int t = r % LONG;
        float o = net.last_plus;
        for (int c = 0; c < WIDE; c++) o += net.last[c] * x[LAYERS][r][c];
        out[r] = 0;
        if (t < AHEAD + SKIP) continue;
        const float want = truth[r - AHEAD];
        sum += (o > 0 ? o : 0) - o * want + log1pf(expf(o > 0 ? -o : o));
        out[r] = 1 / (1 + expf(-o)) - want;                    // the slope of it
        n++;
    }
    for (int r = 0; r < ROWS; r++) out[r] /= (float)n;
    return sum / n;
}

static void backward(void)
{
    memset(&slope, 0, sizeof slope);
    for (int r = 0; r < ROWS; r++) {
        slope.last_plus += out[r];
        EACH AT(slope.last) += out[r] * AT(x[LAYERS][r]), AT(back[r]) = out[r] * AT(net.last);
    }
    for (int l = LAYERS - 1; l >= 0; l--) {
        const int a = apart[l];
        V m[VS] = {{0}}, mz[VS] = {{0}}, by[VS];
        for (int r = 0; r < ROWS; r++)
            EACH {
                const V g = only(AT(z[l][r]) * AT(net.gain[l]) + AT(net.plus[l]), AT(back[r]));
                AT(d[r]) = g;
                m[v] += g, mz[v] += g * AT(z[l][r]);
            }
        EACH {
            AT(slope.plus[l]) = m[v], AT(slope.gain[l]) = mz[v];
            m[v] /= (float)ROWS, mz[v] /= (float)ROWS, by[v] = AT(net.gain[l]) * AT(spread_[l]);
        }
        for (int r = 0; r < ROWS; r++) EACH AT(d[r]) = (AT(d[r]) - m[v] - AT(z[l][r]) * mz[v]) * by[v];
        gather(mixed[l][0], WIDE, WIDE, d[0], slope.wide[l][0]);
        for (int k = 0; k < WIDE; k++) for (int c = 0; c < WIDE; c++) turned[c][k] = net.wide[l][k][c];
        times(d[0], WIDE, WIDE, turned[0], NULL, dm[0], ROWS);
        V part[3][VS] = {{{0}}};
        for (int r = 0; r < ROWS; r++) {
            const int t = r % LONG;
            EACH part[2][v] += AT(dm[r]) * AT(x[l][r]), AT(back[r]) += AT(dm[r]) * AT(net.deep[l][2]);
            if (t >= a) EACH part[1][v] += AT(dm[r]) * AT(x[l][r - a]), AT(back[r - a]) += AT(dm[r]) * AT(net.deep[l][1]);
            if (t >= 2 * a) EACH part[0][v] += AT(dm[r]) * AT(x[l][r - 2 * a]), AT(back[r - 2 * a]) += AT(dm[r]) * AT(net.deep[l][0]);
        }
        for (int j = 0; j < 3; j++) EACH AT(slope.deep[l][j]) = part[j][v];
    }
    for (int r = 0; r < ROWS; r++) EACH AT(back[r]) = only(AT(x[0][r]), AT(back[r]));
    gather(in[0], IN, IN, back[0], slope.first[0]);
    for (int r = 0; r < ROWS; r++) EACH AT(slope.first_plus) += AT(back[r]);
}

static uint64_t state = 1;
static double chance(void)                                     // 0 to 1
{
    state ^= state << 13, state ^= state >> 7, state ^= state << 17;
    return (double)(state >> 11) / 9007199254740992.0;
}
static double normal(void) { return sqrt(-2 * log(chance() + 1e-300)) * cos(6.283185307 * chance()); }

static void begin(void)
{
    for (int k = 0; k < IN; k++) for (int c = 0; c < WIDE; c++) net.first[k][c] = (float)((chance() * 2 - 1) / sqrt(IN));
    for (int l = 0; l < LAYERS; l++) {
        for (int j = 0; j < 3; j++) for (int c = 0; c < WIDE; c++) net.deep[l][j][c] = (float)(normal() / sqrt(3));
        for (int k = 0; k < WIDE; k++) for (int c = 0; c < WIDE; c++) net.wide[l][k][c] = (float)((chance() * 2 - 1) / sqrt(WIDE));
        for (int c = 0; c < WIDE; c++) net.gain[l][c] = 1, norm_var[l][c] = 1;
    }
    for (int c = 0; c < WIDE; c++) net.last[c] = (float)((chance() * 2 - 1) / sqrt(WIDE));
}

static void learn(int n, double rate)                          // AdamW
{
    float *w = (float *)&net, *g = (float *)&slope, *a = (float *)&mean1, *b = (float *)&mean2;
    double size = 0;
    for (int i = 0; i < SIZE; i++) size += (double)g[i] * g[i];
    const float less = size > 1 ? (float)(1 / sqrt(size)) : 1, r = (float)(rate / (1 - pow(0.9, n))),
        fix = (float)(1 / (1 - pow(0.999, n)));
    for (int i = 0; i < SIZE; i++) {
        const float v = g[i] * less;
        a[i] += 0.1f * (v - a[i]);
        b[i] += 0.001f * (v * v - b[i]);
        w[i] -= r * a[i] / (sqrtf(b[i] * fix) + 1e-8f) + (float)rate * 0.01f * w[i];
    }
}

static const void *file(const char *folder, const char *name, const char *end, size_t *size)
{
    char path[4096];
    struct stat s;
    snprintf(path, sizeof path, "%s/%s%s", folder, name, end);
    int f = open(path, O_RDONLY);
    if (f < 0 || fstat(f, &s)) { perror(path); exit(1); }
    *size = (size_t)s.st_size;
    const void *p = mmap(NULL, *size, PROT_READ, MAP_SHARED, f, 0);
    if (p == MAP_FAILED) { perror(path); exit(1); }
    close(f);
    return p;
}

static void fold(struct net *to)                               // the norm belongs to the training: afterwards it is part of the weights
{
    *to = net;
    for (int l = 0; l < LAYERS; l++)
        for (int c = 0; c < WIDE; c++) {
            const float g = net.gain[l][c] / sqrtf(norm_var[l][c]);
            for (int k = 0; k < WIDE; k++) to->wide[l][k][c] = net.wide[l][k][c] * g;
            to->plus[l][c] = net.plus[l][c] - norm_mean[l][c] * g;
            to->gain[l][c] = 1;
        }
}

static int order(const void *a, const void *b) { const float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }

// as phrase.c does it, step after step
static double judge(const struct net *n, const _Float16 *f, const uint8_t *u, int pieces, const char *scores)
{
    static float past[LAYERS][STEPS][WIDE], none[VALID * STEPS], some[VALID * STEPS];
    int nn = 0, ns = 0, missed = 0, wrong = 0;
    FILE *s = scores ? fopen(scores, "wb") : NULL;
    for (int p = 0; p < pieces && p < VALID; p++)
        for (int t = 0; t < STEPS; t++) {
            float one[IN], y[WIDE], w[WIDE], add[WIDE], o = n->last_plus;
            for (int k = 0; k < IN; k++) one[k] = (float)f[((size_t)p * STEPS + (size_t)t) * IN + (size_t)k];
            times(one, IN, IN, n->first[0], n->first_plus, y, 1);
            for (int c = 0; c < WIDE; c++) y[c] = y[c] > 0 ? y[c] : 0;
            for (int l = 0; l < LAYERS; l++) {
                const int a = apart[l];
                memcpy(past[l][t], y, sizeof y);
                for (int c = 0; c < WIDE; c++) w[c] = n->deep[l][2][c] * y[c] + (t >= a ? n->deep[l][1][c] * past[l][t - a][c] : 0)
                    + (t >= 2 * a ? n->deep[l][0][c] * past[l][t - 2 * a][c] : 0);
                times(w, WIDE, WIDE, n->wide[l][0], n->plus[l], add, 1);
                for (int c = 0; c < WIDE; c++) y[c] += add[c] > 0 ? add[c] : 0;
            }
            for (int c = 0; c < WIDE; c++) o += n->last[c] * y[c];
            if (s) fwrite(&o, sizeof o, 1, s);
            if (t < AHEAD) continue;
            const uint8_t is = u[p * STEPS + t - AHEAD];
            if (is > 200) some[ns++] = o, missed += o < 0;
            if (is < 50) none[nn++] = o, wrong += o >= 0;
        }
    if (s) fclose(s);
    qsort(none, (size_t)nn, sizeof *none, order);
    int gone[3];
    for (int k = 0; k < 3; k++) {
        const float edge = none[(size_t)(nn * (k == 0 ? 0.95 : k == 1 ? 0.99 : 0.998))];
        gone[k] = 0;
        for (int i = 0; i < ns; i++) gone[k] += some[i] < edge;
    }
    printf("missed at 5 %% false %.2f, at 1 %% %.2f, at 0.2 %% %.2f; at one half: missed %.2f, false %.2f\n", 100. * gone[0] / ns,
        100. * gone[1] / ns, 100. * gone[2] / ns, 100. * missed / ns, 100. * wrong / nn);
    return 100. * gone[1] / ns;
}

static int check(void)
{
    begin();
    for (int l = 0; l < LAYERS; l++) for (int c = 0; c < WIDE; c++) net.plus[l][c] = (float)(0.3 * normal());
    for (int r = 0; r < ROWS; r++) {
        truth[r] = chance() < 0.4;
        for (int k = 0; k < IN; k++) in[r][k] = (float)normal() * 0.5f + truth[r] * 0.2f;
    }
    forward();
    backward();
    // All weights of a part move together, a little up and a little down: along their own slopes, and in three directions by chance
    double worst = 0;
    static const char *names[] = { "first", "first_plus", "deep", "wide", "gain", "plus", "last" };
    static const size_t at[] = { 0, offsetof(struct net, first_plus) / 4, offsetof(struct net, deep) / 4, offsetof(struct net, wide) / 4,
                                 offsetof(struct net, gain) / 4, offsetof(struct net, plus) / 4, offsetof(struct net, last) / 4, SIZE };
    static float old[SIZE], way[SIZE];
    float *w = (float *)&net;
    memcpy(old, w, sizeof old);
    for (int part = 0; part < 7; part++) {
        double off = 0, all = 0;
        for (int n = 0; n < 4; n++) {
            double size = 0, said = 0, loss[2];
            for (size_t i = at[part]; i < at[part + 1]; i++) way[i] = n ? (float)normal() : ((float *)&slope)[i], size += way[i] * way[i];
            size = sqrt(size);
            const double h = 0.02;
            for (int up = 0; up < 2; up++) {
                for (size_t i = at[part]; i < at[part + 1]; i++) w[i] = old[i] + (float)((up ? h : -h) * way[i] / size);
                loss[up] = forward();
            }
            memcpy(w, old, sizeof old);
            for (size_t i = at[part]; i < at[part + 1]; i++) said += ((float *)&slope)[i] * way[i] / size;
            const double real = (loss[1] - loss[0]) / (2 * h);
            off += (real - said) * (real - said), all += real * real;
        }
        printf("%s: slope %.2e, off by %.2f %%\n", names[part], sqrt(all), 100 * sqrt(off / all));
        if (sqrt(off / all) > worst) worst = sqrt(off / all);
    }
    puts(worst < 0.02 ? "ok" : "FAILED");
    return worst >= 0.02;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "check")) return check();
    if (argc < 7) return fprintf(stderr, "train OUT EPOCHS SEED FOLDER VALID FILE...\n"), 2;
    const int epochs = atoi(argv[2]), files = argc - 6;
    state = (uint64_t)atoi(argv[3]) * 0x9e3779b97f4a7c15u + 1;
    const char *folder = argv[4];
    size_t size, vn;
    const _Float16 *vf = file(folder, argv[5], ".f16", &size), **f = calloc((size_t)files, sizeof *f);
    const uint8_t *vu = file(folder, argv[5], ".u8", &vn), **u = calloc((size_t)files, sizeof *u);
    int *pieces = calloc((size_t)files, sizeof *pieces), all = 0;
    if (vn * IN * 2 != size) return fprintf(stderr, "%s: not %d numbers a step\n", argv[5], IN), 1;
    for (int i = 0; i < files; i++) {
        size_t n;
        f[i] = file(folder, argv[6 + i], ".f16", &size), u[i] = file(folder, argv[6 + i], ".u8", &n);
        if (n * IN * 2 != size) return fprintf(stderr, "%s: not %d numbers a step\n", argv[6 + i], IN), 1;
        all += pieces[i] = (int)(n / STEPS);
    }
    begin();
    const int turns = all * (STEPS / LONG) / BATCH, total = epochs * turns;
    printf("%d weights, %.1f hours of sound, %d turns of %d s\n", SIZE, all * STEPS / 360000., total, ROWS / 100);
    const time_t start = time(NULL);
    const clock_t used = clock();
    double mean = 0;
    for (int n = 1; n <= total; n++) {
        for (int b = 0; b < BATCH; b++) {                      // any 6 seconds of any piece
            int p = (int)(chance() * all), i = 0;
            while (p >= pieces[i]) p -= pieces[i++];
            const size_t from = (size_t)p * STEPS + (size_t)(chance() * (STEPS - LONG + 1));
            for (int t = 0; t < LONG; t++) {
                truth[b * LONG + t] = (float)u[i][from + (size_t)t] / 255;
                const _Float16 *row = f[i] + (from + (size_t)t) * IN;
                for (int k = 0; k < IN; k++) in[b * LONG + t][k] = (float)row[k];
            }
        }
        const double loss = forward(), at = (double)n / total, top = RATE;
        mean += (loss - mean) / (n < 200 ? n : 200);
        backward();
        learn(n, at < 0.15 ? top * (0.04 + 0.96 * at / 0.15) : top * (0.0001 + 0.5 * (1 + cos(3.14159265 * (at - 0.15) / 0.85))));
        if (n % turns == 0) {
            printf("epoch %d: loss %.4f, %ld s, of these %ld at work; ", n / turns, mean, (long)(time(NULL) - start),
                (long)((clock() - used) / CLOCKS_PER_SEC));
            fold(&best);
            judge(&best, vf, vu, (int)(vn / STEPS), NULL);
            fflush(stdout);
        }
    }
    fold(&best);
    char name[4096];
    snprintf(name, sizeof name, "%s.scores", argv[1]);
    judge(&best, vf, vu, (int)(vn / STEPS), name);
    FILE *o = fopen(argv[1], "wb");
    return !(o && fwrite(&best, sizeof best, 1, o) == 1 && !fclose(o));
}
