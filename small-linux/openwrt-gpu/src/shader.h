// A shader file, made into a program for the chip, and what it is drawn on. For glow.c and test/same.c.
// A file with "#ifdef VERTEX" in it brings its own part for the corners of a grid: what depends only on the time, or changes slowly from place to place, is worked out there
// and not for each pixel. Any other file gets the whole picture as one square.
#include <GLES2/gl2.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
enum { GRID_X = 64, GRID_Y = 36 };                         // 32 by 18 is too coarse where the swirl turns: up to 23 of 255 off
static const char *const ALL_V = "attribute vec3 at; void main() { gl_Position = vec4(at, 1.0); }";

static GLuint program_with(const char *with, const char *v, const char *f)     // with: lines "#define ..." in front of both parts
{
    const GLuint p = glCreateProgram();
    for (int i = 0; i < 2; i++) {
        const GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        const char *const parts[3] = { with, !i && v == f ? "#define VERTEX\n" : "", i ? f : v };
        GLint good; char why[2000] = "";
        glShaderSource(s, 3, parts, NULL), glCompileShader(s), glGetShaderiv(s, GL_COMPILE_STATUS, &good);
        if (!good) return glGetShaderInfoLog(s, sizeof why, NULL, why), fprintf(stderr, "glow: the shader: %s\n", why), 0;
        glAttachShader(p, s);
    }
    glBindAttribLocation(p, 0, "at"), glBindAttribLocation(p, 1, "ink"), glLinkProgram(p);
    GLint good; char why[2000] = "";
    glGetProgramiv(p, GL_LINK_STATUS, &good);
    if (!good) return glGetProgramInfoLog(p, sizeof why, NULL, why), fprintf(stderr, "glow: the shader does not fit into the chip: %s\n", why), 0;
    return p;
}
static GLuint program(const char *v, const char *f) { return program_with("", v, f); }
__attribute__((unused)) static GLuint program_of(const char *text) { return program(strstr(text, "#ifdef VERTEX") ? text : ALL_V, text); }

static GLfloat grid_at[(GRID_X + 1) * (GRID_Y + 1)][3];
static GLushort grid_by[GRID_X * GRID_Y][6];
static void grid(void)
{
    for (int y = 0; y <= GRID_Y; y++) for (int x = 0; x <= GRID_X; x++) {
        GLfloat *g = grid_at[y * (GRID_X + 1) + x];
        g[0] = 2.0f * (float)x / GRID_X - 1, g[1] = 2.0f * (float)y / GRID_Y - 1;
    }
    for (int y = 0; y < GRID_Y; y++) for (int x = 0; x < GRID_X; x++) {
        const GLushort i = (GLushort)(y * (GRID_X + 1) + x), up = (GLushort)(i + GRID_X + 1), six[6] = { i, i + 1, up, up, i + 1, up + 1 };
        memcpy(grid_by[y * GRID_X + x], six, sizeof six);
    }
}
static void draw_grid(void)
{
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, grid_at), glEnableVertexAttribArray(0);
    glDrawElements(GL_TRIANGLES, GRID_X * GRID_Y * 6, GL_UNSIGNED_SHORT, grid_by);
}

// ---- the orb, in two passes: first all that is soft, into a picture half as wide and as high; then the edges, with the first one drawn out behind them. The chip has some 280
// instructions for a pixel of the soft part, and it was the most of its work
struct orb_look { float time, level, peak, bass, voice, power, smaller, reach; const unsigned char *spectrum; bool grey; };       // reach: how long a bar may be, 0.20 or less
enum { TONGUES = 1024, SKY = 2 };
struct orb { GLuint sky[2], top[4], from[3], onto; int w, h; };                 // from: spectrum, tongues, the soft part

