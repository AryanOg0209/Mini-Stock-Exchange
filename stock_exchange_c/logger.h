/*
 * logger.h - IPC Logger Header
 * OS Lab Mini Project: Mini Stock Exchange Simulator
 *
 * Two source files implement this header:
 *   logger_ipc.c  → linked into server  (logger_send, logger_flush)
 *   logger.c      → standalone binary   (logger_run, main)
 */

#ifndef LOGGER_H
#define LOGGER_H

#include <sys/ipc.h>
#include <sys/msg.h>

/* ========== File where the logger writes events ========== */
#define TRADES_FILE      "trades.txt"

/* ========== System V IPC Message Queue key ========== */
#define MSG_QUEUE_KEY    0x1234ABCD

/* ========== Message type (must be > 0) ========== */
#define LOG_MTYPE        1

/* ========== IPC Message Structure ========== */
typedef struct {
    long mtype;           /* message type (LOG_MTYPE = 1) */
    char mtext[512];      /* log line text                */
} LogMessage;

/* ================================================================
 *  Functions implemented in logger_ipc.c (linked into server)
 * ================================================================ */

/* Send a log string to the IPC queue (non-blocking) */
void logger_send(const char *text);

/* Send the shutdown sentinel so logger process can exit cleanly */
void logger_flush(int msqid);

/* ================================================================
 *  Function implemented in logger.c (standalone logger binary)
 * ================================================================ */

/* Blocking receive loop – called from logger's main() */
void logger_run(void);

#endif /* LOGGER_H */
