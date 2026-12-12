/*
 * decision.c - the DECISION thread (priority 15, every 1 fridge second).
 *
 * Every fridge second it:
 *   1. reads the sensors (a snapshot of the shared state)
 *   2. calls rules_step() - the pure safety rules in rules.c
 *   3. switches the actuators (backup relay, alarm, survival mode)
 *   4. sends alerts on TRANSITIONS only (plus timed reminders)
 *   5. builds an event report for each incident (written by alert.c)
 */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "vitaguard.h"

/* Add one line to the timeline of the current event report. */
static void ev_add(event_report_t *ev, bool in_event, double sim_s, const char *fmt, ...)
{
    if (!in_event || ev->n_actions >= EVENT_MAX_ACTIONS)
        return;
    char ft[16];
    fridge_time_str(sim_s, ft, sizeof(ft));
    char text[80];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    snprintf(ev->actions[ev->n_actions++], sizeof(ev->actions[0]), "%s  %s", ft, text);
}

/* Send the SMS that belongs to a status change or a reminder. */
static void send_status_alerts(const rules_result_t *r, const char *reason,
                               double temp_c, int event_no)
{
    const char *again = (r->alert == ALERT_REPEAT) ? "(reminder) still " : "";

    switch (r->status) {
    case STATUS_WARNING:
        alert_sms("health worker", "%sFridge 1 WARNING: %s. Please check the fridge.",
                  again, reason);
        break;
    case STATUS_CRITICAL:
        alert_sms("health worker", "%sFridge 1 CRITICAL: %s. %s",
                  again, reason, r->backup_on ? "Backup battery + alarm ON." : "Local alarm ON.");
        alert_sms("district hospital", "%sFridge 1 CRITICAL: %s. Health worker notified.",
                  again, reason);
        break;
    case STATUS_NORMAL:
        alert_sms("health worker", "Fridge 1 back to NORMAL (%.1f C). Event report #%d in "
                  "events.log: vaccines flagged for your review.", temp_c, event_no);
        break;
    }
}

