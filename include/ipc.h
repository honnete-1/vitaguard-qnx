/*
 * ipc.h - the small interface between the controller (vitaguard) and the
 * audit logger process (vg_logger).
 *
 * On QNX it is implemented with native message passing:
 *     server: name_attach() + MsgReceive() + MsgReply()
 *     client: name_open()   + MsgSend()
 * On the Linux test build the same functions use a Unix domain socket and
 * a one-byte reply, so the behaviour ("send, then wait for confirmation")
 * is the same. See src/ipc.c.
 */
#ifndef IPC_H
#define IPC_H

#include <stdint.h>

#define VG_LOGGER_NAME   "vitaguard_logger"            /* QNX: /dev/name/local/... */
#define VG_LOGGER_SOCKET "/tmp/vitaguard_logger.sock"  /* Linux test build         */

/* One audit row. Sent as raw bytes (both programs run on the same machine). */
typedef struct {
    uint32_t seq;            /* 1, 2, 3 ... lets anyone check that no row is missing */
    char     timestamp[32];  /* wall-clock time when the row was CREATED            */
    double   temp_c;
    uint8_t  door_open;
    uint8_t  mains_power;
    uint8_t  backup_on;
    uint8_t  pad;
    double   battery_pct;
    char     status[12];
    char     action[40];
} log_record_t;

/* ---- client side (used by src/log_client.c) ---- */
int  ipc_client_connect(void);                         /* returns a handle, or -1 */
int  ipc_client_send(int conn, const log_record_t *r); /* 0 = logger confirmed it */
void ipc_client_close(int conn);

/* ---- server side (used by logger/vg_logger.c) ---- */
typedef struct ipc_server ipc_server_t;
ipc_server_t *ipc_server_open(void);
/* Waits for the next record. Returns a "reply handle" (>= 0) or -1. */
int  ipc_server_receive(ipc_server_t *s, log_record_t *rec);
/* Tells the client the record is safely written. */
int  ipc_server_reply(ipc_server_t *s, int handle, int status);

#endif /* IPC_H */
