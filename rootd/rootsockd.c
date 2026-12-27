/* rootsockd - in-memory root command daemon for vivo PD2157 GhostLock (u:r:kernel:s0)
 *
 * Listens on TCP 127.0.0.1:39001 only.  Client (rootc) sends the command text,
 * shuts down its write side; daemon runs it via /system/bin/sh -c as root,
 * streams stdout+stderr back and appends a 4-byte big-endian exit status.
 * No files, no polling: one socket round trip per command.
 *
 * (A unix socket in /data/local/tmp was tried first: the inode is labelled
 *  shell_data_file and the shell domain is denied connectto, so loopback TCP
 *  is used instead - shell (uid 2000) is allowed to connect to 127.0.0.1.)
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <poll.h>
#include <arpa/inet.h>
#include <netinet/in.h>

#define SOCK_PORT 39001
#define LOG_FILE  "/data/local/tmp/root_loop.log"
#define TOKEN_FILE "/data/local/tmp/root_token"
#define MAX_CMD   (1 << 20)

static char g_token[40];

static void logline(const char *fmt, ...)
{
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    int fd = open(LOG_FILE, O_WRONLY | O_APPEND | O_CREAT, 0666);
    if (fd < 0)
        return;
    dprintf(fd, "%s\n", msg);
    close(fd);
}
static void stamp(char *buf, size_t n)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(buf, n, "%a %b %e %H:%M:%S %Z %Y", &tm);
}

static void write_be32(int fd, int v)
{
    unsigned char b[4] = { (v >> 24) & 0xff, (v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff };
    ssize_t off = 0;
    while (off < 4) {
        ssize_t r = write(fd, b + off, 4 - off);
        if (r <= 0) {
            if (r < 0 && errno == EINTR)
                continue;
            break;
        }
        off += r;
    }
}

/* Run "sh -c cmd" as root; child stdout+stderr go to outfd. */
static int run_shell(const char *cmd, int outfd)
{
    pid_t pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0)
            dup2(devnull, 0);
        dup2(outfd, 1);
        dup2(outfd, 2);
        /* Dynamic bionic binaries (toybox ping/nc etc.) route connect()
         * through libnetd_client -> fwmarkd.  For a uid 0 process in the
         * kernel domain the ON_CONNECT reply is -EMSGSIZE, so unless this
         * flag is set every such connect() fails with "Message too long".
         * libnetd_client honours the flag only when euid == 0. */
        setenv("ANDROID_NO_USE_FWMARK_CLIENT", "1", 1);
        execl("/system/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0) {
        if (errno != EINTR)
            return -1;
    }
    if (WIFEXITED(st))
        return WEXITSTATUS(st);
    if (WIFSIGNALED(st))
        return 128 + WTERMSIG(st);
    return 1;
}

/* read exactly n bytes; returns 0 on success */
static int read_full(int fd, void *buf, size_t n)
{
    size_t off = 0;
    while (off < n) {
        ssize_t r = read(fd, (char *)buf + off, n - off);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return -1;
        off += (size_t)r;
    }
    return 0;
}
static void handle_socket(int fd)
{
    unsigned char hdr[4];
    if (read_full(fd, hdr, 4) != 0) {
        close(fd);
        return;
    }
    size_t len = ((size_t)hdr[0] << 24) | ((size_t)hdr[1] << 16) |
                 ((size_t)hdr[2] << 8) | hdr[3];
    if (len == 0 || len > MAX_CMD) {
        write_be32(fd, 124);
        close(fd);
        return;
    }
    char *cmd = malloc(len + 1);
    if (!cmd || read_full(fd, cmd, len) != 0) {
        free(cmd);
        close(fd);
        return;
    }
    cmd[len] = 0;

    /* first line must be the token from /data/local/tmp/root_token */
    const char *p = cmd;
    if (g_token[0]) {
        char *nl = strchr(cmd, '\n');
        if (!nl || (size_t)(nl - cmd) != strlen(g_token) ||
            memcmp(cmd, g_token, strlen(g_token)) != 0) {
            write_be32(fd, 125);
            close(fd);
            free(cmd);
            return;
        }
        p = nl + 1;
    }
    int rc = 0;
    while (*p == ' ' || *p == '\t' || *p == '\n')
        p++;
    if (*p)
        rc = run_shell(p, fd);
    write_be32(fd, rc);
    shutdown(fd, SHUT_WR);
    close(fd);
    free(cmd);

    char ts[64];
    stamp(ts, sizeof(ts));
    logline("cmd done rc=%d at %s", rc, ts);
}

static void daemonize(void)
{
    pid_t p = fork();
    if (p < 0)
        _exit(1);
    if (p > 0)
        _exit(0);
    setsid();
    int dn = open("/dev/null", O_RDWR);
    if (dn >= 0) {
        dup2(dn, 0);
        dup2(dn, 1);
        dup2(dn, 2);
        if (dn > 2)
            close(dn);
    }
}

int main(int argc, char **argv)
{
    int foreground = (argc > 1 && strcmp(argv[1], "-f") == 0);
    signal(SIGPIPE, SIG_IGN);

    if (!foreground)
        daemonize();

    char ctx[256] = "?";
    int cf = open("/proc/self/attr/current", O_RDONLY);
    if (cf >= 0) {
        ssize_t n = read(cf, ctx, sizeof(ctx) - 1);
        if (n > 0) {
            while (n > 0 && (ctx[n - 1] == '\n' || ctx[n - 1] == 0))
                ctx[--n] = 0;
        }
        close(cf);
    }

    int lfd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (lfd < 0) {
        logline("socket: %s", strerror(errno));
        return 1;
    }
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = htons(SOCK_PORT);
    if (bind(lfd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        logline("bind 127.0.0.1:%d: %s", SOCK_PORT, strerror(errno));
        return 1;
    }
    if (listen(lfd, 32) != 0) {
        logline("listen: %s", strerror(errno));
        return 1;
    }

    /* per-run auth token, readable by shell (uid 2000) only via the file */
    {
        unsigned char rnd[16];
        int ufd = open("/dev/urandom", O_RDONLY);
        if (ufd >= 0 && read(ufd, rnd, sizeof(rnd)) == (ssize_t)sizeof(rnd)) {
            for (size_t i = 0; i < sizeof(rnd); i++)
                snprintf(g_token + i * 2, 3, "%02x", rnd[i]);
            int tfd = open(TOKEN_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (tfd >= 0) {
                dprintf(tfd, "%s\n", g_token);
                close(tfd);
                chmod(TOKEN_FILE, 0644);
            }
        }
        if (ufd >= 0)
            close(ufd);
    }

    char ts[64];
    stamp(ts, sizeof(ts));
    logline("root_loop start %s kind=rootsockd pid=%d uid=%d ctx=%s", ts, (int)getpid(), (int)getuid(), ctx);

    for (;;) {
        struct pollfd pf;
        pf.fd = lfd;
        pf.events = POLLIN;
        int pr = poll(&pf, 1, -1);
        if (pr < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        int cfd = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
        if (cfd < 0)
            continue;
        struct ucred cr;
        socklen_t crl = sizeof(cr);
        cr.uid = (uid_t)-1;
        if (getsockopt(cfd, SOL_SOCKET, SO_PEERCRED, &cr, &crl) == 0 &&
            (int)cr.uid >= 0 &&
            !(cr.uid == 0 || cr.uid == 1000 || cr.uid == 2000)) {
            logline("reject peer uid=%d", (int)cr.uid);
            write_be32(cfd, 126);
            close(cfd);
            continue;
        }
        handle_socket(cfd);
    }
    return 0;
}
