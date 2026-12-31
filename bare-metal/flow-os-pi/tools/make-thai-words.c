// Learns where Thai words begin, and writes the table of weights that src/core/thai.c looks into:
//   cc -O3 -Isrc/core -o /tmp/words tools/make-thai-words.c src/core/thai-font.c -lm
//   /tmp/words CUTS src/core/thai-words.c [CUTS-TO-JUDGE]
// CUTS comes from tools/cut-thai.py: a sentence, a tab, and for each character a digit: a word begins here as one cutter says (1), as
// another one says (2), as both say (3), or not (0). thai.c is part of this program, so both see a text in the same way.
//
// It is a logistic regression: the weights of the ten groups of letters around a place get added up. 65536 weights are shared by all
// groups; that costs little, and nothing has to be stored but the weights.
#include "../src/core/thai.c"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

const char thai_words[512][129];                               // not known yet
const int thai_words_all;

enum { ROUNDS = 5, WEIGHTS = 65536, LETTERS = 20000 };
static const float SCALE = 16;                                 // of the weights in the table

struct places { uint32_t (*at)[GROUPS]; uint8_t *yes; size_t n, room; };

static struct places load(const char *file)
{
    static char line[4 * LETTERS];
    static struct thai t[LETTERS];
    static char mark[LETTERS];
    struct places p = { NULL, NULL, 0, 0 };
    FILE *in = fopen(file, "r");
    if (!in) exit((perror(file), 1));
    while (fgets(line, sizeof line, in)) {
        char *marks = strchr(line, '\t');
        if (!marks || marks - line >= LETTERS / 2) continue;
        *marks++ = 0;
        marks[strcspn(marks, "\n")] = 0;
        int n = thai_read(t, LETTERS, line, strlen(line)), k = 0, i = 0;
        // Which of the marks belongs to each letter: signs have none, sara am is a sign and a letter
        const unsigned char *at = (void *)line, *end = (void *)(marks - 1);
        for (; at < end && marks[i]; i++) {
            unsigned c = next(&at, end);
            if (c != 0xe33 && (sign_above(c) || sign_below(c) || nothing(c))) continue;
            mark[k++] = c == 0xe33 ? '0' : marks[i];
        }
        if (k != n) continue;                                  // two spaces, or a sign without a letter: not worth the trouble
        for (i = 1; i < n; i++) {
            if (!by_table(t, i)) continue;
            if (p.n == p.room) {
                p.room = p.room ? 2 * p.room : 1 << 16;
                p.at = realloc(p.at, p.room * sizeof *p.at), p.yes = realloc(p.yes, p.room);
                if (!p.at || !p.yes) exit((perror("memory"), 1));
            }
            groups(p.at[p.n], t, i, n);
            p.yes[p.n++] = mark[i] == '3';                     // both say so: there a line may end
        }
    }
    fclose(in);
    return p;
}

int main(int argc, char **argv)
{
    static float w[WEIGHTS], seen[WEIGHTS];
    static char weight[WEIGHTS];
    if (argc < 3) return fprintf(stderr, "make-thai-words CUTS thai-words.c [CUTS-TO-JUDGE]\n"), 2;
    struct places p = load(argv[1]);
    float all = 0, all_seen = 0;
    uint64_t random = 88172645463325252u;
    for (size_t round = 0; round < ROUNDS * p.n; round++) {
        random ^= random << 13, random ^= random >> 7, random ^= random << 17;
        size_t i = random % p.n;
        float sum = all;
        for (int k = 0; k < GROUPS; k++) sum += w[p.at[i][k]];
        float wrong = 1 / (1 + expf(-sum)) - p.yes[i];
        all_seen += wrong * wrong;
        all -= .1f * wrong / sqrtf(all_seen + 1);
        for (int k = 0; k < GROUPS; k++) {                     // the more a weight has learned already, the less it moves
            uint32_t at = p.at[i][k];
            float step = wrong + 2e-6f * w[at];
            seen[at] += step * step;
            w[at] -= .15f * step / sqrtf(seen[at] + 1);
        }
    }
    // As characters that can stand in a string of C: all but \ and ?, which take the next one
    for (int i = 0; i < WEIGHTS; i++) {
        int c = THAI_WORDS_ZERO + (int)roundf(w[i] * SCALE);
        c = most('#', least(c, '~'));
        weight[i] = (char)(c == '\\' || c == '?' ? c + 1 : c);
    }
    const int bias = (int)roundf(all * SCALE);
    FILE *out = fopen(argv[2], "w");
    if (!out) exit((perror(argv[2]), 1));
    fprintf(out, "// Where Thai words begin: the weights of thai.c, one character each. Made by tools/make-thai-words.c: do not edit.\n"
                 "#include \"thai-font.h\"\n\nconst int thai_words_all = %d;\nconst char thai_words[512][129] = {\n", bias);
    for (int i = 0; i < WEIGHTS; i += 128) fprintf(out, "    \"%.128s\",\n", weight + i);
    fprintf(out, "};\n");
    if (fclose(out)) exit((perror(argv[2]), 1));
    // How good is it?
    for (int file = 1; file < argc; file += 2) {
        struct places q = file == 1 ? p : load(argv[file]);
        size_t yes = 0, found = 0, right = 0;
        for (size_t i = 0; i < q.n; i++) {
            int sum = bias;
            for (int k = 0; k < GROUPS; k++) sum += weight[q.at[i][k]] - THAI_WORDS_ZERO;
            yes += q.yes[i], found += sum > 0, right += sum > 0 && q.yes[i];
        }
        printf("%s: %zu places, a word begins at %zu; found %zu, right %zu: precision %.3f, recall %.3f\n", argv[file], q.n, yes, found,
               right, (double)right / (double)found, (double)right / (double)yes);
    }
    return 0;
}
