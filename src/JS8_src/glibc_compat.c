/* glibc compatibility of libjs8.so (Linux x86_64), so that a library built on a new system
   loads on glibc 2.35 (Ubuntu 22.04, Debian 12):
   - fmod / fmodf: glibc 2.38 gave them new symbol versions; called through these wrappers
     (ld --wrap=fmod, --wrap=fmodf), bound to the base versions @GLIBC_2.2.5;
   - __isoc23_strtoul / arc4random (glibc 2.38 / 2.36), called by the static libstdc++:
     wrapped (ld --wrap) to strtoul / getrandom. */
#if defined(__linux__) && defined(__x86_64__)
#include <stdlib.h>
#include <stdint.h>
#include <sys/types.h>
#include <sys/random.h>

__asm__(".symver fmod,fmod@GLIBC_2.2.5");
__asm__(".symver fmodf,fmodf@GLIBC_2.2.5");
double fmod(double, double);
float fmodf(float, float);
double __wrap_fmod(double x, double y)
{
    return fmod(x, y);
}
float __wrap_fmodf(float x, float y)
{
    return fmodf(x, y);
}

unsigned long __wrap___isoc23_strtoul(const char *s, char **end, int base)
{
    return strtoul(s, end, base);
}

uint32_t __wrap_arc4random(void)
{
    uint32_t v = 0;
    while(getrandom(&v, sizeof v, 0) != (ssize_t)sizeof v) {}
    return v;
}
#endif
