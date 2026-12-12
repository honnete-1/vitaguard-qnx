/*
 * test_decision.c - unit tests for the 5 safety rules in rules_step().
 *
 * The rules are a pure function, so we can feed them invented readings
 * second by second and check the result. No threads, no timers.
 *
 * Run with:  make test
 */
#include <stdio.h>
#include <string.h>

#include "rules.h"

static int checks, failures;

#define CHECK(cond, msg)                                                  \
    do {                                                                  \
        checks++;                                                         \
        if (!(cond)) {                                                    \
            failures++;                                                   \
            printf("  FAIL line %d: %s\n", __LINE__, msg);                \
        }                                                                 \
    } while (0)

/* A normal reading: 4.5 C, door shut, mains on, backup off, battery full. */
static rules_input_t normal_input(void)
{
    rules_input_t in = { 4.5, false, true, false, 100.0 };
    return in;
}

/* Feed the same reading for `seconds` seconds (1 s steps). Returns the last result. */
static rules_result_t run(rules_state_t *s, rules_input_t in, int seconds)
{
    rules_result_t r;
    memset(&r, 0, sizeof(r));
    for (int i = 0; i < seconds; i++) {
        r = rules_step(*s, in, 1.0);
        *s = r.next;
    }
    return r;
}

static void test_normal(void)
{
    printf("normal readings stay NORMAL\n");
    rules_state_t s = rules_initial();
    rules_result_t r = run(&s, normal_input(), 300);
    CHECK(r.status == STATUS_NORMAL, "4.5 C should be NORMAL");
    CHECK(!r.backup_on && !r.alarm_on && !r.survival, "no actuators when NORMAL");
    CHECK(r.alert == ALERT_NONE, "no alerts when NORMAL");
}

static void test_rule1_rule2_hot(void)
{
    printf("rules 1+2: > 8 C for 30 s -> WARNING, for 120 s -> CRITICAL\n");
    rules_state_t s = rules_initial();
    rules_input_t in = normal_input();
    in.temp_c = 8.1;
    in.mains_power = false;

    rules_result_t r = run(&s, in, 29);
    CHECK(r.status == STATUS_NORMAL, "29 s above 8 C: still NORMAL");
    r = run(&s, in, 1);
    CHECK(r.status == STATUS_WARNING, "30 s above 8 C: WARNING");
    CHECK(r.alert == ALERT_TRANSITION, "WARNING transition alerts once");
    CHECK(!r.backup_on, "WARNING does not switch backup on");
    r = run(&s, in, 89);
    CHECK(r.status == STATUS_WARNING, "119 s above 8 C: still WARNING");
    r = run(&s, in, 1);
    CHECK(r.status == STATUS_CRITICAL, "120 s above 8 C: CRITICAL");
    CHECK(r.alert == ALERT_TRANSITION, "CRITICAL transition alerts");
    CHECK(r.backup_on, "CRITICAL without mains: backup battery ON");
    CHECK(r.alarm_on, "CRITICAL: local alarm ON");
}

static void test_edge_exactly_8(void)
{
    printf("edge: exactly 8.0 C is inside the range\n");
    rules_state_t s = rules_initial();
    rules_input_t in = normal_input();
    in.temp_c = 8.0;
    rules_result_t r = run(&s, in, 500);
    CHECK(r.status == STATUS_NORMAL, "8.0 C for 500 s stays NORMAL");
    CHECK(r.next.hot_s == 0.0, "8.0 C does not count as hot");
    in.temp_c = 8.01;
    r = run(&s, in, 30);
    CHECK(r.status == STATUS_WARNING, "8.01 C for 30 s is WARNING");
}

static void test_rule3_door(void)
{
    printf("rule 3: door open > 60 s -> WARNING\n");
    rules_state_t s = rules_initial();
    rules_input_t in = normal_input();
    in.door_open = true;
    rules_result_t r = run(&s, in, 60);
    CHECK(r.status == STATUS_NORMAL, "door open exactly 60 s: still NORMAL");
    r = run(&s, in, 1);
    CHECK(r.status == STATUS_WARNING, "door open 61 s: WARNING");
    CHECK(r.door_warning, "door_warning flag set");
    char buf[128];
    rules_describe(&r, &in, buf, sizeof(buf));
    CHECK(strstr(buf, "close the door") != NULL, "message says 'close the door'");
    in.door_open = false;                     /* temp was in range all along */
    r = run(&s, in, 1);
    CHECK(r.status == STATUS_NORMAL, "door closed, temp in range for > 10 s: NORMAL");
}

static void test_rule4_survival(void)
{
    printf("rule 4: on backup + battery < 20 %% -> SURVIVAL MODE\n");
    rules_state_t s = rules_initial();
    rules_input_t in = normal_input();
    in.mains_power = false;
    in.backup_on = true;
    in.battery_pct = 20.0;
    rules_result_t r = run(&s, in, 1);
    CHECK(r.backup_on, "backup stays on while mains is off");
    CHECK(!r.survival, "exactly 20 %: not survival");
    in.battery_pct = 19.9;
    r = run(&s, in, 1);
    CHECK(r.survival && r.survival_changed, "19.9 %: survival mode ON (changed)");
    r = run(&s, in, 1);
    CHECK(r.survival && !r.survival_changed, "survival stays on, no repeated change");
    in.mains_power = true;
    r = run(&s, in, 1);
    CHECK(!r.backup_on, "mains back: backup OFF");
    CHECK(!r.survival && r.survival_changed, "mains back: survival OFF");
    in.mains_power = true; in.backup_on = false; in.battery_pct = 5.0;
    r = run(&s, in, 1);
    CHECK(!r.survival, "low battery on mains is not survival mode");
}

