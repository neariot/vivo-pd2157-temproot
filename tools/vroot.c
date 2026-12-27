/* vroot - host-side client for rootsockd over "adb forward tcp:39001"
 * usage: vroot 'id'   |  vroot -f script.sh  |  vroot -
 * env: VIVO_ADB_SERIAL (optional), VIVO_ROOT_PORT (default 39001),
 *      VROOT_TOKEN_FILE (default /tmp/vivo_root_token)
 *
 * Flow: read cached token -> connect 127.0.0.1:39001 -> send 4-byte len + token\ncmd
 * -> read output + 4-byte rc.  If connect fails, create "adb forward" once and retry.
 * If rc==125 (stale token after daemon restart), refresh token via adb shell and retry.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <arpa/inet.h>
#include <netinet/in.h>

#define DEF_SERIAL ""
#define DEF_PORT 39001

static char *read_file(const char *path, long *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);
    char *b = malloc(sz + 1);
    if (!b || fread(b, 1, sz, f) != (size_t)sz) { fclose(f); free(b); return NULL; }
    b[sz] = 0;
    fclose(f);
    if (out_len) *out_len = sz;
    return b;
}
static char *load_token(const char *path)
{
    char *t = read_file(path, NULL);
    if (!t) return NULL;
    char *nl = strchr(t, '\n');
    if (nl) *nl = 0;
    nl = strchr(t, '\r');
    if (nl) *nl = 0;
    if (!t[0]) { free(t); return NULL; }
    return t;
}

static int sh(const char *cmd)
{
    FILE *p = popen(cmd, "r");
    if (!p) return -1;
    int rc = pclose(p);
    return (rc >= 0 && WIFEXITED(rc)) ? WEXITSTATUS(rc) : -1;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: vroot 'cmd' | vroot -f file | vroot -\n");
        return 2;
    }
    const char *serial = getenv("VIVO_ADB_SERIAL");
    if (!serial) serial = DEF_SERIAL;
    const char *port_s = getenv("VIVO_ROOT_PORT");
    int port = port_s ? atoi(port_s) : DEF_PORT;
    const char *tokf = getenv("VROOT_TOKEN_FILE");
    if (!tokf) tokf = "/tmp/vivo_root_token";

    char *cmd;
    size_t clen;
    if (strcmp(argv[1], "-f") == 0 && argc > 2) {
        long l = 0;
        cmd = read_file(argv[2], &l);
        if (!cmd) { perror(argv[2]); return 2; }
        clen = (size_t)l;
    } else if (strcmp(argv[1], "-") == 0) {
        size_t cap = 65536, n = 0;
        cmd = malloc(cap);
        ssize_t r;
        while ((r = read(0, cmd + n, cap - n)) > 0) {
            n += (size_t)r;
            if (n == cap) { cap *= 2; cmd = realloc(cmd, cap); }
        }
        clen = n;
    } else {
        clen = strlen(argv[1]);
        cmd = malloc(clen + 1);
        memcpy(cmd, argv[1], clen + 1);
    }

    char *tok = load_token(tokf);
    int tried_forward = 0;

    for (int attempt = 0; attempt < 3; attempt++) {
        if (!tok) {
            char c[512];
            if (serial && *serial)
                snprintf(c, sizeof(c), "adb -s %s shell 'cat /data/local/tmp/root_token' > %s 2>/dev/null",
                         serial, tokf);
            else
                snprintf(c, sizeof(c), "adb shell 'cat /data/local/tmp/root_token' > %s 2>/dev/null",
                         tokf);
            sh(c);
            chmod(tokf, 0600);
            tok = load_token(tokf);
        }
        if (!tok) { fprintf(stderr, "vroot: no token\n"); return 2; }

        int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) { perror("socket"); return 2; }
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        sa.sin_port = htons(port);
        if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
            close(fd);
            if (!tried_forward) {
                char c[512];
                if (serial && *serial)
                    snprintf(c, sizeof(c), "adb -s %s forward tcp:%d tcp:%d >/dev/null 2>&1",
                             serial, port, port);
                else
                    snprintf(c, sizeof(c), "adb forward tcp:%d tcp:%d >/dev/null 2>&1",
                             port, port);
                sh(c);
                tried_forward = 1;
                continue;
            }
            perror("connect loopback rootsockd");
            fprintf(stderr, "vroot: port %d is not forwarded (is rootsockd running?)\n", port);
            return 2;
        }

        size_t tlen = strlen(tok), mlen = tlen + 1 + clen;
        char *msg = malloc(mlen + 1);
        memcpy(msg, tok, tlen);
        msg[tlen] = '\n';
        memcpy(msg + tlen + 1, cmd, clen);
        unsigned char hdr[4] = { (mlen >> 24) & 0xff, (mlen >> 16) & 0xff, (mlen >> 8) & 0xff, mlen & 0xff };
        if (write(fd, hdr, 4) != 4 || write(fd, msg, mlen) != (ssize_t)mlen) {
            perror("write"); close(fd); return 2;
        }
        size_t cap = 65536, len = 0;
        unsigned char *buf = malloc(cap);
        for (;;) {
            if (len + 65536 > cap) { cap *= 2; buf = realloc(buf, cap); }
            ssize_t r = read(fd, buf + len, cap - len);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;
            len += (size_t)r;
        }
        close(fd);
        if (len >= 4) {
            int rc = ((int)buf[len-4] << 24) | ((int)buf[len-3] << 16) | ((int)buf[len-2] << 8) | buf[len-1];
            fwrite(buf, 1, len - 4, stdout);
            fflush(stdout);
            if (rc == 125) { free(tok); tok = NULL; continue; }  /* stale token */
            return rc;
        }
        fprintf(stderr, "vroot: short reply\n");
        return 1;
    }
    return 1;
}
