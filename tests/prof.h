/* A sampling profiler for the benchmark, on Windows only: with
 * BRODALF_PROFILE set, every thread of the process is looked at about once
 * a millisecond, and prof_phase prints, for the step that just ended, the
 * functions most often on a thread's stack (with the time spent in each
 * as a share of the samples) and then starts counting again. Elsewhere it
 * does nothing; use perf or gdb there. */
#ifndef BRODALF_PROF_H
#define BRODALF_PROF_H

#ifdef _WIN32
void prof_start(void);
void prof_phase(const char *what);
#else
static inline void prof_start(void) {}
static inline void prof_phase(const char *what) { (void)what; }
#endif

#endif
