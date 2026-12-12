/*
 * sensor.c - the SENSOR thread (priority 20, every 100 ms).
 *
 * There is no real fridge, so this file contains a small fridge
 * SIMULATOR plus the sensor loop that "reads" it:
 *   - temperature (affected by compressor, door, power, thermostat fault)
 *   - door, mains power, backup relay, battery level
 *
 * Every tick (100 ms real) advances fridge time by 1 s (DEMO_SPEED = 10).
 */
#include <stdlib.h>
#include <time.h>

#include "vitaguard.h"

/* ---------------- Simulation model constants ----------------------
 * All rates are "per fridge second". They are DEMO rates: deliberately
 * faster than a real vaccine fridge (which, with the door shut and no
 * power, can take hours to warm up) so that the whole power-cut story
 * fits into about one minute of video. Change them here to slow it down.
 */
#define SETPOINT_MAINS_C        4.5   /* compressor on mains holds ~4.5 C        */
#define SETPOINT_BACKUP_C       5.0   /* on backup battery it holds ~5 C         */
#define SETPOINT_FAULT_C       -4.0   /* broken thermostat: keeps cooling (freeze)*/
#define COOL_RATE_C_PER_S       0.08  /* how fast a running compressor cools     */
#define IDLE_WARM_C_PER_S       0.01  /* compressor paused: slow drift up        */
#define WARM_NO_POWER_C_PER_S   0.04  /* compressor stopped: warms toward room   */
#define DOOR_WARM_C_PER_S       0.10  /* open door lets warm air in              */
#define ROOM_TEMP_C            25.0
#define NOISE_C                 0.02  /* small random sensor/air drift           */
#define TEMP_CLAMP_MIN_C       -5.0   /* allows freezing                         */
#define TEMP_CLAMP_MAX_C       25.0

#define BATTERY_DRAIN_PCT_PER_S          0.40  /* compressor on battery          */
#define BATTERY_DRAIN_SURVIVAL_PCT_PER_S 0.10  /* loads shed: battery lasts longer */
#define BATTERY_RECHARGE_PCT_PER_S       0.05  /* on mains: slow recharge        */

#define SIM_DT_S ((double)SENSOR_PERIOD_MS / 1000.0 * DEMO_SPEED)  /* = 1.0 */

/* The part of the world the simulator needs for one step. */
typedef struct {
    double temp_c, battery_pct;
    bool   mains_power, door_open, freeze_fault, backup_on, survival_mode;
} world_t;

static double min_d(double a, double b) { return a < b ? a : b; }

/* Advance the simulated fridge by dt fridge-seconds. */
static void sim_step(world_t *w, double dt, unsigned int *seed)
{
    /* The compressor runs on mains, or on the backup battery if it is not empty. */
    bool compressor = w->mains_power || (w->backup_on && w->battery_pct > 0.0);

    double setpoint = w->freeze_fault ? SETPOINT_FAULT_C
                    : (w->mains_power ? SETPOINT_MAINS_C : SETPOINT_BACKUP_C);

    if (compressor) {
        if (w->temp_c > setpoint)          /* too warm: cool down toward setpoint */
            w->temp_c -= min_d(COOL_RATE_C_PER_S * dt, w->temp_c - setpoint);
        else                               /* cold enough: thermostat pauses     */
            w->temp_c += min_d(IDLE_WARM_C_PER_S * dt, setpoint - w->temp_c);
    } else if (w->temp_c < ROOM_TEMP_C) {  /* no cooling: warms toward room temp  */
        w->temp_c += WARM_NO_POWER_C_PER_S * dt;
    }

    if (w->door_open)
        w->temp_c += DOOR_WARM_C_PER_S * dt;

    /* random drift in [-NOISE_C, +NOISE_C] */
    w->temp_c += ((double)rand_r(seed) / RAND_MAX * 2.0 - 1.0) * NOISE_C;

    if (w->temp_c < TEMP_CLAMP_MIN_C) w->temp_c = TEMP_CLAMP_MIN_C;
    if (w->temp_c > TEMP_CLAMP_MAX_C) w->temp_c = TEMP_CLAMP_MAX_C;

    /* Battery: drains while it powers the compressor, recharges on mains. */
    if (!w->mains_power && w->backup_on && w->battery_pct > 0.0) {
        double rate = w->survival_mode ? BATTERY_DRAIN_SURVIVAL_PCT_PER_S
                                       : BATTERY_DRAIN_PCT_PER_S;
        w->battery_pct -= rate * dt;
    } else if (w->mains_power) {
        w->battery_pct += BATTERY_RECHARGE_PCT_PER_S * dt;
    }
    if (w->battery_pct < 0.0)   w->battery_pct = 0.0;
    if (w->battery_pct > 100.0) w->battery_pct = 100.0;
}

void *sensor_thread(void *arg)
{
    (void)arg;
    unsigned int seed = (unsigned int)time(NULL);
    periodic_t loop;
    /* window = last 10 real seconds of ticks */
    periodic_init(&loop, SENSOR_PERIOD_MS, DEADLINE_MISS_MS, 10000 / SENSOR_PERIOD_MS);

    while (g_running) {
        periodic_wait(&loop);              /* wake exactly every 100 ms */

        /* 1. copy what we need out of the shared state (tiny critical section) */
        world_t w;
        vg_lock();
        w.temp_c        = g_state.d.temp_c;
        w.battery_pct   = g_state.d.battery_pct;
        w.mains_power   = g_state.d.mains_power;
        w.door_open     = g_state.d.door_open;
        w.freeze_fault  = g_state.d.freeze_fault;
        w.backup_on     = g_state.d.backup_on;
        w.survival_mode = g_state.d.survival_mode;
        bool reset      = g_state.d.timing_reset_request;
        g_state.d.timing_reset_request = false;
        vg_unlock();

        if (reset)                         /* "reset_stats" command was used */
            periodic_reset_stats(&loop);

        /* 2. simulate + "read the sensors" (outside the lock) */
        sim_step(&w, SIM_DT_S, &seed);

        /* 3. publish the new readings and timing numbers */
        vg_lock();
        g_state.d.temp_c        = w.temp_c;
        g_state.d.battery_pct   = w.battery_pct;
        g_state.d.sim_time_s   += SIM_DT_S;
        g_state.d.sensor_timing = loop.stats;
        vg_unlock();
    }
    return NULL;
}
