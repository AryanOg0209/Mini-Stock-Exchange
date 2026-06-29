/*
 * client.c – TCP Socket Client
 * OS Lab Mini Project: Mini Stock Exchange Simulator
 *
 * Features:
 *  - Connects to server via TCP
 *  - Two threads: one for sending commands, one for receiving server messages
 *  - Clean terminal UI
 *
 * Build: make client
 * Run:   ./client [server_ip] [port]
 *        Default: 127.0.0.1:9090
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <signal.h>
#include <errno.h>

#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/types.h>

#define DEFAULT_IP    "127.0.0.1"
#define DEFAULT_PORT  9090
#define BUF_SIZE      2048

/* ========== Global socket fd ========== */
static int  g_sock_fd  = -1;
static int  g_running  = 1;

/* ================================================================
 *  recv_thread()
 *  Runs concurrently – always listens for messages from the server
 *  and prints them to stdout as they arrive.
 *  This lets real-time broadcasts (trades, news, admin msgs) appear
 *  on screen without blocking the input loop.
 * ================================================================ */
static void *recv_thread(void *arg)
{
    (void)arg;
    char buf[BUF_SIZE];

    while (g_running) {
        int n = recv(g_sock_fd, buf, sizeof(buf) - 1, 0);
        if (n <= 0) {
            if (g_running) {
                printf("\n[CLIENT] Server disconnected.\n");
            }
            g_running = 0;
            break;
        }
        buf[n] = '\0';
        /* Print server message directly.
         * Re-print the prompt so user knows where to type. */
        printf("%s", buf);
        fflush(stdout);
    }
    return NULL;
}

/* ================================================================
 *  sigint_handler()
 *  Send /quit before closing on Ctrl-C.
 * ================================================================ */
static void sigint_handler(int sig)
{
    (void)sig;
    printf("\n[CLIENT] Disconnecting...\n");
    if (g_sock_fd >= 0) {
        send(g_sock_fd, "/quit\n", 6, MSG_NOSIGNAL);
        close(g_sock_fd);
    }
    exit(0);
}

/* ================================================================
 *  print_banner()
 *  Show a welcome banner before connecting.
 * ================================================================ */
static void print_banner(void)
{
    printf("\n");
    printf("  ╔══════════════════════════════════════════╗\n");
    printf("  ║   MINI STOCK EXCHANGE  –  OS LAB v1.0   ║\n");
    printf("  ║   Educational Trading Simulator           ║\n");
    printf("  ╚══════════════════════════════════════════╝\n");
    printf("\n");
}

/* ================================================================
 *  main()
 * ================================================================ */
int main(int argc, char *argv[])
{
    signal(SIGINT,  sigint_handler);
    signal(SIGPIPE, SIG_IGN);

    print_banner();

    /* Determine server address */
    const char *server_ip   = DEFAULT_IP;
    int         server_port = DEFAULT_PORT;

    if (argc >= 2) server_ip   = argv[1];
    if (argc >= 3) server_port = atoi(argv[2]);

    printf("  Connecting to %s:%d...\n\n", server_ip, server_port);

    /* Create socket */
    g_sock_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (g_sock_fd < 0) {
        perror("[CLIENT] socket");
        return EXIT_FAILURE;
    }

    /* Connect to server */
    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port   = htons(server_port);

    if (inet_pton(AF_INET, server_ip, &server_addr.sin_addr) <= 0) {
        fprintf(stderr, "[CLIENT] Invalid IP address: %s\n", server_ip);
        return EXIT_FAILURE;
    }

    if (connect(g_sock_fd,
                (struct sockaddr *)&server_addr,
                sizeof(server_addr)) < 0) {
        perror("[CLIENT] connect");
        fprintf(stderr, "       Is the server running?\n");
        return EXIT_FAILURE;
    }

    printf("  Connected!\n\n");

    /* Start receiver thread so server messages appear in real-time */
    pthread_t rtid;
    pthread_create(&rtid, NULL, recv_thread, NULL);
    pthread_detach(rtid);

    /* ---- Main send loop ---- */
    char line[BUF_SIZE];

    while (g_running) {
        /* Read a line from stdin */
        if (!fgets(line, sizeof(line), stdin)) {
            break;  /* EOF or error */
        }

        /* Ensure newline at end */
        int len = strlen(line);
        if (len == 0) continue;
        if (line[len-1] != '\n') {
            line[len]   = '\n';
            line[len+1] = '\0';
            len++;
        }

        /* Send to server */
        int sent = send(g_sock_fd, line, len, MSG_NOSIGNAL);
        if (sent <= 0) {
            printf("[CLIENT] Connection lost.\n");
            break;
        }

        /* Check local quit */
        char tmp[BUF_SIZE];
        strncpy(tmp, line, sizeof(tmp) - 1);
        tmp[strcspn(tmp, "\r\n")] = '\0';
        if (strcmp(tmp, "/quit") == 0 || strcmp(tmp, "/exit") == 0) {
            printf("[CLIENT] Disconnecting...\n");
            break;
        }

        /* Small sleep so recv_thread can print the response before
         * the next prompt would overwrite it. */
        usleep(100000);   /* 100ms */
    }

    g_running = 0;
    close(g_sock_fd);
    return 0;
}
