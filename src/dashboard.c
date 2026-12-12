/*
 * dashboard.c - the DASHBOARD thread (priority 12) and the event log lines.
 *
 * Two display modes:
 *   ANSI mode  (interactive terminal): a fixed panel at the top of the
 *              screen, redrawn every 0.5 s; commands are typed below it.
 *   plain mode (output piped/redirected, or --plain): one status line
 *              every 2 s plus every event line as it happens. Good for
 *              scripts, logs and slow serial consoles.
 *
 * In survival mode the refresh slows to every 5 s (a "non-essential load"
 * that is shed to save battery).
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "vitaguard.h"

#define PANEL_LINES     22      /* rows used by the fixed panel        */
#define EVENT_LINES      8      /* recent event lines shown in the panel */
#define PLAIN_REFRESH_MS 3000

static bool ansi;
static int  term_rows = 40;
static int  term_cols = 100;

/* out_lock protects stdout and the recent-events ring. */
static pthread_mutex_t out_lock = PTHREAD_MUTEX_INITIALIZER;
static char events[EVENT_LINES][260];
static int  ev_next, ev_count;

/* ANSI colour codes (only used in ANSI mode) */
#define C_RESET  "\033[0m"
#define C_GREEN  "\033[1;32m"
#define C_YELLOW "\033[1;33m"
#define C_RED    "\033[1;31m"
#define C_CYAN   "\033[1;36m"

static const char *status_colour(vg_status_t s)
{
    return s == STATUS_NORMAL ? C_GREEN : (s == STATUS_WARNING ? C_YELLOW : C_RED);
}

void dash_init(bool use_ansi)
{
    ansi = use_ansi;
    if (!ansi)
        return;
#ifdef TIOCGWINSZ
    struct winsize ws;                    /* ask the terminal for its size */
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row > PANEL_LINES + 4) {
        term_rows = ws.ws_row;
        term_cols = ws.ws_col > 20 ? ws.ws_col : term_cols;
    }
#endif
    /* clear screen, keep the top PANEL_LINES fixed, let the rest scroll */
    printf("\033[2J\033[%d;%dr\033[%d;1H", PANEL_LINES + 1, term_rows, term_rows);
    fflush(stdout);
}

void dash_shutdown(void)
{
    if (ansi) {
        printf("\033[r\033[%d;1H\n", term_rows);   /* restore normal scrolling */
        fflush(stdout);
    }
}

/* Add a line to the event log (and print it at once in plain mode). */
void dash_log(const char *fmt, ...)
{
    char msg[240];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    char ft[16];
    fridge_time_str(vg_sim_time(), ft, sizeof(ft));   /* takes and releases the state lock */

    pthread_mutex_lock(&out_lock);
    snprintf(events[ev_next], sizeof(events[0]), "%s %s", ft, msg);
    ev_next = (ev_next + 1) % EVENT_LINES;
    if (ev_count < EVENT_LINES)
        ev_count++;
    if (!ansi) {
        printf("%s %s\n", ft, msg);
        fflush(stdout);
    }
    pthread_mutex_unlock(&out_lock);
}

/* One-line summary (plain mode and the "status" command). */
void dash_print_status_line(void)
{
    vg_data_t d = vg_snapshot();
    char ft[16];
    fridge_time_str(d.sim_time_s, ft, sizeof(ft));
    const timing_stats_t *ts = &d.sensor_timing;

    pthread_mutex_lock(&out_lock);
    printf("%s [STATUS] %s%s | temp %.2f C | door %s | mains %s | backup %s %.0f%% | alarm %s | wifi %s\n"
           "%s [TIMING] sensor ticks %lu | late now %.3f ms | max last 10 s %.3f ms | max %.3f ms | "
           "missed(>%.0f ms) %lu | logger pid %d rows %lu pending %lu lost %lu restarts %d | stress %s\n",
           ft, status_name(d.status), d.survival_mode ? " +SURVIVAL MODE" : "",
           d.temp_c, d.door_open ? "OPEN" : "CLOSED", d.mains_power ? "ON" : "OFF",
           d.backup_on ? "ON" : "OFF", d.battery_pct, d.alarm_on ? "ON" : "OFF",
           d.wifi_on ? "ON" : "OFF",
           ft, ts->ticks, ts->last_late_ms, ts->window_max_late_ms, ts->max_late_ms,
           DEADLINE_MISS_MS, ts->missed, (int)d.logger_pid, d.rows_sent, d.rows_pending,
           d.rows_lost, d.logger_restarts, d.stress_on ? "ON" : "OFF");
    fflush(stdout);
    pthread_mutex_unlock(&out_lock);
}

/* A 30-character gauge from -5 C to 25 C: '-' marks the safe 2..8 C zone,
 * '*' is the current temperature. */
