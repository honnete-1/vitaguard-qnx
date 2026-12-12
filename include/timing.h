/*
 * timing.h - periodic loops without drift, and honest timing statistics.
 */
#ifndef TIMING_H
#define TIMING_H

#include <stddef.h>
#include <time.h>

#define TIMING_WINDOW 128   /* remember the lateness of the last N ticks */

/* Numbers shown on the dashboard. */
typedef struct {
    unsigned long ticks;          /* how many times the loop ran           */
    unsigned long missed;         /* ticks more than DEADLINE_MISS_MS late */
    double last_late_ms;          /* lateness of the most recent tick      */
    double max_late_ms;           /* worst lateness since start/reset      */
    double window_max_late_ms;    /* worst lateness in the recent window   */
    double avg_late_ms;
} timing_stats_t;

/* One periodic loop (e.g. the sensor loop). */
typedef struct {
    struct timespec next;         /* absolute time of the next deadline    */
    long   period_ns;
    double miss_ms;               /* lateness that counts as a miss        */
    double sum_late_ms;
    double window[TIMING_WINDOW];
    int    window_len, window_pos;
    timing_stats_t stats;
} periodic_t;

void   periodic_init(periodic_t *p, int period_ms, double miss_ms, int window_ticks);
void   periodic_wait(periodic_t *p);   /* sleep until the next deadline, then measure */
void   periodic_reset_stats(periodic_t *p);

/* small helpers */
double now_ms(void);                    /* monotonic clock in ms              */
void   sleep_ms(int ms);
void   wall_time_str(char *buf, size_t n);              /* "2026-12-12 19:02:03" */
void   fridge_time_str(double sim_s, char *buf, size_t n); /* "T+00:03:20"       */

#endif /* TIMING_H */
