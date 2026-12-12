/*
 * ipc.c - how vitaguard and vg_logger talk to each other.
 *
 * Both programs include this file. It has two implementations of the same
 * small interface (see include/ipc.h):
 *
 *   QNX  : native message passing. The client's MsgSend() BLOCKS until the
 *          server has received the message AND replied with MsgReply().
 *          So "MsgSend returned 0" means "the row is written". If the
 *          server process dies, MsgSend fails at once and we know.
 *
 *   Linux: (test build only) a Unix domain socket plus a 1-byte reply,
 *          which gives the same "send, then wait for confirmation" behaviour.
 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ipc.h"

#ifdef __QNX__
/* =================================================================== */
/* QNX native message passing                                          */
/* =================================================================== */
#include <sys/dispatch.h>   /* name_attach, name_open, name_close */
#include <sys/iomsg.h>      /* _IO_CONNECT, _IO_BASE, _IO_MAX     */
#include <sys/neutrino.h>   /* MsgSend, MsgReceive, MsgReply      */

/* Our message type must not clash with the system's I/O message types. */
#define VG_MSG_LOG (_IO_MAX + 1)

typedef struct {
    uint16_t     type;       /* = VG_MSG_LOG */
    uint16_t     subtype;
    log_record_t rec;
} vg_log_msg_t;

/* Everything that can arrive at the server's channel. */
typedef union {
    uint16_t      type;
    struct _pulse pulse;     /* kernel notifications, e.g. "client disconnected" */
    vg_log_msg_t  log;
} vg_recv_buf_t;

struct ipc_server {
    name_attach_t *attach;
};

int ipc_client_connect(void)
{
    /* Looks up /dev/name/local/vitaguard_logger and returns a connection id. */
    return name_open(VG_LOGGER_NAME, 0);
}

int ipc_client_send(int coid, const log_record_t *r)
{
    vg_log_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.type = VG_MSG_LOG;
    msg.rec  = *r;
    int reply = -1;
    /* Blocks until vg_logger calls MsgReply(). Fails if vg_logger died. */
    if (MsgSend(coid, &msg, sizeof(msg), &reply, sizeof(reply)) == -1)
        return -1;
    return reply == 0 ? 0 : -1;
}

void ipc_client_close(int coid)
{
    name_close(coid);
}

ipc_server_t *ipc_server_open(void)
{
    ipc_server_t *s = calloc(1, sizeof(*s));
    if (!s)
        return NULL;
    /* Registers the name /dev/name/local/vitaguard_logger and creates a channel. */
    s->attach = name_attach(NULL, VG_LOGGER_NAME, 0);
    if (!s->attach) {
        free(s);
        return NULL;
    }
    return s;
}

int ipc_server_receive(ipc_server_t *s, log_record_t *rec)
{
    for (;;) {
        vg_recv_buf_t msg;
        /* Blocks until a message or a pulse arrives. rcvid identifies the sender. */
        int rcvid = MsgReceive(s->attach->chid, &msg, sizeof(msg), NULL);
        if (rcvid == -1)
            return -1;

        if (rcvid == 0) {                      /* a pulse, not a message */
            if (msg.pulse.code == _PULSE_CODE_DISCONNECT)
                ConnectDetach(msg.pulse.scoid); /* a client went away: clean up */
            continue;
        }
        if (msg.type == _IO_CONNECT) {         /* sent by the client's name_open() */
            MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        if (msg.type > _IO_BASE && msg.type <= _IO_MAX) {
            MsgError(rcvid, ENOSYS);           /* other system messages: not supported */
            continue;
        }
        if (msg.type == VG_MSG_LOG) {
            *rec = msg.log.rec;
            return rcvid;                      /* caller replies after writing */
        }
        MsgError(rcvid, EINVAL);
    }
}

int ipc_server_reply(ipc_server_t *s, int rcvid, int status)
{
    (void)s;
    /* Unblocks the client's MsgSend() and gives it our status. */
    return MsgReply(rcvid, EOK, &status, sizeof(status));
}

#else
/* =================================================================== */
/* Linux test build: Unix domain socket                                */
/* =================================================================== */
#include <sys/socket.h>
#include <sys/un.h>

struct ipc_server {
    int listen_fd;
    int client_fd;
};

/* read/write exactly n bytes (sockets may deliver data in pieces) */
static int read_all(int fd, void *buf, size_t n)
{
    char *p = buf;
    while (n > 0) {
        ssize_t k = read(fd, p, n);
        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0)
            return -1;
        p += k;
        n -= (size_t)k;
    }
    return 0;
}

static int write_all(int fd, const void *buf, size_t n)
{
    const char *p = buf;
    while (n > 0) {
        ssize_t k = send(fd, p, n, MSG_NOSIGNAL);
        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0)
            return -1;
        p += k;
        n -= (size_t)k;
    }
    return 0;
}

static void make_addr(struct sockaddr_un *a)
{
    memset(a, 0, sizeof(*a));
    a->sun_family = AF_UNIX;
    strncpy(a->sun_path, VG_LOGGER_SOCKET, sizeof(a->sun_path) - 1);
}

int ipc_client_connect(void)
{
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    struct sockaddr_un a;
    make_addr(&a);
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int ipc_client_send(int fd, const log_record_t *r)
{
    char ack;
    if (write_all(fd, r, sizeof(*r)) != 0)
        return -1;
    if (read_all(fd, &ack, 1) != 0)          /* wait for the logger's confirmation */
        return -1;
    return ack == 0 ? 0 : -1;
}

void ipc_client_close(int fd)
{
    close(fd);
}

ipc_server_t *ipc_server_open(void)
{
    ipc_server_t *s = calloc(1, sizeof(*s));
    if (!s)
        return NULL;
    s->client_fd = -1;
    s->listen_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s->listen_fd < 0) {
        free(s);
        return NULL;
    }
    struct sockaddr_un a;
    make_addr(&a);
    unlink(VG_LOGGER_SOCKET);                /* remove a stale socket from a dead logger */
    if (bind(s->listen_fd, (struct sockaddr *)&a, sizeof(a)) != 0 ||
        listen(s->listen_fd, 4) != 0) {
        close(s->listen_fd);
        free(s);
        return NULL;
    }
    return s;
}

int ipc_server_receive(ipc_server_t *s, log_record_t *rec)
{
    for (;;) {
        if (s->client_fd < 0) {
            s->client_fd = accept(s->listen_fd, NULL, NULL);
            if (s->client_fd < 0) {
                if (errno == EINTR)
                    continue;
                return -1;
            }
        }
        if (read_all(s->client_fd, rec, sizeof(*rec)) == 0)
            return s->client_fd;
        close(s->client_fd);                 /* client went away: wait for the next one */
        s->client_fd = -1;
    }
}

int ipc_server_reply(ipc_server_t *s, int fd, int status)
{
    (void)s;
    char ack = (char)(status == 0 ? 0 : 1);
    return write_all(fd, &ack, 1);
}
#endif
