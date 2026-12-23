/* See crew.h. */
#include "crew.h"

#include "internal.h"

#include <stdlib.h>
#include <string.h>

enum { WAITS = 1, RUNS = 2, DONE = 3 };

struct bd_crew {
    bd_mutex *m;
    bd_cond *work, *done;
    bd_thread *threads[BD_CREW_MAX];
    int n, use, low, stop;
    int running, idle;   /* tasks being done on the threads; threads that sleep */
    int owner_waits;     /* the owner sleeps */
    bd_task *first, *last;
    int64_t ticked;      /* bytes the threads read since the owner last passed them on */
};

static void out_of_line(bd_crew *c, bd_task *t)
{
    if (t->prev) t->prev->next = t->next;
    else c->first = t->next;
    if (t->next) t->next->prev = t->prev;
    else c->last = t->prev;
    t->next = t->prev = NULL;
}

/* Bytes read on a thread. The owner, when it waits, is woken for them every
 * few MB, so that what it shows of a big file moves. */
static void crew_tick(void *ctx, int64_t bytes)
{
    bd_crew *c = ctx;
    bd_mutex_lock(c->m);
    int64_t was = c->ticked;
    c->ticked += bytes;
    if (c->owner_waits && (was >> 23) != (c->ticked >> 23)) bd_cond_signal(c->done);
    bd_mutex_unlock(c->m);
}

static void crew_thread(void *arg)
{
    bd_crew *c = arg;
    if (c->low) bd_thread_low_priority();
    bd_io_redirect(crew_tick, c);
    bd_mutex_lock(c->m);
    for (;;) {
        while (!c->stop && (!c->first || c->running >= c->use)) {
            c->idle++;
            bd_cond_wait(c->work, c->m);
            c->idle--;
        }
        if (c->stop) break;
        bd_task *t = c->first;
        out_of_line(c, t);
        t->state = RUNS;
        c->running++;
        bd_mutex_unlock(c->m);
        t->fn(t);
        bd_mutex_lock(c->m);
        t->state = DONE;
        c->running--;
        if (c->owner_waits) bd_cond_signal(c->done);
    }
    bd_mutex_unlock(c->m);
    bd_io_redirect(NULL, NULL);
}

bd_crew *bd_crew_new(int threads, int low)
{
    bd_crew *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    if (threads > BD_CREW_MAX) threads = BD_CREW_MAX;
    c->low = low;
    c->use = threads;
    if (threads > 0) {
        c->m = bd_mutex_new();
        c->work = bd_cond_new();
        c->done = bd_cond_new();
        if (c->m && c->work && c->done)
            while (c->n < threads && (c->threads[c->n] = bd_thread_start(crew_thread, c)) != NULL) c->n++;
    }
    if (!c->n) {
        if (c->work) bd_cond_free(c->work);
        if (c->done) bd_cond_free(c->done);
        if (c->m) bd_mutex_free(c->m);
        c->m = NULL;
        c->work = c->done = NULL;
    }
    return c;
}

int bd_crew_threads(const bd_crew *c)
{
    return c ? c->n : 0;
}

void bd_crew_use(bd_crew *c, int threads)
{
    if (!c || !c->n) return;
    bd_mutex_lock(c->m);
    c->use = threads < 1 ? 1 : threads > c->n ? c->n : threads;
    bd_cond_broadcast(c->work);
    bd_mutex_unlock(c->m);
}

void bd_crew_put(bd_crew *c, bd_task *t)
{
    t->next = t->prev = NULL;
    if (!c || !c->n) {
        t->state = WAITS;
        return;
    }
    bd_mutex_lock(c->m);
    t->state = WAITS;
    t->prev = c->last;
    if (c->last) c->last->next = t;
    else c->first = t;
    c->last = t;
    if (c->idle && c->running < c->use) bd_cond_signal(c->work);
    bd_mutex_unlock(c->m);
}

void bd_crew_wait(bd_crew *c, bd_task *t)
{
    if (!c || !c->n) {
        if (t->state == WAITS) t->fn(t);
        t->state = DONE;
        return;
    }
    bd_mutex_lock(c->m);
    if (t->state == WAITS) {
        out_of_line(c, t);
        t->state = RUNS;
        bd_mutex_unlock(c->m);
        t->fn(t);
        bd_mutex_lock(c->m);
        t->state = DONE;
    }
    for (;;) {
        int64_t ticked = c->ticked;
        c->ticked = 0;
        int over = t->state != RUNS;
        if (ticked) {
            bd_mutex_unlock(c->m);
            bd_io_tick(ticked);
            bd_mutex_lock(c->m);
            if (!over) continue;
        }
        if (over) break;
        c->owner_waits = 1;
        bd_cond_wait(c->done, c->m);
        c->owner_waits = 0;
    }
    bd_mutex_unlock(c->m);
}

int bd_crew_done(bd_crew *c, bd_task *t)
{
    if (!c || !c->n) return t->state == DONE;
    bd_mutex_lock(c->m);
    int d = t->state == DONE;
    bd_mutex_unlock(c->m);
    return d;
}

void bd_crew_clear(bd_crew *c)
{
    if (!c || !c->n) return;
    bd_mutex_lock(c->m);
    while (c->first) {
        bd_task *t = c->first;
        out_of_line(c, t);
        t->state = 0;
    }
    while (c->running) {
        c->owner_waits = 1;
        bd_cond_wait(c->done, c->m);
        c->owner_waits = 0;
    }
    bd_mutex_unlock(c->m);
}

void bd_crew_free(bd_crew *c)
{
    if (!c) return;
    if (c->n) {
        bd_crew_clear(c);
        bd_mutex_lock(c->m);
        c->stop = 1;
        bd_cond_broadcast(c->work);
        bd_mutex_unlock(c->m);
        for (int i = 0; i < c->n; i++) bd_thread_join(c->threads[i]);
        bd_cond_free(c->work);
        bd_cond_free(c->done);
        bd_mutex_free(c->m);
    }
    free(c);
}
