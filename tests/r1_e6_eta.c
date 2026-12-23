/* How far a job is and how long it still takes (bd_eta): thousands of tiny
 * files before the big ones gave "81.7 hours left" for a backup of 31
 * seconds, as only the bytes counted. Jobs are played here with a cost per
 * file and per byte, and what is said on the way is held against what the
 * rest of the job then takes. */
#include "brodalf.h"

#include <stdio.h>

static int failures = 0;

/* n1 files of size1, then n2 of size2; the worst guess, as a multiple of
 * what was left (or the other way round), once at least 10 s are left. */
static double play(const char *name, int64_t n1, int64_t size1, int64_t n2, int64_t size2, double file_s, double byte_s, int *early)
{
    double total = (double)(n1 + n2) * file_s + (double)(n1 * size1 + n2 * size2) * byte_s, t = 0, worst = 1, said = 0;
    int64_t bytes = 0, all = n1 * size1 + n2 * size2;
    int last_pct = 0;
    bd_eta e;
    bd_eta_reset(&e);
    bd_eta_add(&e, 1000, 0, 0);
    for (int64_t i = 0; i < n1 + n2; i++) {
        int64_t size = i < n1 ? size1 : size2, done = 0;
        t += file_s;
        do { /* a big file is told of as it goes */
            int64_t part = size - done > 8 * 1024 * 1024 ? 8 * 1024 * 1024 : size - done;
            done += part;
            t += (double)part * byte_s;
            bd_eta_add(&e, 1000 + (int64_t)(t * 1000), i + (done == size), bytes + done);
            int64_t left = bd_eta_left_ms(&e, n1 + n2 - i - (done == size), all - bytes - done);
            if (left >= 0 && t < 4.9) *early = 1;
            double real = total - t;
            if (left >= 0 && real > 10) {
                double r = (double)left / 1000.0 / real;
                if (r < 1) r = 1 / (r > 0 ? r : 1e-9);
                if (r > worst) worst = r, said = (double)left / 1000.0;
            }
            int pct = bd_eta_percent(i + (done == size), n1 + n2, bytes + done, all);
            if (pct < last_pct || pct > 100) {
                fprintf(stderr, "%s: the percent went from %d to %d\n", name, last_pct, pct);
                failures++;
            }
            last_pct = pct;
        } while (done < size);
        bytes += size;
    }
    if (last_pct != 100) {
        fprintf(stderr, "%s: ended at %d%%\n", name, last_pct);
        failures++;
    }
    printf("%s: %.0f s in all, worst guess %.1f times off (%.0f s)\n", name, total, worst, said);
    return worst;
}

static void check(const char *name, int64_t n1, int64_t size1, int64_t n2, int64_t size2, double file_s, double byte_s, double most)
{
    int early = 0;
    double w = play(name, n1, size1, n2, size2, file_s, byte_s, &early);
    if (w > most) {
        fprintf(stderr, "%s: %.1f times off, more than %.1f\n", name, w, most);
        failures++;
    }
    if (early) {
        fprintf(stderr, "%s: a guess in the first seconds\n", name);
        failures++;
    }
}

int main(void)
{
    const double mb = 1024.0 * 1024.0;
    /* The judge's: 25,000 files of a few bytes, then 155 of 5.6 MB, 31 s. */
    check("tiny first", 25000, 5, 155, 5900000, 0.0009, 1 / (110 * mb), 4);
    check("big first", 155, 5900000, 25000, 5, 0.0009, 1 / (110 * mb), 6);
    check("tiny first, USB disk", 60000, 3000, 400, 2000000000, 0.03, 1 / (100 * mb), 2);
    check("big only", 0, 0, 300, 700000000, 0.02, 1 / (90 * mb), 1.3);
    check("tiny only", 80000, 1000, 0, 0, 0.004, 1 / (90 * mb), 1.3);
    if (bd_eta_percent(12500, 25155, 60000, 874000000) < 30) {
        fprintf(stderr, "half of the files done reads as nearly nothing\n");
        failures++;
    }
    if (failures) fprintf(stderr, "%d failed\n", failures);
    return failures ? 1 : 0;
}
