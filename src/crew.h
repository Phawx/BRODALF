/* Threads that work through a line of tasks while the thread that hands
 * them out goes on: files read ahead, copies written, a check's reads.
 * (bd_pool, internal.h, runs one round and waits for all of it.)
 *
 * One thread, the owner, puts tasks in and waits for them, in any order. A
 * task is embedded in what it works on; its function touches nothing of the
 * catalog. Bytes it reads (bd_io_tick) are counted by the owner when it
 * next waits. With no threads (none could be started) a task runs when it
 * is waited for, on the owner's thread. */
#ifndef BD_CREW_H
#define BD_CREW_H

#include <stdint.h>

typedef struct bd_task {
    struct bd_task *next, *prev;
    void (*fn)(struct bd_task *t);
    int state; /* the crew's: 0 not in, 1 waits, 2 runs, 3 done */
} bd_task;

typedef struct bd_crew bd_crew;

enum { BD_CREW_MAX = 32 };
/* low: at background priority. NULL when out of memory. */
bd_crew *bd_crew_new(int threads, int low);
/* How many may work at a time from now on (1 to those there are). */
void bd_crew_use(bd_crew *c, int threads);
int bd_crew_threads(const bd_crew *c);
void bd_crew_put(bd_crew *c, bd_task *t);
/* Until t is done; one nobody has begun is done here. t may be put in
 * again after. */
void bd_crew_wait(bd_crew *c, bd_task *t);
/* Is it done? */
int bd_crew_done(bd_crew *c, bd_task *t);
/* Take back every task not begun, and wait for those that run: their state
 * is 0 or 3 after. */
void bd_crew_clear(bd_crew *c);
/* bd_crew_clear, and the threads end. */
void bd_crew_free(bd_crew *c);

#endif