static GLuint orb_texture(GLint wrap)
{
    GLuint t;
    glGenTextures(1, &t), glBindTexture(GL_TEXTURE_2D, t), glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    const GLenum how[4][2] = { { GL_TEXTURE_MIN_FILTER, GL_LINEAR }, { GL_TEXTURE_MAG_FILTER, GL_LINEAR }, { GL_TEXTURE_WRAP_S, (GLenum)wrap }, { GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE } };
    for (int i = 0; i < 4; i++) glTexParameteri(GL_TEXTURE_2D, how[i][0], (GLint)how[i][1]);
    return t;
}
static bool orb_new(struct orb *o, const char *text)           // text: orb.frag
{
    static const char *const sky[2] = { "#define SKY\n", "#define SKY\n#define FLAMES\n" }, *const top[4] = { "", "#define FLAMES\n", "#define FLAMES\n#define RISING\n", "#define GREY\n" };
    for (int i = 0; i < 2; i++) if (!(o->sky[i] = program_with(sky[i], text, text))) return false;
    for (int i = 0; i < 4; i++) if (!(o->top[i] = program_with(top[i], text, text))) return false;
    for (int i = 0; i < 3; i++) o->from[i] = orb_texture(i == 1 ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    return glGenFramebuffers(1, &o->onto), grid(), true;
}
static void orb_with(GLuint p, const struct orb_look *l, int w, int h)
{
    const struct { const char *name; float is; } all[] = { { "time", l->time }, { "level", l->level }, { "peak", l->peak }, { "bass", l->bass }, { "voice", l->voice }, { "power", l->power }, { "smaller", l->smaller }, { "reach", l->reach } };
    glUseProgram(p);
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) glUniform1f(glGetUniformLocation(p, all[i].name), all[i].is);
    glUniform2f(glGetUniformLocation(p, "size"), (float)w, (float)h);
}
static bool orb_draw(struct orb *o, GLuint to, int w, int h, const struct orb_look *l)         // to: 0 is the window
{
    const int sw = (w + SKY - 1) / SKY, sh = (h + SKY - 1) / SKY; const bool flames = l->power > 0;
    glActiveTexture(GL_TEXTURE0), glBindTexture(GL_TEXTURE_2D, o->from[2]);
    if (o->w != sw || o->h != sh) glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, o->w = sw, o->h = sh, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glBindTexture(GL_TEXTURE_2D, 0), glBindFramebuffer(GL_FRAMEBUFFER, o->onto), glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, o->from[2], 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
    orb_with(o->sky[flames], l, w, h), glViewport(0, 0, sw, sh), glClear(GL_COLOR_BUFFER_BIT), draw_grid();

    glBindFramebuffer(GL_FRAMEBUFFER, to), glViewport(0, 0, w, h), glClear(GL_COLOR_BUFFER_BIT);
    const GLuint p = o->top[l->grey ? 3 : !flames ? 0 : l->power < 0.999f ? 2 : 1];
    orb_with(p, l, w, h);
    static const char *const name[3] = { "spectrum", "tongues", "sky" };
    for (int i = 0; i < 3; i++) glUniform1i(glGetUniformLocation(p, name[i]), i), glActiveTexture(GL_TEXTURE0 + (GLenum)i), glBindTexture(GL_TEXTURE_2D, o->from[i]);
    glActiveTexture(GL_TEXTURE0), glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, 256, 1, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, l->spectrum);
    if (flames) {                                              // each angle once here, and not in each pixel
        static unsigned char lick[TONGUES][2];
        const float t = l->time, turn = 6.28318531f, f0 = fmodf(t * 9, turn), f1 = fmodf(1.3f - t * 6.5f, turn), f2 = fmodf(-t * 14, turn);
        for (int i = 0; i < TONGUES; i++) {
            const float a = ((float)i + 0.5f) * turn / TONGUES, n = 0.5f + 0.5f * sinf(a * 7 + f0) * sinf(a * 13 + f1), n2 = 0.5f + 0.5f * sinf(a * 23 + f2);
            lick[i][0] = (unsigned char)((0.07f + 0.17f * n + 0.05f * n2) * (0.55f + 0.65f * (0.5f + 0.5f * sinf(a))) / 0.36f * 255 + 0.5f), lick[i][1] = (unsigned char)((0.9f + 0.5f * n2) / 1.4f * 255 + 0.5f);
        }
        glActiveTexture(GL_TEXTURE1), glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, TONGUES, 1, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, lick), glActiveTexture(GL_TEXTURE0);
    }
    return draw_grid(), true;
}
// Each program once, before anybody looks: the driver finishes a program only when it is used for the first time, and on the Pi 3 that took 150 to 217 ms
static bool orb_warm(struct orb *o, GLuint to, int w, int h)
{
    static const unsigned char none[256]; bool good = true;
    static const struct { float power; bool grey; } all[] = { { 0, false }, { .5f, false }, { 1, false }, { 0, true } };
    for (int i = 0; i < 4; i++) good = good && orb_draw(o, to, w, h, &(struct orb_look){ .power = all[i].power, .grey = all[i].grey, .reach = .16f, .spectrum = none });
    return glFinish(), good;
}