static void test_rule5_freeze(void)
{
    printf("rule 5: < 2 C -> WARNING FREEZE RISK (edge: exactly 2.0 C)\n");
    rules_state_t s = rules_initial();
    rules_input_t in = normal_input();
    in.temp_c = 2.0;
    rules_result_t r = run(&s, in, 100);
    CHECK(r.status == STATUS_NORMAL, "2.0 C is inside the range");
    in.temp_c = 1.99;
    r = run(&s, in, 1);
    CHECK(r.status == STATUS_WARNING, "1.99 C: WARNING immediately");
    CHECK(r.freeze_risk, "freeze_risk flag set");
    char buf[128];
    rules_describe(&r, &in, buf, sizeof(buf));
    CHECK(strstr(buf, "FREEZE RISK") != NULL, "message says FREEZE RISK");
}

static void test_hysteresis(void)
{
    printf("recovery: NORMAL only after 10 s inside 2-8 C\n");
    rules_state_t s = rules_initial();
    rules_input_t in = normal_input();
    in.temp_c = 9.0;
    run(&s, in, 40);                           /* WARNING */
    in.temp_c = 5.0;
    rules_result_t r = run(&s, in, 9);
    CHECK(r.status == STATUS_WARNING, "9 s back in range: still WARNING");
    CHECK(r.holding, "holding flag set while waiting");
    r = run(&s, in, 1);
    CHECK(r.status == STATUS_NORMAL, "10 s back in range: NORMAL");
    CHECK(r.alert == ALERT_TRANSITION, "recovery is announced once");

    /* temperature bouncing over 8.0 must not reset to NORMAL early */
    s = rules_initial();
    in.temp_c = 9.0;
    run(&s, in, 40);
    in.temp_c = 7.9;
    run(&s, in, 5);
    in.temp_c = 8.2;
    run(&s, in, 1);
    in.temp_c = 7.9;
    r = run(&s, in, 9);
    CHECK(r.status == STATUS_WARNING, "range timer restarts after a bounce above 8 C");
    in.temp_c = 8.0;                           /* 8.0 counts as in range */
    r = run(&s, in, 1);
    CHECK(r.status == STATUS_NORMAL, "8.0 C counts toward the 10 s recovery");
}

static void test_no_alert_spam(void)
{
    printf("alerts: transitions + reminders (CRITICAL every 10 s, WARNING every 30 s)\n");
    rules_state_t s = rules_initial();
    rules_input_t in = normal_input();
    in.temp_c = 1.0;                           /* WARNING (freeze) from the first second */
    int alerts = 0;
    for (int i = 0; i < 91; i++) {             /* t = 1 .. 91 s */
        rules_result_t r = rules_step(s, in, 1.0);
        s = r.next;
        if (r.alert != ALERT_NONE) alerts++;
    }
    /* transition at t=1, reminders at t=31, 61, 91 */
    CHECK(alerts == 4, "WARNING: 1 transition + 3 reminders in 91 s");

    s = rules_initial();
    in = normal_input();
    in.temp_c = 12.0;
    in.mains_power = false;
    run(&s, in, 120);                          /* CRITICAL at t=120 */
    alerts = 0;
    for (int i = 0; i < 30; i++) {
        rules_result_t r = rules_step(s, in, 1.0);
        s = r.next;
        if (r.alert == ALERT_REPEAT) alerts++;
        CHECK(r.alert != ALERT_TRANSITION, "no new transition while CRITICAL holds");
    }
    CHECK(alerts == 3, "CRITICAL: a reminder every 10 s (3 in 30 s)");
}

static void test_most_severe_wins(void)
{
    printf("status = most severe active condition\n");
    rules_state_t s = rules_initial();
    rules_input_t in = normal_input();
    in.temp_c = 10.0;
    in.door_open = true;
    in.mains_power = false;
    rules_result_t r = run(&s, in, 120);
    CHECK(r.status == STATUS_CRITICAL, "hot 120 s + door open: CRITICAL");
    CHECK(r.door_warning && r.hot_critical, "both conditions reported");

    /* temp recovers, door still open: drops to WARNING (not NORMAL) after hold */
    in.temp_c = 5.0;
    in.backup_on = true;
    r = run(&s, in, 10);
    CHECK(r.status == STATUS_WARNING, "temp fixed but door still open: WARNING");
    CHECK(r.backup_on, "backup stays on until mains returns");
}

static void test_critical_with_mains(void)
{
    printf("CRITICAL with mains present: alarm yes, backup no\n");
    rules_state_t s = rules_initial();
    rules_input_t in = normal_input();
    in.temp_c = 11.0;                          /* e.g. broken compressor, mains is fine */
    rules_result_t r = run(&s, in, 120);
    CHECK(r.status == STATUS_CRITICAL, "CRITICAL");
    CHECK(r.alarm_on, "alarm on");
    CHECK(!r.backup_on, "backup battery is useless with mains present: off");
}

int main(void)
{
    test_normal();
    test_rule1_rule2_hot();
    test_edge_exactly_8();
    test_rule3_door();
    test_rule4_survival();
    test_rule5_freeze();
    test_hysteresis();
    test_no_alert_spam();
    test_most_severe_wins();
    test_critical_with_mains();

    printf("\n%d checks, %d failures\n", checks, failures);
    printf(failures == 0 ? "ALL TESTS PASSED\n" : "TESTS FAILED\n");
    return failures == 0 ? 0 : 1;
}
