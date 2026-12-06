/*
 * fdv_glibc_compat.c - lets libfdv.so (Linux) load on glibc 2.35 (Ubuntu 22.04 and newer)
 * when it is built on a newer glibc. The static libstdc++ calls __isoc23_strtoul (glibc 2.38)
 * and arc4random (glibc 2.36); the link wraps both (-Wl,--wrap=...) to these functions,
 * which use the older glibc calls.
 * License: BSD-2 (as the rest of the wrapper).
 */
#if defined(__linux__)
#include <stdlib.h>
#include <stdint.h>
#include <sys/random.h>

unsigned long __wrap___isoc23_strtoul(const char *s, char **end, int base)
{
    return strtoul(s, end, base);   /* C23 adds only the "0b" prefix, not used by libstdc++ here */
}

uint32_t __wrap_arc4random(void)
{
    uint32_t v = 0;
    while(getrandom(&v, sizeof v, 0) != (ssize_t)sizeof v) {}
    return v;
}
#endif
