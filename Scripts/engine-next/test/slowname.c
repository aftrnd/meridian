/* The lookup of the Mac's own name takes SLOW_NAME seconds and fails, as on a network whose name server never answers. */
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static int slow(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res)
{
    const char *s = getenv("SLOW_NAME"), *log = getenv("SLOW_NAME_LOG");
    char own[256] = "";
    gethostname(own, sizeof(own));
    if (s && node && !strcasecmp(node, own))
    {
        FILE *f = log ? fopen(log, "a") : NULL;
        if (f) { fprintf(f, "%ld pid %d %s asks for the own name\n", (long)time(NULL), getpid(), getprogname()); fclose(f); }
        sleep(atoi(s));
        return EAI_NONAME;
    }
    return getaddrinfo(node, service, hints, res);
}
__attribute__((used, section("__DATA,__interpose"))) static struct { const void *n, *o; } hook = { slow, getaddrinfo };
