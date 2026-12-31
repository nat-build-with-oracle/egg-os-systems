// Draws once with the vc4 of Mesa on its stand-in for the kernel (drm-shim), so that it compiles one program of orb-chip.frag and prints the words (mesa-25.2.4.patch).
// Each number of ours gets a value of its own, 1000.5 + n, and its name is printed: that is how code.py finds it in the stream.
//   dump orb-chip.frag '#define SKY
//   ' WIDTH HEIGHT
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <fcntl.h>
#include <gbm.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int n, char **a)
{
    static char t[65536]; FILE *f = fopen(a[1], "r"); if (!f || !fread(t, 1, sizeof t - 1, f)) return 2; (void)n;
    const char *with = a[2]; const int w = atoi(a[3]), h = atoi(a[4]);
    const int fd = open("/dev/dri/renderD128", O_RDWR); struct gbm_device *g = gbm_create_device(fd); if (!g) return perror("gbm"), 1;
    const EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, g, NULL); EGLConfig c; EGLint k;
    if (!eglInitialize(d, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API) || !eglChooseConfig(d, (EGLint[]){ EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE }, &c, 1, &k) || !k) return 1;
    const EGLContext x = eglCreateContext(d, c, EGL_NO_CONTEXT, (EGLint[]){ EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE }); if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, x)) return 1;
    GLuint tex[4], fb; glGenTextures(4, tex); glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    const int size[4][2] = { { w, h }, { w / 2, h / 2 }, { 1024, 1 }, { 96, 1 } };
    static unsigned char none[1 << 23];
    for (int i = 0; i < 4; i++) { glActiveTexture(GL_TEXTURE0 + i), glBindTexture(GL_TEXTURE_2D, tex[i]);
        const GLenum kind = i < 2 ? GL_RGBA : i == 2 ? GL_LUMINANCE_ALPHA : GL_LUMINANCE; glTexImage2D(GL_TEXTURE_2D, 0, kind, size[i][0], size[i][1], 0, kind, GL_UNSIGNED_BYTE, none);
        const int filter = i == 3 ? GL_NEAREST : GL_LINEAR; glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter), glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, i == 2 ? GL_REPEAT : GL_CLAMP_TO_EDGE), glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE); }
    glGenFramebuffers(1, &fb), glBindFramebuffer(GL_FRAMEBUFFER, fb), glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[0], 0);
    const GLuint p = glCreateProgram();
    for (int i = 0; i < 2; i++) { const GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); const char *parts[2] = { i ? with : "", i ? t : "attribute vec2 to; void main() { gl_Position = vec4(to, 0.0, 1.0); }" };
        GLint good; char why[4000] = ""; glShaderSource(s, 2, parts, NULL), glCompileShader(s), glGetShaderiv(s, GL_COMPILE_STATUS, &good); if (!good) return glGetShaderInfoLog(s, sizeof why, NULL, why), fprintf(stderr, "%s\n", why), 1; glAttachShader(p, s); }
    glBindAttribLocation(p, 0, "to"), glLinkProgram(p); GLint good; glGetProgramiv(p, GL_LINK_STATUS, &good); if (!good) return fprintf(stderr, "link\n"), 1; glUseProgram(p);
    GLint many; glGetProgramiv(p, GL_ACTIVE_UNIFORMS, &many); int next = 0;
    for (int i = 0; i < many; i++) { char name[100]; GLint one; GLenum type; glGetActiveUniform(p, i, sizeof name, NULL, &one, &type, name); const GLint l = glGetUniformLocation(p, name);
        if (type == GL_SAMPLER_2D) { glUniform1i(l, !strcmp(name, "sky") ? 1 : !strcmp(name, "tongues") ? 2 : 3); continue; }
        const int parts = type == GL_FLOAT ? 1 : type == GL_FLOAT_VEC2 ? 2 : type == GL_FLOAT_VEC3 ? 3 : 4; const float v[4] = { 1000.5f + next, 1001.5f + next, 1002.5f + next, 1003.5f + next };
        for (int j = 0; j < parts; j++) fprintf(stderr, "ORB name %g %s %d\n", v[j], name, j);
        if (parts == 1) glUniform1fv(l, 1, v); else if (parts == 2) glUniform2fv(l, 1, v); else if (parts == 3) glUniform3fv(l, 1, v); else glUniform4fv(l, 1, v); next += parts; }
    static const float at[] = { -1, -1, 1, -1, -1, 1, 1, 1 }; glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, at), glEnableVertexAttribArray(0), glViewport(0, 0, w, h), glClear(GL_COLOR_BUFFER_BIT), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), glFinish();
    fprintf(stderr, "gl error %x\n", glGetError()); return 0;
}