static void temp_gauge(double t, char *out)
{
    const double lo = -5.0, hi = 25.0;
    const int width = 30;
    int pos = (int)((t - lo) / (hi - lo) * width);
    if (pos < 0) pos = 0;
    if (pos >= width) pos = width - 1;
    for (int i = 0; i < width; i++) {
        double cell = lo + (hi - lo) * (i + 0.5) / width;
        out[i] = (cell >= TEMP_MIN_C && cell <= TEMP_MAX_C) ? '-' : '.';
    }
    out[pos] = '*';
    out[width] = '\0';
}

/* Draw the fixed panel at the top of the screen. */
static void redraw(const vg_data_t *d)
{
    char ft[16], gauge[32];
    fridge_time_str(d->sim_time_s, ft, sizeof(ft));
    temp_gauge(d->temp_c, gauge);
    const timing_stats_t *ts = &d->sensor_timing;
    const char *bar = "==============================================================================";
    const char *thin = "------------------------------------------------------------------------------";

    pthread_mutex_lock(&out_lock);
    printf("\0337");                     /* save the cursor (where the user types) */
    int row = 1;
#define LINE(...) do { printf("\033[%d;1H", row++); printf(__VA_ARGS__); printf("\033[K"); } while (0)
    LINE("%s", bar);
    LINE(C_CYAN " VitaGuard" C_RESET " - vaccine fridge controller            "
         C_CYAN "DEMO TIME %dx" C_RESET "   fridge time %s", DEMO_SPEED, ft);
    LINE("%s", bar);
    LINE(" STATUS       : %s%-8s" C_RESET "  %s", status_colour(d->status), status_name(d->status),
         d->survival_mode ? C_RED "[SURVIVAL MODE: loads shed]" C_RESET : "");
    LINE(" Reason       : %.62s", d->reason);
    LINE(" Temperature  : %s%6.2f C" C_RESET "   -5 [%s] 25   (allowed 2-8 C)",
         (d->temp_c > TEMP_MAX_C || d->temp_c < TEMP_MIN_C) ? C_RED : C_GREEN, d->temp_c, gauge);
    LINE(" Door %-6s | Mains %-3s | Backup battery %-3s %5.1f%% | Alarm %-3s | WiFi %-3s",
         d->door_open ? "OPEN" : "CLOSED", d->mains_power ? "ON" : "OFF",
         d->backup_on ? "ON" : "OFF", d->battery_pct, d->alarm_on ? "ON" : "OFF",
         d->wifi_on ? "ON" : "OFF");
    LINE("%s", thin);
    LINE(" Sensor loop  : period %d ms, priority %d, measured lateness:", SENSOR_PERIOD_MS, PRIO_SENSOR);
    LINE("   ticks %-7lu now %6.3f ms | max last 10 s %6.3f ms | max %6.3f ms | missed(>%.0f ms) %lu",
         ts->ticks, ts->last_late_ms, ts->window_max_late_ms, ts->max_late_ms,
         DEADLINE_MISS_MS, ts->missed);
    LINE(" Logger proc  : pid %-6d %-12s rows written %-6lu pending %-4lu lost %lu",
         (int)d->logger_pid, d->logger_connected ? "CONNECTED" : "RECONNECTING",
         d->rows_sent, d->rows_pending, d->rows_lost);
    LINE(" Supervisor   : logger restarts %d", d->logger_restarts);
    LINE(" CPU stress   : %-3s (%d hog threads, priority %d)   real-time priorities: %s",
         d->stress_on ? "ON" : "OFF", d->stress_threads, PRIO_STRESS,
         d->fifo_ok ? "accepted" : "REFUSED");
    LINE("------------------------------- recent events --------------------------------");
    for (int i = 0; i < EVENT_LINES; i++) {
        if (i < ev_count) {
            int idx = (ev_next - ev_count + i + EVENT_LINES) % EVENT_LINES;
            LINE(" %.*s", term_cols - 2, events[idx]);   /* cut at screen width */
        } else {
            LINE(" ");
        }
    }
#undef LINE
    printf("\0338");                     /* put the cursor back */
    fflush(stdout);
    pthread_mutex_unlock(&out_lock);
}

void *dashboard_thread(void *arg)
{
    (void)arg;
    double last = -1e9;
    while (g_running) {
        sleep_ms(100);
        vg_data_t d = vg_snapshot();
        int period = d.survival_mode ? DASH_REFRESH_SURVIVAL_MS
                   : (ansi ? DASH_REFRESH_MS : PLAIN_REFRESH_MS);
        if (now_ms() - last < period)
            continue;
        last = now_ms();
        if (ansi)
            redraw(&d);
        else
            dash_print_status_line();
    }
    return NULL;
}

/* Print free text (help, prompts) below the panel / to stdout. */
void dash_print(const char *fmt, ...)
{
    pthread_mutex_lock(&out_lock);
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    fflush(stdout);
    pthread_mutex_unlock(&out_lock);
}

bool dash_is_ansi(void)
{
    return ansi;
}
