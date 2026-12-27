/* rootc - tiny device-side client for rootsockd over loopback TCP.
 * Usage: rootc 'shell command'   |   rootc -f script.sh
 * Sends the token and command to 127.0.0.1:39001, prints the combined
 * stdout/stderr, and exits with the remote exit status.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netinet/in.h>

#define SOCK_PORT 39001
#define TOKEN_FILE "/data/local/tmp/root_token"

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: rootc 'cmd' | rootc -f file\n");
        return 2;
    }
    char *cmd = NULL;
    size_t clen = 0;
    if (strcmp(argv[1], "-f") == 0 && argc > 2) {
        FILE *f = fopen(argv[2], "rb");
        if (!f) { perror(argv[2]); return 2; }
        if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 2; }
        long sz = ftell(f);
        rewind(f);
        cmd = malloc(sz + 1);
        if (!cmd || fread(cmd, 1, sz, f) != (size_t)sz) { fclose(f); return 2; }
        cmd[sz] = 0;
        clen = (size_t)sz;
        fclose(f);
    } else {
        clen = strlen(argv[1]);
        cmd = malloc(clen + 1);
        memcpy(cmd, argv[1], clen + 1);
    }

    /* prepend the daemon's per-run token line */
    char tok[64] = {0};
    {
        FILE *tf = fopen(TOKEN_FILE, "r");
        if (tf) {
            if (fgets(tok, sizeof(tok), tf)) {
                size_t tl = strlen(tok);
                while (tl > 0 && (tok[tl - 1] == '\n' || tok[tl - 1] == '\r'))
                    tok[--tl] = 0;
            }
            fclose(tf);
        }
    }
    size_t tlen = strlen(tok);
    char *msg = NULL;
    size_t mlen = 0;
    if (tlen) {
        mlen = tlen + 1 + clen;
        msg = malloc(mlen + 1);
        memcpy(msg, tok, tlen);
        msg[tlen] = '\n';
        memcpy(msg + tlen + 1, cmd, clen);
    } else {
        msg = cmd;
        mlen = clen;
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { perror("socket"); return 2; }
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = htons(SOCK_PORT);
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        perror("connect 127.0.0.1:39001");
        return 2;
    }
    size_t off = 0;
    unsigned char hdr[4] = { (mlen >> 24) & 0xff, (mlen >> 16) & 0xff, (mlen >> 8) & 0xff, mlen & 0xff };
    while (off < 4) {
        ssize_t w = write(fd, hdr + off, 4 - off);
        if (w <= 0) { if (errno == EINTR) continue; perror("write"); return 2; }
        off += (size_t)w;
    }
    off = 0;
    while (off < mlen) {
        ssize_t w = write(fd, msg + off, mlen - off);
        if (w <= 0) { if (errno == EINTR) continue; perror("write"); return 2; }
        off += (size_t)w;
    }

    size_t cap = 65536, len = 0;
    unsigned char *buf = malloc(cap);
    for (;;) {
        if (len + 65536 > cap) {
            cap *= 2;
            unsigned char *n = realloc(buf, cap);
            if (!n) { perror("realloc"); return 2; }
            buf = n;
        }
        ssize_t r = read(fd, buf + len, cap - len);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        len += (size_t)r;
    }
    close(fd);
    int rc = 1;
    if (len >= 4) {
        unsigned char *p = buf + len - 4;
        rc = (p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
        len -= 4;
        if (len > 0)
            fwrite(buf, 1, len, stdout);
        fflush(stdout);
    } else {
        fprintf(stderr, "rootc: short reply (%zu bytes)\n", len);
    }
    return rc;
}
