/*
 * vg_logger.c - the AUDIT LOGGER, a separate process.
 *
 * It waits for audit rows from vitaguard (QNX: MsgReceive), appends each
 * one to vitaguard_log.csv, flushes it, and only THEN replies (MsgReply).
 * That reply is what tells the controller "this row is safe".
 *
 * Started (and restarted after a crash) by vitaguard's supervisor thread.
 *   --fresh : first start of a run. The previous CSV is renamed to
 *             vitaguard_log.prev.csv and a new file is started.
 * Without --fresh (a restart after a crash) it continues the same file and
 * ignores rows it has already written (rows carry a sequence number).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ipc.h"

#define CSV_FILE  "vitaguard_log.csv"
#define PREV_FILE "vitaguard_log.prev.csv"
#define CSV_HEADER "seq,timestamp,temp_c,door,mains_power,backup_on,battery_pct,status,action\n"

/* Read the CSV and return the sequence number of its last row (0 if none). */
static unsigned long last_seq_in_file(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    char line[256];
    unsigned long last = 0;
    while (fgets(line, sizeof(line), f)) {
        char *end;
        unsigned long v = strtoul(line, &end, 10);
        if (end != line && *end == ',')   /* skips the header line */
            last = v;
    }
    fclose(f);
    return last;
}

int main(int argc, char **argv)
{
    int fresh = (argc > 1 && strcmp(argv[1], "--fresh") == 0);
    if (fresh)
        rename(CSV_FILE, PREV_FILE);       /* keep the previous run, start clean */

    unsigned long last_seq = last_seq_in_file(CSV_FILE);

    FILE *csv = fopen(CSV_FILE, "a");
    if (!csv) {
        perror("vg_logger: cannot open " CSV_FILE);
        return 1;
    }
    /* In "a" (append) mode, where the file position starts is up to the OS:
     * Linux starts at the end, QNX starts at 0 until the first write. So jump
     * to the end ourselves before asking "is the file empty?". Without this,
     * QNX re-wrote the header line after every logger restart. */
    fseek(csv, 0, SEEK_END);
    if (ftell(csv) == 0) {                 /* new, empty file: write the header */
        fputs(CSV_HEADER, csv);
        fflush(csv);
    }

    ipc_server_t *srv = ipc_server_open();
    if (!srv) {
        perror("vg_logger: cannot register " VG_LOGGER_NAME);
        return 1;
    }

    for (;;) {
        log_record_t r;
        int handle = ipc_server_receive(srv, &r);   /* wait for the next row */
        if (handle < 0)
            continue;

        if (r.seq > last_seq) {           /* not a duplicate: write it */
            r.timestamp[sizeof(r.timestamp) - 1] = '\0';
            r.status[sizeof(r.status) - 1] = '\0';
            r.action[sizeof(r.action) - 1] = '\0';
            fprintf(csv, "%u,%s,%.2f,%s,%s,%s,%.1f,%s,%s\n",
                    (unsigned)r.seq, r.timestamp, r.temp_c,
                    r.door_open ? "OPEN" : "CLOSED",
                    r.mains_power ? "ON" : "OFF",
                    r.backup_on ? "ON" : "OFF",
                    r.battery_pct, r.status, r.action);
            /* hand the data to the OS now: if this process is killed one
             * instruction later, the row is still in the file */
            fflush(csv);
            last_seq = r.seq;
        }
        ipc_server_reply(srv, handle, 0);  /* "row is safe" -> client continues */
    }
    return 0;
}
