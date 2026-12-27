#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define BENCH_W 1920
#define BENCH_H 1080

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static GLuint compile(GLenum type, const char *src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(sh, sizeof(log), NULL, log);
        fprintf(stderr, "shader compile failed: %s\n", log);
        exit(2);
    }
    return sh;
}

static GLuint make_program(const char *fs_src) {
    static const char *vs_src =
        "#version 300 es\n"
        "in vec2 p;\n"
        "out vec2 uv;\n"
        "void main(void) { uv = p * 0.5 + 0.5; gl_Position = vec4(p, 0.0, 1.0); }\n";
    GLuint vs = compile(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fs_src);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "p");
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(prog, sizeof(log), NULL, log);
        fprintf(stderr, "program link failed: %s\n", log);
        exit(3);
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

static void bench_clear(double seconds) {
    const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    (void)quad;
    unsigned long frames = 0;
    double start = now_s();
    while (now_s() - start < seconds) {
        for (int i = 0; i < 50; i++) {
            glClearColor(0.25f, 0.5f, 0.75f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
        }
        glFinish();
        frames += 50;
    }
    double elapsed = now_s() - start;
    double fps = (double)frames / elapsed;
    printf("CLEAR: frames=%lu elapsed=%.3fs fps=%.1f MPix/s=%.1f\n",
           frames, elapsed, fps,
           fps * (double)BENCH_W * (double)BENCH_H / 1e6);
}

static void bench_shader(double seconds) {
    static const char *fs_src =
        "#version 300 es\n"
        "precision highp float;\n"
        "in vec2 uv; uniform float u; out vec4 o;\n"
        "void main(void) {\n"
        "  float x = u + uv.x * 3.0 + uv.y * 5.0;\n"
        "  for (int i = 0; i < 128; i++) x = fract(sin(x) * 43758.5453);\n"
        "  o = vec4(x, fract(x * 3.1), fract(x * 7.7), 1.0);\n"
        "}\n";
    static const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    GLuint prog = make_program(fs_src);
    GLint loc_u = glGetUniformLocation(prog, "u");
    GLuint vao = 0, vbo = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
    glUseProgram(prog);

    unsigned long frames = 0;
    double start = now_s();
    while (now_s() - start < seconds) {
        for (int i = 0; i < 10; i++) {
            glUniform1f(loc_u, (float)((frames + (unsigned long)i) % 1000) * 0.01f);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
        glFinish();
        frames += 10;
    }
    double elapsed = now_s() - start;
    double fps = (double)frames / elapsed;
    printf("SHADER128: frames=%lu elapsed=%.3fs fps=%.1f MPix/s=%.1f\n",
           frames, elapsed, fps,
           fps * (double)BENCH_W * (double)BENCH_H / 1e6);
    glDeleteBuffers(1, &vbo);
    glDeleteVertexArrays(1, &vao);
    glDeleteProgram(prog);
}

int main(void) {
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, NULL, NULL)) {
        fprintf(stderr, "EGL init failed: 0x%x\n", eglGetError());
        return 1;
    }
    if (!eglBindAPI(EGL_OPENGL_ES_API)) {
        fprintf(stderr, "eglBindAPI failed: 0x%x\n", eglGetError());
        return 1;
    }
    const EGLint cfg_attrs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8, EGL_NONE
    };
    EGLConfig cfg = NULL;
    EGLint ncfg = 0;
    if (!eglChooseConfig(dpy, cfg_attrs, &cfg, 1, &ncfg) || ncfg < 1) {
        fprintf(stderr, "eglChooseConfig failed: 0x%x\n", eglGetError());
        return 1;
    }
    const EGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attrs);
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE,
                                                 EGL_NO_SURFACE, ctx)) {
        fprintf(stderr, "EGL context failed: 0x%x\n", eglGetError());
        return 1;
    }

    printf("GL_VENDOR: %s\n", glGetString(GL_VENDOR));
    printf("GL_RENDERER: %s\n", glGetString(GL_RENDERER));
    printf("GL_VERSION: %s\n", glGetString(GL_VERSION));

    GLuint fb = 0, rb = 0;
    glGenFramebuffers(1, &fb);
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, BENCH_W, BENCH_H);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                              GL_RENDERBUFFER, rb);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "FBO incomplete: 0x%x\n",
                glCheckFramebufferStatus(GL_FRAMEBUFFER));
        return 1;
    }
    glViewport(0, 0, BENCH_W, BENCH_H);

    double seconds = 3.0;
    if (getenv("BENCH_SECONDS") != NULL) {
        seconds = atof(getenv("BENCH_SECONDS"));
        if (seconds <= 0.0) seconds = 3.0;
    }

    bench_clear(seconds);
    bench_shader(seconds);
    printf("GL error: 0x%x\n", glGetError());

    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(dpy, ctx);
    eglTerminate(dpy);
    return 0;
}
