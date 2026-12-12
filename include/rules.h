/*
 * rules.h - the safety rules as a PURE function.
 *
 * "Pure" means: rules_step() only looks at its inputs and returns a
 * result. It does not read clocks, print, lock mutexes or touch globals.
 * That is why tests/test_decision.c can test every rule without threads.
 */
#ifndef RULES_H
#define RULES_H

#include <stdbool.h>
#include <stddef.h>

/* Status = the most severe active condition. Order matters: NORMAL < WARNING < CRITICAL. */
typedef enum {
    STATUS_NORMAL   = 0,
    STATUS_WARNING  = 1,
    STATUS_CRITICAL = 2
} vg_status_t;

/* --- Rule thresholds (all times are fridge seconds) --- */
#define TEMP_MAX_C              8.0   /* vaccines must stay at 2..8 C        */
#define TEMP_MIN_C              2.0
#define HOT_WARNING_AFTER_S    30.0   /* rule 1: > 8 C for 30 s  -> WARNING  */
#define HOT_CRITICAL_AFTER_S  120.0   /* rule 2: > 8 C for 120 s -> CRITICAL */
#define DOOR_WARNING_AFTER_S   60.0   /* rule 3: door open > 60 s -> WARNING */
#define SURVIVAL_BATTERY_PCT   20.0   /* rule 4: on backup and < 20 %        */
                                      /* rule 5: < 2 C -> WARNING FREEZE RISK */
#define RECOVERY_HOLD_S        10.0   /* back to NORMAL only after 10 s in 2..8 C */
#define REPEAT_CRITICAL_S      10.0   /* repeat alerts while CRITICAL        */
#define REPEAT_WARNING_S       30.0   /* repeat alerts while WARNING         */

/* What the rules look at (one reading). */
typedef struct {
    double temp_c;
    bool   door_open;
    bool   mains_power;
    bool   backup_on;     /* current position of the backup relay */
    double battery_pct;
} rules_input_t;

/* What the rules remember between two calls. */
typedef struct {
    vg_status_t status;
    double hot_s;          /* how long temp has been > 8 C        */
    double door_s;         /* how long the door has been open     */
    double in_range_s;     /* how long temp has been in 2..8 C    */
    double since_alert_s;  /* time since the last alert           */
    bool   survival;
} rules_state_t;

typedef enum {
    ALERT_NONE = 0,
    ALERT_TRANSITION,      /* status changed: alert now           */
    ALERT_REPEAT           /* same status, reminder interval hit  */
} alert_kind_t;

/* What the rules decide. */
typedef struct {
    rules_state_t next;    /* feed this back in on the next call  */
    vg_status_t   status;
    vg_status_t   previous;
    bool backup_on;        /* desired backup relay position       */
    bool alarm_on;         /* local alarm                         */
    bool survival;         /* survival mode flag (rule 4)         */
    bool survival_changed;
    alert_kind_t  alert;

    /* which conditions are active right now (used for messages) */
    bool hot_warning, hot_critical, door_warning, freeze_risk;
    bool holding;          /* status kept high by the recovery hold */
} rules_result_t;

rules_state_t  rules_initial(void);
rules_result_t rules_step(rules_state_t state, rules_input_t in, double dt_s);
const char    *status_name(vg_status_t s);
void           rules_describe(const rules_result_t *r, const rules_input_t *in,
                              char *buf, size_t n);

#endif /* RULES_H */
