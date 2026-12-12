/*
 * main.c - VitaGuard entry point.
 *
 * VitaGuard is a vaccine-fridge controller. It senses (simulated) fridge
 * readings, decides with safety rules, and acts locally - backup battery,
 * local alarm, simulated SMS alerts - without needing the internet.
 *
 * main() does four things:
 *   1. sets up the shared state and its mutex
 *   2. starts every thread with its own real-time priority
 *   3. waits until "quit" or Ctrl+C
 *   4. shuts everything down in a safe order (so no audit row is lost)
 *
 * Usage:  ./vitaguard [--plain | --ansi]
 */
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "vitaguard.h"

vg_shared_t g_state;
volatile sig_atomic_t g_running = 1;

static bool fifo_warned;

void vg_lock(void)   { pthread_mutex_lock(&g_state.lock); }
void vg_unlock(void) { pthread_mutex_unlock(&g_state.lock); }

vg_data_t vg_snapshot(void)
{
    vg_lock();
    vg_data_t copy = g_state.d;
    vg_unlock();
    return copy;
}

double vg_sim_time(void)
{
    vg_lock();
    double t = g_state.d.sim_time_s;
    vg_unlock();
    return t;
}

/*
 * Start a thread with a fixed SCHED_FIFO priority.
 *
 * PTHREAD_EXPLICIT_SCHED is essential: without it a new thread INHERITS the
 * creator's scheduling and our priority numbers are silently ignored.
 * If the OS refuses (e.g. Linux without root), warn once and start the
 * thread with normal scheduling instead, so the demo still runs.
 */
int vg_start_thread(pthread_t *t, const char *name, int prio,
                    void *(*fn)(void *), void *arg)
{
    pthread_attr_t attr;
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = prio;

    pthread_attr_init(&attr);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
    pthread_attr_setschedparam(&attr, &sp);
    int rc = pthread_create(t, &attr, fn, arg);
    pthread_attr_destroy(&attr);

    if (rc != 0) {
        if (!fifo_warned) {
            fprintf(stderr, "[WARN] real-time priority refused (%s). Continuing with "
                            "normal scheduling; timing numbers will be less steady.\n",
                    strerror(rc));
            fifo_warned = true;
        }
        vg_lock();
        g_state.d.fifo_ok = false;
        vg_unlock();
        rc = pthread_create(t, NULL, fn, arg);
        if (rc != 0) {
            fprintf(stderr, "[ERROR] cannot create thread %s: %s\n", name, strerror(rc));
            return -1;
        }
    }
    /* A name makes the thread easy to spot in "pidin" (QNX) or "top -H" (Linux). */
    pthread_setname_np(*t, name);
    return 0;
}

/* WSL 1 runs Linux programs on the Windows kernel. Its kernel version string
 * contains "Microsoft" (WSL 2 and real Linux do not). Always false on QNX. */
static bool running_on_wsl1(void)
{
#ifdef __linux__
    char buf[128] = "";
    FILE *f = fopen("/proc/sys/kernel/osrelease", "r");
    if (f) {
        if (!fgets(buf, sizeof(buf), f))
            buf[0] = '\0';
        fclose(f);
    }
    return strstr(buf, "Microsoft") != NULL;
#else
    return false;
#endif
}

static void on_signal(int sig)
{
    (void)sig;
    g_running = 0;     /* the only thing a signal handler should do here */
}

