/*
 * command.c - the COMMAND thread (priority 13).
 *
 * Reads one demo command per line from the keyboard (stdin) and changes
 * the simulated world. Because it reads stdin, you can also feed it a
 * script:   ./vitaguard < scenarios/power_cut.txt
 * ("wait N" pauses the script for N real seconds).
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vitaguard.h"

static void print_help(void)
{
    dash_print(
        "Demo commands:\n"
        "  cut_power      mains OFF (compressor stops, fridge warms)\n"
        "  restore_power  mains ON (backup OFF, battery recharges)\n"
        "  open_door      door open (fridge warms slowly)\n"
        "  close_door     door closed\n"
        "  freeze         simulated thermostat fault (temperature drops below 2 C)\n"
        "  fix            repair the thermostat fault\n"
        "  battery N      set battery level to N %% (demo shortcut)\n"
        "  kill_logger    SIGKILL the vg_logger process (a real crash)\n"
        "  stress_on      start the low-priority CPU hog threads\n"
        "  stress_off     stop them\n"
        "  reset_stats    reset the sensor timing statistics\n"
        "  status         print a one-line status summary\n"
        "  wait N         pause N real seconds (useful in scripts)\n"
        "  help           this list\n"
        "  quit           stop VitaGuard\n");
}

/* Set one boolean in the shared state and say what happened. */
static void set_world(bool *field, bool value, const char *msg, const char *audit_action)
{
    vg_lock();
    *field = value;
    vg_unlock();
    dash_log("[DEMO] %s", msg);
    log_client_enqueue(audit_action);
}

static void execute(char *line)
{
    /* strip spaces / newline at both ends */
    char *cmd = line;
    while (isspace((unsigned char)*cmd)) cmd++;
    size_t len = strlen(cmd);
    while (len > 0 && isspace((unsigned char)cmd[len - 1])) cmd[--len] = '\0';
    if (len == 0 || cmd[0] == '#')       /* empty line or script comment */
        return;

    if (strcmp(cmd, "cut_power") == 0) {
        set_world(&g_state.d.mains_power, false, "mains power CUT", "DEMO_CUT_POWER");
    } else if (strcmp(cmd, "restore_power") == 0) {
        set_world(&g_state.d.mains_power, true, "mains power RESTORED", "DEMO_RESTORE_POWER");
    } else if (strcmp(cmd, "open_door") == 0) {
        set_world(&g_state.d.door_open, true, "door OPENED", "DEMO_OPEN_DOOR");
    } else if (strcmp(cmd, "close_door") == 0) {
        set_world(&g_state.d.door_open, false, "door CLOSED", "DEMO_CLOSE_DOOR");
    } else if (strcmp(cmd, "freeze") == 0) {
        set_world(&g_state.d.freeze_fault, true, "thermostat FAULT (keeps cooling)", "DEMO_FREEZE");
    } else if (strcmp(cmd, "fix") == 0) {
        set_world(&g_state.d.freeze_fault, false, "thermostat repaired", "DEMO_FIX");
    } else if (strncmp(cmd, "battery ", 8) == 0) {
        double pct = atof(cmd + 8);
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        vg_lock();
        g_state.d.battery_pct = pct;
        vg_unlock();
        dash_log("[DEMO] battery set to %.0f%%", pct);
        log_client_enqueue("DEMO_SET_BATTERY");
    } else if (strcmp(cmd, "kill_logger") == 0) {
        int pid = supervisor_kill_logger();
        if (pid > 0)
            dash_log("[DEMO] sent SIGKILL to vg_logger (pid %d)", pid);
        else
            dash_log("[DEMO] no logger process to kill");
    } else if (strcmp(cmd, "stress_on") == 0) {
        vg_lock();
        g_state.d.stress_on = true;
        vg_unlock();
        dash_log("[DEMO] CPU stress ON (%d hog threads at priority %d)",
                 stress_thread_count(), PRIO_STRESS);
    } else if (strcmp(cmd, "stress_off") == 0) {
        vg_lock();
        g_state.d.stress_on = false;
        vg_unlock();
        dash_log("[DEMO] CPU stress OFF");
    } else if (strcmp(cmd, "reset_stats") == 0) {
        vg_lock();
        g_state.d.timing_reset_request = true;
        vg_unlock();
        dash_log("[DEMO] sensor timing statistics reset");
    } else if (strcmp(cmd, "status") == 0) {
        dash_print_status_line();
    } else if (strncmp(cmd, "wait ", 5) == 0) {
        int ms = (int)(atof(cmd + 5) * 1000.0);
        while (ms > 0 && g_running) {         /* sleep in small steps so quit works */
            sleep_ms(ms > 100 ? 100 : ms);
            ms -= 100;
        }
    } else if (strcmp(cmd, "help") == 0) {
        print_help();
    } else if (strcmp(cmd, "quit") == 0 || strcmp(cmd, "exit") == 0) {
        dash_log("[DEMO] quit requested");
        g_running = 0;
    } else {
        dash_log("unknown command '%.40s' (type help)", cmd);
    }
}

void *command_thread(void *arg)
{
    (void)arg;
    char line[128];
    if (dash_is_ansi())
        dash_print("Type 'help' for the demo commands.\nvitaguard> ");

    while (g_running) {
        if (!fgets(line, sizeof(line), stdin)) {
            /* end of input (Ctrl+D, or the script file ended) */
            dash_log("[DEMO] end of input - stopping");
            g_running = 0;
            break;
        }
        execute(line);
        if (dash_is_ansi() && g_running)
            dash_print("vitaguard> ");
    }
    return NULL;
}
