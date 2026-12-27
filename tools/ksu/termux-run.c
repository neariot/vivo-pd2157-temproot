#define _GNU_SOURCE

#include <errno.h>
#include <grp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include <fcntl.h>

static void die(const char *what)
{
    fprintf(stderr, "termux-run: %s: %s\n", what, strerror(errno));
    exit(126);
}

static void trace(const char *step)
{
    if (getenv("TERMUX_RUN_TRACE") == NULL)
        return;

    dprintf(STDERR_FILENO, "termux-run trace: %s uid=%u euid=%u\n",
            step, (unsigned)getuid(), (unsigned)geteuid());
}

static void set_selinux_context(const char *context)
{
    const char *path = "/proc/self/attr/current";
    size_t len = strlen(context);
    int fd = open(path, O_WRONLY | O_CLOEXEC);

    trace("before setcon open");
    if (fd < 0)
        die("open /proc/self/attr/current");
    trace("before setcon write");
    if (write(fd, context, len) != (ssize_t)len)
        die("write /proc/self/attr/current");
    trace("after setcon write");
    if (close(fd) < 0)
        die("close /proc/self/attr/current");
    trace("after setcon close");
}

static void set_supplementary_groups(void)
{
    const char *spec = getenv("TERMUX_RUN_GROUPS");
    char *copy;
    char *cursor;
    char *token;
    gid_t *groups;
    size_t capacity = 1;
    size_t count = 0;

    if (!spec || !*spec || !strcmp(spec, "-")) {
        if (setgroups(0, NULL) < 0)
            die("setgroups");
        return;
    }

    for (const char *p = spec; *p; ++p) {
        if (*p == ',')
            ++capacity;
    }
    groups = calloc(capacity, sizeof(*groups));
    copy = strdup(spec);
    if (!groups || !copy) {
        errno = ENOMEM;
        die("allocate supplementary groups");
    }

    cursor = copy;
    while ((token = strtok_r(cursor, ",", &cursor))) {
        char *end = NULL;
        unsigned long value;

        errno = 0;
        value = strtoul(token, &end, 10);
        if (errno || !end || *end ||
            value > (unsigned long)((gid_t)-1)) {
            fprintf(stderr, "termux-run: invalid gid: %s\n", token);
            exit(2);
        }
        groups[count++] = (gid_t)value;
    }

    if (setgroups(count, groups) < 0)
        die("setgroups");
    free(copy);
    free(groups);
}

int main(int argc, char **argv)
{
    char *end = NULL;
    unsigned long parsed;
    uid_t uid;

    if (argc < 4) {
        fprintf(stderr,
                "usage: %s UID SELINUX_CONTEXT PROGRAM [ARGS...]\n",
                argv[0]);
        return 2;
    }

    errno = 0;
    parsed = strtoul(argv[1], &end, 10);
    if (errno || !end || *end || parsed > 0x7fffffffUL) {
        fprintf(stderr, "termux-run: invalid uid: %s\n", argv[1]);
        return 2;
    }
    uid = (uid_t)parsed;

    if (getuid() != 0 && geteuid() != 0) {
        fprintf(stderr, "termux-run: must start as root\n");
        return 126;
    }

    trace("before setgroups");
    set_supplementary_groups();
    trace("after setgroups");
    if (setresgid(uid, uid, uid) < 0)
        die("setresgid");
    trace("after setresgid");
    if (setresuid(uid, uid, uid) < 0)
        die("setresuid");
    trace("after setresuid");

    set_selinux_context(argv[2]);
    trace("before execv");
    execv(argv[3], &argv[3]);
    die("execv");
}
