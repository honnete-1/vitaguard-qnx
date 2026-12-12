/*
 * rules.c - the 5 safety rules as a PURE function (no threads, no clocks,
 * no printing). The decision thread (decision.c) calls rules_step() once
 * per fridge second; tests/test_decision.c calls it with invented readings.
 */
#include <stdio.h>
#include <string.h>

#include "rules.h"

rules_state_t rules_initial(void)
{
    rules_state_t s;
    memset(&s, 0, sizeof(s));
    s.status = STATUS_NORMAL;
    return s;
}

const char *status_name(vg_status_t s)
{
    switch (s) {
    case STATUS_NORMAL:   return "NORMAL";
    case STATUS_WARNING:  return "WARNING";
    case STATUS_CRITICAL: return "CRITICAL";
    }
    return "?";
}

rules_result_t rules_step(rules_state_t s, rules_input_t in, double dt_s)
{
    rules_result_t r;
    memset(&r, 0, sizeof(r));
    r.previous = s.status;

    /* --- 1. Which raw conditions are true right now? ---
     * Exactly 8.0 C and exactly 2.0 C are still inside the allowed range. */
    bool hot      = in.temp_c > TEMP_MAX_C;
    bool cold     = in.temp_c < TEMP_MIN_C;
    bool in_range = !hot && !cold;

    /* --- 2. How long has each condition lasted? (reset to 0 when it stops) */
    s.hot_s      = hot          ? s.hot_s + dt_s      : 0.0;
    s.door_s     = in.door_open ? s.door_s + dt_s     : 0.0;
    s.in_range_s = in_range     ? s.in_range_s + dt_s : 0.0;
    s.since_alert_s += dt_s;

    /* --- 3. Apply the rules --- */
    r.hot_warning  = s.hot_s >= HOT_WARNING_AFTER_S;    /* rule 1 */
    r.hot_critical = s.hot_s >= HOT_CRITICAL_AFTER_S;   /* rule 2 */
    r.door_warning = s.door_s > DOOR_WARNING_AFTER_S;   /* rule 3 */
    r.freeze_risk  = cold;                              /* rule 5 */

    /* Status = the most severe active condition. */
    vg_status_t wanted = STATUS_NORMAL;
    if (r.hot_warning || r.door_warning || r.freeze_risk)
        wanted = STATUS_WARNING;
    if (r.hot_critical)
        wanted = STATUS_CRITICAL;

    if (wanted > s.status) {
        s.status = wanted;                 /* getting worse: react immediately */
    } else if (wanted < s.status) {
        /* getting better: only after 10 s inside 2..8 C (hysteresis),
         * so a temperature hovering around 8.0 C can't flip-flop.        */
        if (s.in_range_s >= RECOVERY_HOLD_S)
            s.status = wanted;
        else
            r.holding = true;
    }

    /* --- 4. Actuators --- */
    /* Backup battery: switch ON when CRITICAL without mains; once on, keep it
     * on until mains power returns. With mains present it is always off.   */
    r.backup_on = !in.mains_power && (in.backup_on || s.status == STATUS_CRITICAL);
    r.alarm_on  = (s.status == STATUS_CRITICAL);

    /* Rule 4: survival mode when running on backup with a low battery. */
    r.survival = r.backup_on && in.battery_pct < SURVIVAL_BATTERY_PCT;
    r.survival_changed = (r.survival != s.survival);
    s.survival = r.survival;

    /* --- 5. Alerts: on transitions, plus reminders at a fixed interval --- */
    if (s.status != r.previous) {
        r.alert = ALERT_TRANSITION;
        s.since_alert_s = 0.0;
    } else if (s.status == STATUS_CRITICAL && s.since_alert_s >= REPEAT_CRITICAL_S) {
        r.alert = ALERT_REPEAT;
        s.since_alert_s = 0.0;
    } else if (s.status == STATUS_WARNING && s.since_alert_s >= REPEAT_WARNING_S) {
        r.alert = ALERT_REPEAT;
        s.since_alert_s = 0.0;
    }

    r.status = s.status;
    r.next   = s;
    return r;
}

/* Human-readable reason, e.g. "temp 9.4 C above 8 C for 45 s". */
void rules_describe(const rules_result_t *r, const rules_input_t *in, char *buf, size_t n)
{
    size_t used = 0;
    buf[0] = '\0';

#define ADD(...)                                                          \
    do {                                                                  \
        if (used < n) {                                                   \
            int k = snprintf(buf + used, n - used, "%s", used ? "; " : ""); \
            if (k > 0) used += (size_t)k;                                 \
        }                                                                 \
        if (used < n) {                                                   \
            int k = snprintf(buf + used, n - used, __VA_ARGS__);          \
            if (k > 0) used += (size_t)k;                                 \
        }                                                                 \
    } while (0)

    if (r->hot_warning || r->hot_critical)
        ADD("temp %.1f C above 8 C for %.0f s", in->temp_c, r->next.hot_s);
    if (r->door_warning)
        ADD("door open %.0f s - close the door", r->next.door_s);
    if (r->freeze_risk)
        ADD("FREEZE RISK: temp %.1f C below 2 C", in->temp_c);
    if (r->holding)
        ADD("recovering: %.0f/%.0f s inside 2-8 C", r->next.in_range_s, RECOVERY_HOLD_S);
    if (used == 0)
        ADD("all readings within limits");
#undef ADD
}
