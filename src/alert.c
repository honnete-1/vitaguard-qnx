/*
 * alert.c - the ALERT thread (priority 18).
 *
 * The decision thread must never wait for slow things (sending an SMS,
 * writing a file). So it just drops messages into a small QUEUE and
 * carries on. The alert thread wakes up, takes them out and "sends" them.
 *
 * Everything here is SIMULATED: SMS lines are printed with the prefix
 * "[SIMULATED SMS]". Event reports are appended to events.log.
 */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "vitaguard.h"

#define EVENTS_FILE "events.log"
#define QUEUE_SIZE  16

typedef enum { ITEM_LINE, ITEM_REPORT } item_kind_t;

typedef struct {
    item_kind_t    kind;
    char           text[256];
    event_report_t report;
} alert_item_t;

static alert_item_t    queue[QUEUE_SIZE];
static int             q_head, q_count;    /* q_head = oldest item */
static unsigned long   q_dropped;
static pthread_mutex_t q_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  q_cond = PTHREAD_COND_INITIALIZER;
static volatile sig_atomic_t q_stop;  /* set by alert_stop() at shutdown */

/* Put an item in the queue. Never blocks: if full, the item is dropped. */
static void enqueue(const alert_item_t *item)
{
    pthread_mutex_lock(&q_lock);
    if (q_count < QUEUE_SIZE) {
        queue[(q_head + q_count) % QUEUE_SIZE] = *item;
        q_count++;
        pthread_cond_signal(&q_cond);
    } else {
        q_dropped++;
    }
    pthread_mutex_unlock(&q_lock);
}

void alert_sms(const char *to, const char *fmt, ...)
{
    alert_item_t item;
    item.kind = ITEM_LINE;
    char body[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    snprintf(item.text, sizeof(item.text), "[SIMULATED SMS] to %s: %.200s", to, body);
    enqueue(&item);
}

void alert_line(const char *fmt, ...)
{
    alert_item_t item;
    item.kind = ITEM_LINE;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(item.text, sizeof(item.text), fmt, ap);
    va_end(ap);
    enqueue(&item);
}

void alert_report(const event_report_t *report)
{
    alert_item_t item;
    item.kind = ITEM_REPORT;
    item.text[0] = '\0';
    item.report = *report;
    enqueue(&item);
}

/* Append one event report to events.log in plain, readable text. */
static void write_report(const event_report_t *ev)
{
    FILE *f = fopen(EVENTS_FILE, "a");
    if (!f) {
        dash_log("[ALERT] cannot open %s", EVENTS_FILE);
        return;
    }
    char t0[16], t1[16];
    fridge_time_str(ev->start_sim_s, t0, sizeof(t0));
    fridge_time_str(ev->end_sim_s, t1, sizeof(t1));

    fprintf(f, "==================== VitaGuard event report #%d ====================\n", ev->number);
    fprintf(f, "Fridge              : Fridge 1 (simulated sensors)\n");
    fprintf(f, "Start (wall clock)  : %s\n", ev->start_wall);
    fprintf(f, "End   (wall clock)  : %s%s\n", ev->end_wall,
            ev->ended_by_shutdown ? "  (program stopped, event still active)" : "");
    fprintf(f, "Fridge time         : %s -> %s (%.1f min)   [DEMO TIME %dx]\n",
            t0, t1, (ev->end_sim_s - ev->start_sim_s) / 60.0, DEMO_SPEED);
    fprintf(f, "Worst status        : %s\n", status_name(ev->worst));
    fprintf(f, "Max temperature     : %.1f C\n", ev->max_temp_c);
    fprintf(f, "Min temperature     : %.1f C\n", ev->min_temp_c);
    fprintf(f, "Minutes above 8 C   : %.1f  (counted from when it first exceeded 8 C)\n",
            ev->above8_s / 60.0);
    fprintf(f, "Minutes below 2 C   : %.1f\n", ev->below2_s / 60.0);
    fprintf(f, "Timeline (fridge time):\n");
    for (int i = 0; i < ev->n_actions; i++)
        fprintf(f, "  %s\n", ev->actions[i]);
    fprintf(f, "Vaccines in this fridge: flag for health-worker review (check Vaccine Vial\n"
               "Monitors and national guidelines) before use.\n"
               "This system supports the decision; it does not make it.\n");
    fprintf(f, "=====================================================================\n\n");
    fclose(f);

    dash_log("[REPORT] event report #%d written to %s", ev->number, EVENTS_FILE);
}

/* Called by main AFTER the decision thread has finished, so that the last
 * messages and the final event report are still written. */
void alert_stop(void)
{
    q_stop = 1;
}

void *alert_thread(void *arg)
{
    (void)arg;
    for (;;) {
        alert_item_t item;

        pthread_mutex_lock(&q_lock);
        while (q_count == 0 && !q_stop) {
            /* wait for work, but wake up every 200 ms to notice shutdown */
            struct timespec until;
            clock_gettime(CLOCK_REALTIME, &until);
            until.tv_nsec += 200000000L;
            if (until.tv_nsec >= 1000000000L) {
                until.tv_nsec -= 1000000000L;
                until.tv_sec++;
            }
            pthread_cond_timedwait(&q_cond, &q_lock, &until);
        }
        if (q_count == 0) {                   /* stop requested and queue empty */
            pthread_mutex_unlock(&q_lock);
            break;
        }
        item = queue[q_head];                 /* copy out, then release the lock */
        q_head = (q_head + 1) % QUEUE_SIZE;
        q_count--;
        pthread_mutex_unlock(&q_lock);

        /* Slow work happens OUTSIDE the lock. */
        if (item.kind == ITEM_LINE)
            dash_log("%s", item.text);
        else
            write_report(&item.report);
    }
    return NULL;
}
