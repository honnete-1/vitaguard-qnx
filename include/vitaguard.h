/*
 * vitaguard.h - the "big picture" header shared by every file of the
 * main controller program (vitaguard).
 *
 * It contains:
 *   1. demo-time and timing constants
 *   2. the thread priority table
 *   3. the shared state (one struct protected by one mutex)
 *   4. the prototype of every thread function and helper
 */
#ifndef VITAGUARD_H
#define VITAGUARD_H

#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <sys/types.h>

#include "rules.h"
#include "timing.h"

/* ------------------------------------------------------------------ */
/* 1. Demo time                                                        */
/* ------------------------------------------------------------------ */
/*
 * Fridge problems unfold over minutes. A demo video has seconds.
 * DEMO_SPEED = 10 means: 1 real second = 10 "fridge seconds".
 * All safety rules (30 s, 120 s, 60 s ...) are measured in fridge time.
 */
#define DEMO_SPEED 10

/* How often each periodic thread runs, in REAL milliseconds. */
#define SENSOR_PERIOD_MS   100                  /* 10 samples per second  */
#define DECISION_PERIOD_MS (1000 / DEMO_SPEED)  /* = 1 fridge second      */
#define LOG_PERIOD_MS      1000                 /* one audit row per sec. */
#define DEADLINE_MISS_MS   10.0                 /* "late" if > 10 ms late */

/* Dashboard refresh (real ms). Slowed down in survival mode to save power. */
#define DASH_REFRESH_MS           500
#define DASH_REFRESH_SURVIVAL_MS  5000

/* ------------------------------------------------------------------ */
/* 2. Thread priorities (SCHED_FIFO: a higher number always runs first) */
/* ------------------------------------------------------------------ */
#define PRIO_SENSOR      20  /* must never miss a sample                */
#define PRIO_ALERT       18  /* alarms/SMS go out right after a problem  */
#define PRIO_DECISION    15  /* safety rules                             */
#define PRIO_SUPERVISOR  14  /* restarts the logger if it crashes        */
#define PRIO_COMMAND     13  /* demo commands typed by the presenter     */
#define PRIO_DASHBOARD   12  /* screen drawing                           */
#define PRIO_LOG_CLIENT  10  /* sends rows to the logger process         */
#define PRIO_STRESS       9  /* CPU hog: lower than everything we own    */

/* ------------------------------------------------------------------ */
/* 3. Shared state                                                     */
/* ------------------------------------------------------------------ */
/* Everything the threads share. Always read/write it while holding
 * g_state.lock, and hold the lock for as short a time as possible.     */
typedef struct {
    /* --- the simulated world, changed by demo commands --- */
    bool   mains_power;     /* grid electricity present?                */
    bool   door_open;
    bool   freeze_fault;    /* simulated broken thermostat              */

    /* --- sensor readings, written by the sensor thread --- */
    double sim_time_s;      /* fridge time since start                  */
    double temp_c;
    double battery_pct;

    /* --- actuators, written by the decision thread --- */
    bool   backup_on;       /* backup battery relay                     */
    bool   alarm_on;        /* local buzzer/light                       */
    bool   survival_mode;   /* low battery: non-essential loads shed    */
    bool   wifi_on;         /* a "non-essential load"                   */

    /* --- decision result --- */
    vg_status_t status;
    char   reason[128];

    /* --- measured timing of the sensor loop --- */
    timing_stats_t sensor_timing;
    bool   timing_reset_request;   /* set by the "reset_stats" command */

    /* --- audit logger health --- */
    pid_t  logger_pid;
    int    logger_restarts;
    bool   logger_connected;
    unsigned long rows_sent;     /* confirmed written by vg_logger      */
    unsigned long rows_pending;  /* waiting in our ring buffer          */
    unsigned long rows_lost;     /* ring buffer overflowed (should be 0)*/

    /* --- CPU stress demo --- */
    bool   stress_on;
    int    stress_threads;

    bool   fifo_ok;         /* did the OS grant our SCHED_FIFO priorities? */
} vg_data_t;

typedef struct {
    pthread_mutex_t lock;
    vg_data_t       d;
} vg_shared_t;

extern vg_shared_t g_state;

/* 1 while the program runs; set to 0 by "quit" or Ctrl+C. */
extern volatile sig_atomic_t g_running;

/* main.c helpers */
void      vg_lock(void);
void      vg_unlock(void);
vg_data_t vg_snapshot(void);     /* copy of the whole state (takes the lock) */
double    vg_sim_time(void);
int       vg_start_thread(pthread_t *t, const char *name, int prio,
                          void *(*fn)(void *), void *arg);

/* ------------------------------------------------------------------ */
/* 4. Event reports (one per incident, written to events.log)          */
/* ------------------------------------------------------------------ */
#define EVENT_MAX_ACTIONS 40

typedef struct {
    int         number;
    char        start_wall[32], end_wall[32];
    double      start_sim_s, end_sim_s;
    double      max_temp_c, min_temp_c;
    double      above8_s, below2_s;       /* fridge seconds                */
    vg_status_t worst;
    bool        ended_by_shutdown;
    int         n_actions;
    char        actions[EVENT_MAX_ACTIONS][100];
} event_report_t;

/* ------------------------------------------------------------------ */
/* Thread functions and module APIs                                    */
/* ------------------------------------------------------------------ */
/* sensor.c */
void *sensor_thread(void *arg);

/* decision.c (the thread; the pure rules are in rules.c / rules.h) */
void *decision_thread(void *arg);

/* alert.c */
void *alert_thread(void *arg);
void  alert_sms(const char *to, const char *fmt, ...);
void  alert_line(const char *fmt, ...);
void  alert_report(const event_report_t *report);
void  alert_stop(void);

/* dashboard.c */
void  dash_init(bool ansi);
void  dash_shutdown(void);
void  dash_log(const char *fmt, ...);
void  dash_print_status_line(void);
void  dash_print(const char *fmt, ...);
bool  dash_is_ansi(void);
void *dashboard_thread(void *arg);

/* command.c */
void *command_thread(void *arg);

/* supervisor.c */
void  supervisor_init(const char *argv0);
void *supervisor_thread(void *arg);
int   supervisor_kill_logger(void);
void  supervisor_stop_logger(void);

/* log_client.c */
void  log_client_enqueue(const char *action);
void *log_client_thread(void *arg);

/* stress.c */
void *stress_thread(void *arg);
int   stress_thread_count(void);
void  stress_set(bool on);

#endif /* VITAGUARD_H */