int main(int argc, char **argv)
{
    /* Interactive terminal -> full-screen dashboard; piped -> plain lines. */
    bool ansi = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--plain") == 0) ansi = false;
        else if (strcmp(argv[i], "--ansi") == 0) ansi = true;
        else {
            fprintf(stderr, "usage: %s [--plain | --ansi]\n", argv[0]);
            return 2;
        }
    }
    setvbuf(stdout, NULL, _IOLBF, 0);     /* print each line at once, even when piped */

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);              /* a dead logger must not kill us */

    /* --- 1. shared state --- */
    /* Priority inheritance: if a low-priority thread holds the lock, it is
     * temporarily boosted so a high-priority thread never waits long.
     * (QNX mutexes do this by default; we ask for it explicitly.)
     * Exception: WSL 1 (Linux emulated on Windows) sometimes loses wake-ups
     * on such mutexes (we measured hangs), so there we use a plain mutex.  */
    bool wsl1 = running_on_wsl1();
    pthread_mutexattr_t ma;
    pthread_mutexattr_init(&ma);
    if (!wsl1)
        pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_INHERIT);
    pthread_mutex_init(&g_state.lock, &ma);
    pthread_mutexattr_destroy(&ma);

    memset(&g_state.d, 0, sizeof(g_state.d));
    g_state.d.mains_power = true;
    g_state.d.temp_c      = 4.5;
    g_state.d.battery_pct = 100.0;
    g_state.d.wifi_on     = true;
    g_state.d.status      = STATUS_NORMAL;
    g_state.d.fifo_ok     = true;
    g_state.d.stress_threads = stress_thread_count();
    snprintf(g_state.d.reason, sizeof(g_state.d.reason), "starting");

    dash_init(ansi);
    supervisor_init(argv[0]);
    dash_log("VitaGuard starting (DEMO TIME %dx). Type 'help' for commands.", DEMO_SPEED);
    if (wsl1)
        dash_log("[WARN] WSL 1 detected: priority inheritance off, priorities not enforced by Windows");

    /* --- 2. threads, highest priority first --- */
    pthread_t t_sensor, t_alert, t_decision, t_super, t_command, t_dash, t_log;
    pthread_t t_stress[8];
    int n_stress = stress_thread_count();

    if (vg_start_thread(&t_super,    "supervisor", PRIO_SUPERVISOR, supervisor_thread, NULL) ||
        vg_start_thread(&t_log,      "log_client", PRIO_LOG_CLIENT, log_client_thread, NULL) ||
        vg_start_thread(&t_sensor,   "sensor",     PRIO_SENSOR,     sensor_thread,     NULL) ||
        vg_start_thread(&t_alert,    "alert",      PRIO_ALERT,      alert_thread,      NULL) ||
        vg_start_thread(&t_decision, "decision",   PRIO_DECISION,   decision_thread,   NULL) ||
        vg_start_thread(&t_dash,     "dashboard",  PRIO_DASHBOARD,  dashboard_thread,  NULL) ||
        vg_start_thread(&t_command,  "command",    PRIO_COMMAND,    command_thread,    NULL)) {
        fprintf(stderr, "[ERROR] startup failed\n");
        return 1;
    }
    for (int i = 0; i < n_stress; i++)
        vg_start_thread(&t_stress[i], "stress", PRIO_STRESS, stress_thread, NULL);

    if (!g_state.d.fifo_ok)
        dash_log("[WARN] SCHED_FIFO priorities refused by the OS (on Linux run with sudo)");
    else
        dash_log("SCHED_FIFO priorities accepted by the OS: sensor %d, alert %d, decision %d, "
                 "command %d, dashboard %d, log %d, stress %d", PRIO_SENSOR, PRIO_ALERT,
                 PRIO_DECISION, PRIO_COMMAND, PRIO_DASHBOARD, PRIO_LOG_CLIENT, PRIO_STRESS);

    /* --- 3. wait for quit / Ctrl+C --- */
    while (g_running)
        sleep_ms(100);

    /* --- 4. orderly shutdown --- */
    pthread_join(t_sensor, NULL);
    pthread_join(t_decision, NULL);   /* may queue a final event report      */
    alert_stop();
    pthread_join(t_alert, NULL);      /* writes remaining alerts + report    */
    pthread_join(t_log, NULL);        /* sends remaining rows to the logger  */
    supervisor_stop_logger();         /* now the logger may stop             */
    pthread_join(t_super, NULL);
    pthread_join(t_dash, NULL);
    for (int i = 0; i < n_stress; i++)
        pthread_join(t_stress[i], NULL);
    /* the command thread may be blocked reading the keyboard: not joined */

    vg_data_t d = vg_snapshot();
    dash_shutdown();
    printf("VitaGuard stopped. Sensor ticks %lu, max lateness %.3f ms, missed %lu. "
           "Audit rows written %lu, lost %lu, logger restarts %d.\n",
           d.sensor_timing.ticks, d.sensor_timing.max_late_ms, d.sensor_timing.missed,
           d.rows_sent, d.rows_lost, d.logger_restarts);
    return 0;
}