void *decision_thread(void *arg)
{
    (void)arg;
    rules_state_t  rs = rules_initial();
    event_report_t ev;
    memset(&ev, 0, sizeof(ev));
    bool in_event = false;
    int  event_count = 0;
    int  reminders = 0;          /* reminder SMS since the last status change */

    periodic_t loop;
    periodic_init(&loop, DECISION_PERIOD_MS, DEADLINE_MISS_MS, 10);

    vg_data_t prev = vg_snapshot();
    double last_sim = prev.sim_time_s;

    while (g_running) {
        periodic_wait(&loop);

        /* 1. Read the latest sensor values. */
        vg_data_t d = vg_snapshot();
        double dt = d.sim_time_s - last_sim;   /* fridge seconds since last time */
        if (dt <= 0.0)
            continue;
        last_sim = d.sim_time_s;

        /* 2. Run the rules. */
        rules_input_t in = { d.temp_c, d.door_open, d.mains_power, d.backup_on, d.battery_pct };
        rules_result_t r = rules_step(rs, in, dt);
        rs = r.next;
        char reason[128];
        rules_describe(&r, &in, reason, sizeof(reason));

        /* 3. Switch the (simulated) actuators. Tiny critical section. */
        vg_lock();
        g_state.d.backup_on     = r.backup_on;
        g_state.d.alarm_on      = r.alarm_on;
        g_state.d.survival_mode = r.survival;
        g_state.d.wifi_on       = !r.survival;   /* WiFi is shed in survival mode */
        g_state.d.status        = r.status;
        snprintf(g_state.d.reason, sizeof(g_state.d.reason), "%s", reason);
        vg_unlock();

        double t = d.sim_time_s;
        bool hot  = d.temp_c > TEMP_MAX_C;
        bool cold = d.temp_c < TEMP_MIN_C;

        /* 4. Event bookkeeping: an event starts when we leave NORMAL. */
        if (r.status != STATUS_NORMAL && r.previous == STATUS_NORMAL) {
            memset(&ev, 0, sizeof(ev));
            in_event = true;
            ev.number = ++event_count;
            reminders = 0;
            wall_time_str(ev.start_wall, sizeof(ev.start_wall));
            ev.start_sim_s = t;
            ev.max_temp_c = ev.min_temp_c = d.temp_c;
            ev.above8_s = rs.hot_s;                 /* time already spent above 8 C */
            ev.below2_s = cold ? dt : 0.0;
            ev.worst = r.status;
            ev_add(&ev, in_event, t, "event start: temp %.1f C, mains %s, door %s",
                   d.temp_c, d.mains_power ? "ON" : "OFF", d.door_open ? "OPEN" : "CLOSED");
        } else if (in_event) {
            if (d.temp_c > ev.max_temp_c) ev.max_temp_c = d.temp_c;
            if (d.temp_c < ev.min_temp_c) ev.min_temp_c = d.temp_c;
            if (hot)  ev.above8_s += dt;
            if (cold) ev.below2_s += dt;
            if (r.status > ev.worst) ev.worst = r.status;
        }

        /* Things that happened in the world (from demo commands). */
        if (d.mains_power != prev.mains_power)
            ev_add(&ev, in_event, t, "observed: mains power %s", d.mains_power ? "restored" : "lost");
        if (d.door_open != prev.door_open)
            ev_add(&ev, in_event, t, "observed: door %s", d.door_open ? "opened" : "closed");
        if (d.freeze_fault != prev.freeze_fault)
            ev_add(&ev, in_event, t, "observed: thermostat %s", d.freeze_fault ? "fault" : "repaired");

        /* 5. Status changes and reminders -> messages, audit rows, alerts. */
        if (r.alert == ALERT_TRANSITION) {
            if (reminders > 0) {
                ev_add(&ev, in_event, t, "%d reminder SMS sent while %s", reminders,
                       status_name(r.previous));
                reminders = 0;
            }
            alert_line("[STATUS] %s -> %s: %s", status_name(r.previous), status_name(r.status), reason);
            char action[40];
            snprintf(action, sizeof(action), "STATUS_%s", status_name(r.status));
            log_client_enqueue(action);
            ev_add(&ev, in_event, t, "status -> %s (%.1f C)", status_name(r.status), d.temp_c);
            send_status_alerts(&r, reason, d.temp_c, ev.number);
            if (r.status != STATUS_NORMAL)
                ev_add(&ev, in_event, t, "SMS sent to health worker%s",
                       r.status == STATUS_CRITICAL ? " + district hospital" : "");
        } else if (r.alert == ALERT_REPEAT) {
            send_status_alerts(&r, reason, d.temp_c, ev.number);
            reminders++;                 /* summarised in the report, not one line each */
        }

        if (r.backup_on != d.backup_on) {
            alert_line("[RELAY] backup battery %s (simulated relay)", r.backup_on ? "ON" : "OFF");
            log_client_enqueue(r.backup_on ? "BACKUP_ON" : "BACKUP_OFF");
            ev_add(&ev, in_event, t, "backup battery %s (%.0f%%)", r.backup_on ? "ON" : "OFF", d.battery_pct);
        }
        if (r.alarm_on != d.alarm_on) {
            alert_line("[ALARM] local alarm %s (simulated buzzer and light)", r.alarm_on ? "ON" : "OFF");
            log_client_enqueue(r.alarm_on ? "ALARM_ON" : "ALARM_OFF");
            ev_add(&ev, in_event, t, "local alarm %s", r.alarm_on ? "ON" : "OFF");
        }
        if (r.survival_changed) {
            if (r.survival) {
                /* round DOWN for display, so 19.96 % shows as 19.9 % (not "20.0 % < 20 %") */
                double shown = floor(d.battery_pct * 10.0) / 10.0;
                alert_line("[SURVIVAL] battery %.1f%% < 20%%: SURVIVAL MODE ON - WiFi OFF, "
                           "dashboard refresh every 5 s", shown);
                alert_sms("health worker", "Fridge 1 backup battery low (%.1f%%): survival mode ON "
                          "to keep the compressor running longer.", shown);
            } else {
                alert_line("[SURVIVAL] survival mode OFF - WiFi ON, normal dashboard refresh");
            }
            log_client_enqueue(r.survival ? "SURVIVAL_ON" : "SURVIVAL_OFF");
            ev_add(&ev, in_event, t, "survival mode %s (battery %.1f%%)",
                   r.survival ? "ON" : "OFF", d.battery_pct);
        }

        /* 6. Event end: back to NORMAL -> write the report. */
        if (in_event && r.status == STATUS_NORMAL && r.previous != STATUS_NORMAL) {
            wall_time_str(ev.end_wall, sizeof(ev.end_wall));
            ev.end_sim_s = t;
            alert_report(&ev);
            in_event = false;
        }

        prev = d;
    }

    /* Program is stopping in the middle of an incident: still write a report. */
    if (in_event) {
        if (reminders > 0)
            ev_add(&ev, in_event, vg_sim_time(), "%d reminder SMS sent", reminders);
        wall_time_str(ev.end_wall, sizeof(ev.end_wall));
        ev.end_sim_s = vg_sim_time();
        ev.ended_by_shutdown = true;
        alert_report(&ev);
    }
    return NULL;
}
