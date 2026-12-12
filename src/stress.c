/*
 * stress.c - the optional CPU HOG threads (priority 9) for the load demo.
 *
 * When "stress_on" is typed, these threads spin as fast as they can.
 * There is one per CPU core, so every core is busy. Because their priority
 * (9) is LOWER than all VitaGuard threads, a priority scheduler still runs
 * the sensor (20), decision (15), command (13) and dashboard (12) threads
 * the moment they need the CPU. The dashboard's lateness numbers show it.
 */
#include <unistd.h>

#include "vitaguard.h"

#define MAX_STRESS_THREADS 8

/* volatile so the compiler really does the useless work */
static volatile unsigned long burn;

/* On/off switch read by the hog threads. A simple flag (no mutex), so N
 * spinning threads never compete for the shared-state lock.            */
static volatile sig_atomic_t stress_enabled;

void stress_set(bool on)
{
    stress_enabled = on;
    vg_lock();
    g_state.d.stress_on = on;      /* for the dashboard */
    vg_unlock();
}

int stress_thread_count(void)
{
    long n = 1;
#ifdef _SC_NPROCESSORS_ONLN
    n = sysconf(_SC_NPROCESSORS_ONLN);   /* how many CPU cores are online */
#endif
    if (n < 1) n = 1;
    if (n > MAX_STRESS_THREADS) n = MAX_STRESS_THREADS;
    return (int)n;
}

void *stress_thread(void *arg)
{
    (void)arg;
    while (g_running) {
        if (!stress_enabled) {
            sleep_ms(50);                       /* idle: cost nothing */
            continue;
        }
        /* busy: burn CPU for ~a few ms, then look at the flag again */
        double until = now_ms() + 5.0;
        while (now_ms() < until && stress_enabled)
            for (int i = 0; i < 1000; i++)
                burn = burn + (unsigned long)i;
    }
    return NULL;
}
