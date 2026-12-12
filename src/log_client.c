/*
 * log_client.c - the LOG CLIENT thread (priority 10).
 *
 * Sends audit rows to the separate vg_logger process.
 *
 * Self-healing logging:
 *   - Every row first goes into a RING BUFFER in our own memory.
 *   - A row leaves the buffer only after the logger CONFIRMS it was
 *     written (on QNX: MsgSend() returns only after the logger's MsgReply()).
 *   - If the logger crashes, rows simply wait in the buffer. When the
 *     supervisor has restarted it, we reconnect and send the backlog.
 *   - Every row has a sequence number, so anyone can check that none is
 *     missing, and the logger ignores duplicates.
 *
 * Note: the sensor thread never talks to the logger. A slow or crashed
 * logger therefore can't delay a sensor sample.
 */
#include <stdio.h>
#include <string.h>

#include "ipc.h"
#include "vitaguard.h"

#define LOG_RING_SIZE  512
#define LOG_LOOP_MS    200     /* how often we try to send / reconnect */

static log_record_t    ring[LOG_RING_SIZE];
static unsigned long   created;    /* rows created so far (= last seq)      */
static unsigned long   confirmed;  /* rows the logger confirmed (or dropped) */
static unsigned long   lost;       /* rows dropped because the ring was full */
static pthread_mutex_t ring_lock = PTHREAD_MUTEX_INITIALIZER;

/* Create one audit row from the current state and put it in the ring. */
void log_client_enqueue(const char *action)
{
    vg_data_t d = vg_snapshot();           /* state lock taken and released here */

    log_record_t rec;
    memset(&rec, 0, sizeof(rec));
    wall_time_str(rec.timestamp, sizeof(rec.timestamp));
    rec.temp_c      = d.temp_c;
    rec.door_open   = d.door_open;
    rec.mains_power = d.mains_power;
    rec.backup_on   = d.backup_on;
    rec.battery_pct = d.battery_pct;
    snprintf(rec.status, sizeof(rec.status), "%s", status_name(d.status));
    snprintf(rec.action, sizeof(rec.action), "%s", action);

    pthread_mutex_lock(&ring_lock);
    if (created - confirmed >= LOG_RING_SIZE) {   /* full: drop the oldest */
        confirmed++;
        lost++;
    }
    created++;
    rec.seq = (uint32_t)created;
    ring[created % LOG_RING_SIZE] = rec;
    pthread_mutex_unlock(&ring_lock);
}

/* Publish our counters so the dashboard can show them. */
static void publish(bool connected)
{
    pthread_mutex_lock(&ring_lock);
    unsigned long sent = confirmed - lost, pending = created - confirmed, l = lost;
    pthread_mutex_unlock(&ring_lock);

    vg_lock();
    g_state.d.logger_connected = connected;
    g_state.d.rows_sent    = sent;
    g_state.d.rows_pending = pending;
    g_state.d.rows_lost    = l;
    vg_unlock();
}

/* Send every unconfirmed row, oldest first. Returns false if the link broke. */
static bool flush(int conn)
{
    for (;;) {
        log_record_t rec;
        pthread_mutex_lock(&ring_lock);
        bool empty = (confirmed == created);
        if (!empty)
            rec = ring[(confirmed + 1) % LOG_RING_SIZE];
        pthread_mutex_unlock(&ring_lock);
        if (empty)
            return true;

        /* Blocking send OUTSIDE the lock: waits for the logger's reply. */
        if (ipc_client_send(conn, &rec) != 0)
            return false;

        pthread_mutex_lock(&ring_lock);
        if (confirmed + 1 == rec.seq)    /* still the oldest? mark it done */
            confirmed++;
        pthread_mutex_unlock(&ring_lock);
    }
}

void *log_client_thread(void *arg)
{
    (void)arg;
    int conn = -1;
    double next_row = now_ms();
    bool stopping = false;
    bool was_connected = false;   /* used to print "reconnected" messages */

    for (;;) {
        if (!g_running && !stopping) {
            stopping = true;
            log_client_enqueue("SHUTDOWN");   /* last row of the run */
        }

        /* one periodic audit row per LOG_PERIOD_MS */
        if (!stopping && now_ms() >= next_row) {
            log_client_enqueue("-");
            next_row += LOG_PERIOD_MS;
        }

        /* (re)connect to the logger if needed */
        if (conn < 0) {
            conn = ipc_client_connect();
            if (conn >= 0) {
                pthread_mutex_lock(&ring_lock);
                unsigned long backlog = created - confirmed;
                pthread_mutex_unlock(&ring_lock);
                if (was_connected)
                    dash_log("[LOG] reconnected to the new vg_logger, sending %lu buffered row(s)",
                             backlog);
                was_connected = true;
            }
        }

        if (conn >= 0 && !flush(conn)) {
            ipc_client_close(conn);      /* logger gone: keep rows, retry later */
            conn = -1;
            dash_log("[LOG] lost connection to vg_logger - buffering rows");
        }
        publish(conn >= 0);

        if (stopping) {
            pthread_mutex_lock(&ring_lock);
            bool done = (confirmed == created);
            pthread_mutex_unlock(&ring_lock);
            static int tries;
            if (done || ++tries > 25)    /* give up after ~5 s */
                break;
        }
        sleep_ms(LOG_LOOP_MS);
    }
    if (conn >= 0)
        ipc_client_close(conn);
    return NULL;
}
