#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern char **environ;

int main(int argc, char **argv)
{
    static const char target[] = "/system/bin/su";
    char **args = calloc((size_t)argc + 1, sizeof(*args));
    int i;

    if (!args) {
        perror("calloc");
        return 2;
    }
    args[0] = (char *)target;
    for (i = 1; i < argc; i++)
        args[i] = argv[i];
    execve(target, args, environ);
    fprintf(stderr, "execve(%s) failed: errno=%d (%s)\n",
            target, errno, strerror(errno));
    return 111;
}
