/*
 * timing.c - drift-free periodic loops and honest timing measurements.
 *
 * The trick: instead of "sleep 100 ms" (which slowly drifts, because the
 * work itself also takes time), we keep an ABSOLUTE next deadline:
 *
 *     next = start + 100 ms, start + 200 ms, start + 300 ms ...
 *
 * and ask the kernel to wake us exactly then with
 * clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next).
 * When we wake up we measure how LATE we are. That lateness is the
 * real-time proof shown on the dashboard.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "timing.h"

#define NS_PER_SEC 1000000000L

/* Add nanoseconds to a timespec, keeping tv_nsec in 0..999999999. */
static void ts_add_ns(struct timespec *t, long ns)
{
    t->tv_nsec += ns;
    while (t->tv_nsec >= NS_PER_SEC) {
        t->tv_nsec -= NS_PER_SEC;
        t->tv_sec++;
    }
}

/* a - b in milliseconds */
static double ts_diff_ms(const struct timespec *a, const struct timespec *b)
{
    return (double)(a->tv_sec - b->tv_sec) * 1000.0 +
           (double)(a->tv_nsec - b->tv_nsec) / 1e6;
}

void periodic_init(periodic_t *p, int period_ms, double miss_ms, int window_ticks)
{
    memset(p, 0, sizeof(*p));
    p->period_ns  = (long)period_ms * 1000000L;
    p->miss_ms    = miss_ms;
    p->window_len = window_ticks < 1 ? 1 :
                    (window_ticks > TIMING_WINDOW ? TIMING_WINDOW : window_ticks);
    clock_gettime(CLOCK_MONOTONIC, &p->next);
}

void periodic_reset_stats(periodic_t *p)
{
    memset(&p->stats, 0, sizeof(p->stats));
    memset(p->window, 0, sizeof(p->window));
    p->sum_late_ms = 0;
    p->window_pos  = 0;
}

void periodic_wait(periodic_t *p)
{
    /* 1. The next deadline is exactly one period after the previous one. */
    ts_add_ns(&p->next, p->period_ns);

    /* 2. Sleep until that absolute time. If a signal interrupts us, sleep again. */
    int rc;
    do {
        rc = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &p->next, NULL);
    } while (rc == EINTR);

    /* 3. Measure how late we actually woke up. */
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double late = ts_diff_ms(&now, &p->next);
    if (late < 0)
        late = 0;

    timing_stats_t *s = &p->stats;
    s->ticks++;
    s->last_late_ms = late;
    if (late > s->max_late_ms)
        s->max_late_ms = late;
    if (late > p->miss_ms)
        s->missed++;
    p->sum_late_ms += late;
    s->avg_late_ms = p->sum_late_ms / (double)s->ticks;

    /* worst lateness over the last window_len ticks */
    p->window[p->window_pos] = late;
    p->window_pos = (p->window_pos + 1) % p->window_len;
    s->window_max_late_ms = 0;
    for (int i = 0; i < p->window_len; i++)
        if (p->window[i] > s->window_max_late_ms)
            s->window_max_late_ms = p->window[i];

    /* 4. If we were so late that whole periods passed, skip those deadlines
     *    (each one counts as missed) so we don't run many times in a burst. */
    double period_ms = (double)p->period_ns / 1e6;
    while (ts_diff_ms(&now, &p->next) > period_ms) {
        ts_add_ns(&p->next, p->period_ns);
        s->missed++;
    }
}

double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

void sleep_ms(int ms)
{
    struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L };
    while (nanosleep(&t, &t) == -1 && errno == EINTR)
        ;
}

void wall_time_str(char *buf, size_t n)
{
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    strftime(buf, n, "%Y-%m-%d %H:%M:%S", &tmv);
}

void fridge_time_str(double sim_s, char *buf, size_t n)
{
    long s = (long)sim_s;
    snprintf(buf, n, "T+%02ld:%02ld:%02ld", (s / 3600) % 100, (s / 60) % 60, s % 60);
}
