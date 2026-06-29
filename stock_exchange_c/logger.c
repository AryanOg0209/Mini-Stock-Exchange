/*
 * logger.c – IPC Logger Process (standalone binary)
 * OS Lab Mini Project: Mini Stock Exchange Simulator
 *
 * IPC Method: System V Message Queue
 *
 * This binary is compiled as ./logger – a SEPARATE PROCESS.
 * Start it BEFORE ./server.
 *
 * It blocks on msgrcv() and writes every received message to
 * trades.txt using exclusive flock() for data consistency.
 *
 *   ./logger &      (run in background, or in its own terminal)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <sys/file.h>
#include <fcntl.h>

#include "logger.h"

/* ================================================================
 *  Graceful shutdown handler
 * ================================================================ */
static void handle_signal(int sig)
{
    (void)sig;
    printf("\n[LOGGER] Caught signal – shutting down.\n");
    exit(0);
}

/* ================================================================
 *  logger_run()
 *  Blocking loop: receive IPC messages, write to trades.txt.
 * ================================================================ */
void logger_run(void)
{
    /* Create or reuse the System V message queue */
    int msqid = msgget((key_t)MSG_QUEUE_KEY, IPC_CREAT | 0666);
    if (msqid < 0) {
        perror("[LOGGER] msgget failed");
        exit(EXIT_FAILURE);
    }

    printf("[LOGGER] IPC message queue id = %d\n", msqid);
    printf("[LOGGER] Writing events to '%s'\n", TRADES_FILE);
    printf("[LOGGER] Ready – waiting for messages from server...\n\n");

    LogMessage msg;

    while (1) {
        /* Blocking receive – mtype 1 */
        ssize_t ret = msgrcv(msqid, &msg, sizeof(msg.mtext), LOG_MTYPE, 0);
        if (ret < 0) {
            perror("[LOGGER] msgrcv");
            continue;
        }

        /* Shutdown sentinel sent by server on exit */
        if (strcmp(msg.mtext, "__SHUTDOWN__") == 0) {
            printf("[LOGGER] Shutdown sentinel received. Exiting.\n");
            /* Remove the queue so we start fresh next session */
            msgctl(msqid, IPC_RMID, NULL);
            break;
        }

        /* Open trades.txt in append mode */
        FILE *fp = fopen(TRADES_FILE, "a");
        if (!fp) {
            perror("[LOGGER] fopen trades.txt");
            continue;
        }

        /* Exclusive file lock – ensures single-writer even if multiple
         * logger instances are running (shouldn't happen, but safe). */
        flock(fileno(fp), LOCK_EX);

        /* Timestamp */
        time_t now = time(NULL);
        char timebuf[32];
        strftime(timebuf, sizeof(timebuf), "%Y-%m-%d %H:%M:%S",
                 localtime(&now));

        fprintf(fp, "[%s] %s\n", timebuf, msg.mtext);
        fflush(fp);

        flock(fileno(fp), LOCK_UN);
        fclose(fp);

        printf("[LOGGER] %s | %s\n", timebuf, msg.mtext);
    }
}

/* ================================================================
 *  main() – Logger process entry point
 * ================================================================ */
int main(void)
{
    signal(SIGINT,  handle_signal);
    signal(SIGTERM, handle_signal);

    printf("===========================================\n");
    printf("   Mini Stock Exchange – IPC LOGGER v1.0  \n");
    printf("===========================================\n");

    logger_run();
    return 0;
}
