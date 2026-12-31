// The sun and four planets: floating point, 64 bits. The numbers are those of the Computer Language Benchmarks Game
#include <math.h>
#include <stdio.h>
#define YEAR 365.24
#define SUN (4 * 3.141592653589793 * 3.141592653589793)
static struct body { double x[3], v[3], m; } b[] = {
    { { 0, 0, 0 }, { 0, 0, 0 }, SUN },
    { { 4.84143144246472090e+00, -1.16032004402742839e+00, -1.03622044471123109e-01 }, { 1.66007664274403694e-03 * YEAR, 7.69901118419740425e-03 * YEAR, -6.90460016972063023e-05 * YEAR }, 9.54791938424326609e-04 * SUN },
    { { 8.34336671824457987e+00, 4.12479856412430479e+00, -4.03523417114321381e-01 }, { -2.76742510726411831e-03 * YEAR, 4.99852801234917238e-03 * YEAR, 2.30417297573763929e-05 * YEAR }, 2.85885980666130812e-04 * SUN },
    { { 1.28943695621391310e+01, -1.51111514016986312e+01, -2.23307578892655734e-01 }, { 2.96460137564761618e-03 * YEAR, 2.37847173959480950e-03 * YEAR, -2.96589568540237556e-05 * YEAR }, 4.36624404335156298e-05 * SUN },
    { { 1.53796971148509165e+01, -2.59193146099879641e+01, 1.79258772950371181e-01 }, { 2.68067772490389322e-03 * YEAR, 1.62824170038242295e-03 * YEAR, -9.51592254519715870e-05 * YEAR }, 5.15138902046611451e-05 * SUN },
};
enum { N = sizeof b / sizeof *b };

static double energy(void)
{
    double e = 0;
    for (int i = 0; i < N; i++) {
        e += .5 * b[i].m * (b[i].v[0] * b[i].v[0] + b[i].v[1] * b[i].v[1] + b[i].v[2] * b[i].v[2]);
        for (int j = i + 1; j < N; j++) {
            double d[3], s = 0;
            for (int k = 0; k < 3; k++) d[k] = b[i].x[k] - b[j].x[k], s += d[k] * d[k];
            e -= b[i].m * b[j].m / sqrt(s);
        }
    }
    return e;
}

int main(void)
{
    for (int k = 0; k < 3; k++) {
        double p = 0;
        for (int i = 0; i < N; i++) p += b[i].v[k] * b[i].m;
        b[0].v[k] = -p / SUN;
    }
    printf("nbody %.9f\n", energy());
    for (int step = 0; step < 20000; step++) {
        for (int i = 0; i < N; i++)
            for (int j = i + 1; j < N; j++) {
                double d[3], s = 0;
                for (int k = 0; k < 3; k++) d[k] = b[i].x[k] - b[j].x[k], s += d[k] * d[k];
                const double m = .01 / (s * sqrt(s));
                for (int k = 0; k < 3; k++) b[i].v[k] -= d[k] * b[j].m * m, b[j].v[k] += d[k] * b[i].m * m;
            }
        for (int i = 0; i < N; i++)
            for (int k = 0; k < 3; k++) b[i].x[k] += .01 * b[i].v[k];
    }
    printf("nbody %.9f\n", energy());
}
