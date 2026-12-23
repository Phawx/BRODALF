/* Loaded with LD_PRELOAD into brodalf-cli (Linux): Ctrl+C at the worst
 * moment, after a question was printed and before the read that waits for
 * its answer has begun: when the program first says what the signal is to do
 * there (sigaction, or sigprocmask to hold it back). For
 * tests/r1_f2_ctrl_c.py. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <signal.h>
#include <stddef.h>

static void once(void)
{
    static int done;
    if (done++) return;
    raise(SIGINT);
}

int sigaction(int sig, const struct sigaction *act, struct sigaction *old)
{
    static int (*real)(int, const struct sigaction *, struct sigaction *);
    if (!real) real = (int (*)(int, const struct sigaction *, struct sigaction *))dlsym(RTLD_NEXT, "sigaction");
    if (sig == SIGINT && act) once();
    return real(sig, act, old);
}

int sigprocmask(int how, const sigset_t *set, sigset_t *old)
{
    static int (*real)(int, const sigset_t *, sigset_t *);
    if (!real) real = (int (*)(int, const sigset_t *, sigset_t *))dlsym(RTLD_NEXT, "sigprocmask");
    if (how == SIG_BLOCK && set && sigismember(set, SIGINT) == 1) once();
    return real(how, set, old);
}
