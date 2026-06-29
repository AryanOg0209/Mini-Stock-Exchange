/*
 * logger_ipc.c – IPC helper (linked into server)
 * Mini Stock Exchange OS Lab Project
 *
 * Only contains logger_send() and logger_flush().
 * The logger_run() main loop lives in logger.c (separate binary).
 */

#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/ipc.h>
#include <sys/msg.h>

#include "logger.h"

/* ================================================================
 *  logger_send()
 *  Called by server to push a log string into the IPC queue.
 *  Non-blocking: drops message silently if queue is full.
 * ================================================================ */
void logger_send(const char *text)
{
    /* Attach to existing queue (logger process must have created it) */
    int msqid = msgget((key_t)MSG_QUEUE_KEY, 0666);
    if (msqid < 0) {
        /* Logger not running – silently ignore */
        return;
    }

    LogMessage msg;
    msg.mtype = LOG_MTYPE;
    strncpy(msg.mtext, text, sizeof(msg.mtext) - 1);
    msg.mtext[sizeof(msg.mtext) - 1] = '\0';

    /* IPC_NOWAIT: never block the server thread */
    msgsnd(msqid, &msg, sizeof(msg.mtext), IPC_NOWAIT);
}

/* ================================================================
 *  logger_flush()
 *  Send the shutdown sentinel to the logger process.
 * ================================================================ */
void logger_flush(int msqid)
{
    if (msqid < 0) return;

    LogMessage msg;
    msg.mtype = LOG_MTYPE;
    strncpy(msg.mtext, "__SHUTDOWN__", sizeof(msg.mtext) - 1);
    msgsnd(msqid, &msg, sizeof(msg.mtext), 0);
}
