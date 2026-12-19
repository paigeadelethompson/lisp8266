/*
 * syscalls.c - newlib stubs needed by the SDK's libc on ESP8266.
 */
#include <reent.h>

int _getpid_r(struct _reent *r)
{
    (void)r;
    return 1;
}

int _kill_r(struct _reent *r, int pid, int sig)
{
    (void)r;
    (void)pid;
    (void)sig;
    return -1;
}
