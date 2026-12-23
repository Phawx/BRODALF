/* The processor time this process took, all its threads, in ms: what a test
 * compares, as the clock also shows how busy the computer is. */
#ifndef CPU_MS_H
#define CPU_MS_H

#include <stdint.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/resource.h>
#endif

static int64_t cpu_ms(void)
{
#ifdef _WIN32
    FILETIME a, b, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u)) return 0;
    return (int64_t)((((uint64_t)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((uint64_t)u.dwHighDateTime << 32 | u.dwLowDateTime)) / 10000);
#else
    struct rusage u;
    if (getrusage(RUSAGE_SELF, &u) != 0) return 0;
    return (int64_t)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1000 + (u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1000;
#endif
}

#endif
