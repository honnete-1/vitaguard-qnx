/*
 * supervisor.c - the SUPERVISOR thread (priority 14).
 *
 * The audit logger runs as a SEPARATE PROCESS (vg_logger). This thread:
 *   1. starts it with posix_spawn()
 *   2. waits for it to die with waitpid()      (blocks; costs no CPU)
 *   3. if it died while we are still running, starts it again
 *      and prints "[SUPERVISOR] logger died, restarted (#n)".
 *
 * Because the logger is another process, its crash cannot corrupt the
 * controller's memory: the microkernel keeps the two address spaces apart.
 */
#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "vitaguard.h"

extern char **environ;

static char logger_path[512] = "./vg_logger";
static volatile sig_atomic_t supervisor_done;

/* vg_logger is expected next to the vitaguard executable. */
void supervisor_init(const char *argv0)
{
    const char *slash = strrchr(argv0, '/');
    if (slash)
        snprintf(logger_path, sizeof(logger_path), "%.*s/vg_logger",
                 (int)(slash - argv0), argv0);
}

/* Start one vg_logger process. "fresh" = first start of this run. */
static pid_t spawn_logger(bool fresh)
{
    char *args[3];
    args[0] = logger_path;
    args[1] = fresh ? "--fresh" : NULL;
    args[2] = NULL;

    pid_t pid = 0;

    /* Ask for the logger to run at the log priority (10). If the OS refuses
     * (e.g. Linux without root), start it with default scheduling.        */
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = PRIO_LOG_CLIENT;
    posix_spawnattr_setschedparam(&attr, &sp);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSCHEDPARAM);
    int rc = posix_spawn(&pid, logger_path, NULL, &attr, args, environ);
    posix_spawnattr_destroy(&attr);

    if (rc != 0)
        rc = posix_spawn(&pid, logger_path, NULL, NULL, args, environ);
    if (rc != 0) {
        dash_log("[SUPERVISOR] cannot start %s: %s", logger_path, strerror(rc));
        return -1;
    }
    return pid;
}

void *supervisor_thread(void *arg)
{
    (void)arg;
    bool first = true;

    while (g_running) {
        double started = now_ms();
        pid_t pid = spawn_logger(first);
        if (pid <= 0) {
            sleep_ms(1000);
            continue;
        }

        vg_lock();
        g_state.d.logger_pid = pid;
        int restarts = g_state.d.logger_restarts;
        vg_unlock();

        if (first)
            dash_log("[SUPERVISOR] started vg_logger (pid %d)", (int)pid);
        else
            dash_log("[SUPERVISOR] logger died, restarted (#%d) - new pid %d", restarts, (int)pid);
        first = false;

        /* Sleep here until the logger process ends, for whatever reason. */
        int status = 0;
        pid_t r;
        do {
            r = waitpid(pid, &status, 0);
        } while (r == -1 && errno == EINTR);

        vg_lock();
        g_state.d.logger_pid = 0;
        g_state.d.logger_connected = false;
        vg_unlock();

        if (!g_running)
            break;                       /* we stopped it ourselves at shutdown */

        if (r == pid && WIFSIGNALED(status))
            dash_log("[SUPERVISOR] vg_logger (pid %d) was killed by signal %d",
                     (int)pid, WTERMSIG(status));
        else if (r == pid && WIFEXITED(status))
            dash_log("[SUPERVISOR] vg_logger (pid %d) exited with code %d",
                     (int)pid, WEXITSTATUS(status));

        vg_lock();
        g_state.d.logger_restarts++;
        vg_unlock();

        /* If it keeps crashing straight away, don't restart in a tight loop. */
        if (now_ms() - started < 1000.0)
            sleep_ms(500);
    }
    supervisor_done = 1;
    return NULL;
}

/* "kill_logger" command: a REAL crash, not a flag. Returns the pid killed. */
int supervisor_kill_logger(void)
{
    vg_lock();
    pid_t pid = g_state.d.logger_pid;
    vg_unlock();
    if (pid > 0 && kill(pid, SIGKILL) == 0)
        return (int)pid;
    return -1;
}

/* At shutdown (g_running is already 0): ask the logger to stop politely. */
void supervisor_stop_logger(void)
{
    for (int i = 0; i < 30 && !supervisor_done; i++) {
        vg_lock();
        pid_t pid = g_state.d.logger_pid;
        vg_unlock();
        if (pid > 0)
            kill(pid, SIGTERM);
        sleep_ms(100);
    }
}
