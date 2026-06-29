/*
 * server.c – TCP Socket Server
 * OS Lab Mini Project: Mini Stock Exchange Simulator
 *
 * OS Concepts Demonstrated:
 *  ✓ TCP Socket Programming (socket, bind, listen, accept)
 *  ✓ Concurrent client handling via pthreads
 *  ✓ Mutex synchronisation (g_market_mutex, g_clients_mutex, g_user_mutex)
 *  ✓ IPC via System V Message Queue to logger process
 *  ✓ Role-based access control (admin / trader / viewer)
 *  ✓ File locking in auth.c and logger.c
 *  ✓ Data consistency (wallet, holdings)
 *  ✓ Circuit breaker, market news (innovation features)
 *
 * Build: make server
 * Run:   ./server [port]   (default port 9090)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <errno.h>
#include <semaphore.h>  /* POSIX named semaphore */
#include <fcntl.h>       /* O_CREAT, O_EXCL for sem_open */

#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/ipc.h>
#include <sys/msg.h>

#include "auth.h"
#include "exchange.h"
#include "logger.h"

/* ========== Server Configuration ========== */
#define DEFAULT_PORT    9090
#define BACKLOG         10
#define BUF_SIZE        1024
#define NEWS_INTERVAL   30   /* seconds between random market news */
#define MAX_TRADERS     5    /* semaphore-style trader cap */

/* ========== Global server fd & running flag ========== */
static int g_server_fd  = -1;
static int g_running    = 1;
static int g_msqid      = -1;       /* IPC message queue id */

/* ── POSIX Named Semaphore ──────────────────────────────────────────
 * Limits concurrent traders to MAX_TRADERS.
 * Named semaphore used (sem_open) for macOS + Linux compatibility.
 * sem_trywait() = P() / acquire  →  non-blocking, returns EAGAIN if 0
 * sem_post()    = V() / release  →  increments the semaphore count
 * ──────────────────────────────────────────────────────────────── */
#define TRADER_SEM_NAME  "/stock_exchange_traders"
static sem_t *g_trader_sem = NULL;

/* ================================================================
 *  safe_send()
 *  Helper to send a string to a client socket.
 * ================================================================ */
static void safe_send(int fd, const char *msg)
{
    send(fd, msg, strlen(msg), MSG_NOSIGNAL);
}

/* ================================================================
 *  send_help()
 *  Send the command reference to the client.
 * ================================================================ */
static void send_help(int fd, const char *role)
{
    char buf[2048];
    int pos = 0;

    pos += snprintf(buf + pos, sizeof(buf) - pos,
        "\n================ HELP ================\n"
        " /prices              - View all stock prices\n"
        " /history             - View your command history\n"
        " /top                 - Show top trader (by wallet)\n"
        " /help                - Show this menu\n"
        " /quit                - Disconnect\n");

    if (strcmp(role, ROLE_TRADER) == 0 || strcmp(role, ROLE_ADMIN) == 0) {
        pos += snprintf(buf + pos, sizeof(buf) - pos,
            " /buy  STOCK QTY PRICE - Place a buy order\n"
            " /sell STOCK QTY PRICE - Place a sell order\n"
            " /portfolio            - View your wallet & holdings\n");
    }

    if (strcmp(role, ROLE_ADMIN) == 0) {
        pos += snprintf(buf + pos, sizeof(buf) - pos,
            " /pause                - Pause the market\n"
            " /resume               - Resume the market\n"
            " /users                - List active users\n"
            " /clearlogs            - Clear trades.txt\n"
            " /news                 - Trigger market news\n");
    }

    if (strcmp(role, ROLE_VIEWER) == 0) {
        pos += snprintf(buf + pos, sizeof(buf) - pos,
            " (Viewer mode: watch prices and trade feed only)\n");
    }

    snprintf(buf + pos, sizeof(buf) - pos,
             "======================================\n");

    safe_send(fd, buf);
}

/* ================================================================
 *  handle_buy()  /  handle_sell()
 *  Parse args, call exchange functions, send reply.
 * ================================================================ */
static void handle_buy(int fd, const char *username, const char *args)
{
    char stock[16];
    int qty;
    double price;

    if (sscanf(args, "%15s %d %lf", stock, &qty, &price) != 3) {
        safe_send(fd, "[ERROR] Usage: /buy STOCK QTY PRICE\n");
        return;
    }

    /* uppercase stock name */
    for (int i = 0; stock[i]; i++)
        if (stock[i] >= 'a' && stock[i] <= 'z') stock[i] -= 32;

    char err[256] = {0};
    int oid = exchange_place_buy(username, stock, qty, price, err);

    char reply[512];
    if (oid < 0) {
        snprintf(reply, sizeof(reply), "[BUY REJECTED] %s\n", err);
    } else {
        snprintf(reply, sizeof(reply),
                 "[BUY ORDER #%d] %s x%d @ %.2f  (pending match)\n",
                 oid, stock, qty, price);

        /* Log it */
        char log_msg[256];
        snprintf(log_msg, sizeof(log_msg),
                 "BUY ORDER: trader=%s stock=%s qty=%d price=%.2f order_id=%d",
                 username, stock, qty, price, oid);
        logger_send(log_msg);
    }
    safe_send(fd, reply);
}

static void handle_sell(int fd, const char *username, const char *args)
{
    char stock[16];
    int qty;
    double price;

    if (sscanf(args, "%15s %d %lf", stock, &qty, &price) != 3) {
        safe_send(fd, "[ERROR] Usage: /sell STOCK QTY PRICE\n");
        return;
    }

    for (int i = 0; stock[i]; i++)
        if (stock[i] >= 'a' && stock[i] <= 'z') stock[i] -= 32;

    char err[256] = {0};
    int oid = exchange_place_sell(username, stock, qty, price, err);

    char reply[512];
    if (oid < 0) {
        snprintf(reply, sizeof(reply), "[SELL REJECTED] %s\n", err);
    } else {
        snprintf(reply, sizeof(reply),
                 "[SELL ORDER #%d] %s x%d @ %.2f  (pending match)\n",
                 oid, stock, qty, price);

        char log_msg[256];
        snprintf(log_msg, sizeof(log_msg),
                 "SELL ORDER: trader=%s stock=%s qty=%d price=%.2f order_id=%d",
                 username, stock, qty, price, oid);
        logger_send(log_msg);
    }
    safe_send(fd, reply);
}

/* ================================================================
 *  handle_admin_cmd()
 *  Admin-only commands: /pause /resume /users /clearlogs /news
 * ================================================================ */
static void handle_admin_cmd(int fd, const char *cmd, const char *username)
{
    if (strcmp(cmd, "/pause") == 0) {
        pthread_mutex_lock(&g_market_mutex);
        g_market_paused = 1;
        pthread_mutex_unlock(&g_market_mutex);

        exchange_broadcast("\n[ADMIN] Market has been PAUSED by admin.\n");
        logger_send("ADMIN ACTION: Market paused");

    } else if (strcmp(cmd, "/resume") == 0) {
        pthread_mutex_lock(&g_market_mutex);
        g_market_paused  = 0;
        g_circuit_broken = 0;
        pthread_mutex_unlock(&g_market_mutex);

        exchange_broadcast("\n[ADMIN] Market has RESUMED.\n");
        logger_send("ADMIN ACTION: Market resumed");

    } else if (strcmp(cmd, "/users") == 0) {
        char buf[1024];
        auth_list_active(buf, sizeof(buf));
        safe_send(fd, buf);

    } else if (strcmp(cmd, "/clearlogs") == 0) {
        FILE *fp = fopen(TRADES_FILE, "w");
        if (fp) {
            fprintf(fp, "# trades.txt cleared by admin %s\n", username);
            fclose(fp);
            safe_send(fd, "[ADMIN] trades.txt cleared.\n");
            logger_send("ADMIN ACTION: Logs cleared");
        } else {
            safe_send(fd, "[ERROR] Could not clear logs.\n");
        }

    } else if (strcmp(cmd, "/news") == 0) {
        exchange_market_news();
        safe_send(fd, "[ADMIN] Market news dispatched.\n");

    } else {
        safe_send(fd, "[ERROR] Unknown admin command. Use /help.\n");
    }
}

/* ================================================================
 *  process_command()
 *  Parse and dispatch a command string from a client.
 * ================================================================ */
static void process_command(int fd, const char *username,
                             const char *role, const char *line)
{
    /* strip trailing newline */
    char cmd_buf[BUF_SIZE];
    strncpy(cmd_buf, line, sizeof(cmd_buf) - 1);
    cmd_buf[sizeof(cmd_buf) - 1] = '\0';
    int len = strlen(cmd_buf);
    while (len > 0 && (cmd_buf[len-1] == '\n' || cmd_buf[len-1] == '\r'))
        cmd_buf[--len] = '\0';

    if (strlen(cmd_buf) == 0) return;

    /* Split into command and arguments */
    char *space = strchr(cmd_buf, ' ');
    char cmd[32] = {0};
    char args[BUF_SIZE] = {0};

    if (space) {
        int cmdlen = (int)(space - cmd_buf);
        if (cmdlen >= (int)sizeof(cmd)) cmdlen = sizeof(cmd) - 1;
        strncpy(cmd, cmd_buf, cmdlen);
        strncpy(args, space + 1, sizeof(args) - 1);
    } else {
        strncpy(cmd, cmd_buf, sizeof(cmd) - 1);
    }

    /* ---- Common commands (all roles) ---- */
    if (strcmp(cmd, "/prices") == 0) {
        char buf[1024];
        exchange_get_prices(buf, sizeof(buf));
        safe_send(fd, buf);

    } else if (strcmp(cmd, "/help") == 0) {
        send_help(fd, role);

    } else if (strcmp(cmd, "/top") == 0) {
        char buf[256];
        exchange_top_trader(buf, sizeof(buf));
        safe_send(fd, buf);

    } else if (strcmp(cmd, "/quit") == 0 || strcmp(cmd, "/exit") == 0) {
        safe_send(fd, "Goodbye!\n");
        /* handled in caller by returning -1 */

    /* ---- Trader commands ---- */
    } else if (strcmp(cmd, "/buy") == 0) {
        if (strcmp(role, ROLE_VIEWER) == 0) {
            safe_send(fd, "[ERROR] Viewers cannot trade.\n");
        } else {
            handle_buy(fd, username, args);
        }

    } else if (strcmp(cmd, "/sell") == 0) {
        if (strcmp(role, ROLE_VIEWER) == 0) {
            safe_send(fd, "[ERROR] Viewers cannot trade.\n");
        } else {
            handle_sell(fd, username, args);
        }

    } else if (strcmp(cmd, "/portfolio") == 0) {
        if (strcmp(role, ROLE_VIEWER) == 0) {
            safe_send(fd, "[ERROR] Viewers do not have a portfolio.\n");
        } else {
            char buf[1024];
            exchange_get_portfolio(username, buf, sizeof(buf));
            safe_send(fd, buf);
        }

    /* ---- Admin-only commands ---- */
    } else if (strcmp(cmd, "/pause")     == 0 ||
               strcmp(cmd, "/resume")    == 0 ||
               strcmp(cmd, "/users")     == 0 ||
               strcmp(cmd, "/clearlogs") == 0 ||
               strcmp(cmd, "/news")      == 0) {
        if (strcmp(role, ROLE_ADMIN) != 0) {
            safe_send(fd, "[ERROR] Permission denied. Admin only.\n");
        } else {
            handle_admin_cmd(fd, cmd, username);
        }

    } else {
        char err[128];
        snprintf(err, sizeof(err),
                 "[ERROR] Unknown command '%s'. Type /help.\n", cmd);
        safe_send(fd, err);
    }
}

/* ================================================================
 *  client_thread()
 *  Entry point for each connected client thread.
 *  Handles: login, command loop, logout on disconnect.
 * ================================================================ */
typedef struct {
    int fd;
    struct sockaddr_in addr;
} ThreadArg;

static void *client_thread(void *arg)
{
    ThreadArg *ta = (ThreadArg *)arg;
    int fd = ta->fd;
    char ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &ta->addr.sin_addr, ip, sizeof(ip));
    free(ta);

    printf("[SERVER] New connection from %s\n", ip);

    char buf[BUF_SIZE];
    char username[MAX_USERNAME] = {0};
    char role[MAX_ROLE]         = {0};
    int  client_idx             = -1;

    /* ---- Login Handshake ---- */
    safe_send(fd,
        "\n"
        "==========================================\n"
        "  MINI STOCK EXCHANGE - OS LAB PROJECT   \n"
        "==========================================\n"
        "Username: ");

    /* Receive username */
    int n = recv(fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0) { close(fd); return NULL; }
    buf[n] = '\0';
    buf[strcspn(buf, "\r\n")] = '\0';
    strncpy(username, buf, sizeof(username) - 1);

    safe_send(fd, "Password: ");

    /* Receive password */
    n = recv(fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0) { close(fd); return NULL; }
    buf[n] = '\0';
    buf[strcspn(buf, "\r\n")] = '\0';

    /* Authenticate */
    User *user = auth_login(username, buf);
    if (!user) {
        safe_send(fd,
            "[AUTH] Login failed: invalid credentials or already logged in.\n"
            "Goodbye.\n");
        printf("[SERVER] Login FAILED for '%s' from %s\n", username, ip);
        close(fd);
        return NULL;
    }

    strncpy(role, user->role, sizeof(role) - 1);

    /* ── POSIX Semaphore: acquire one trader slot (P operation) ──
     * sem_trywait() decrements the semaphore if value > 0.
     * If value == 0 (MAX_TRADERS already connected), returns -1
     * with errno = EAGAIN — we reject the connection immediately.
     * This is a real counting semaphore, not a mutex simulation.
     * ─────────────────────────────────────────────────────────── */
    if (strcmp(role, ROLE_TRADER) == 0) {
        if (g_trader_sem && sem_trywait(g_trader_sem) < 0) {
            /* EAGAIN = semaphore is 0 = no slots left */
            safe_send(fd,
                "[SERVER] Max traders reached (semaphore full).\n"
                "Goodbye.\n");
            printf("[SERVER] Trader '%s' rejected — semaphore at 0.\n", username);
            auth_logout(username);
            close(fd);
            return NULL;
        }
        printf("[SERVER] Semaphore acquired for trader '%s'.\n", username);
    }

    /* Register client in g_clients[] */
    pthread_mutex_lock(&g_clients_mutex);
    client_idx = g_client_count;
    g_clients[client_idx].fd           = fd;
    g_clients[client_idx].active       = 1;
    g_clients[client_idx].holding_count = 0;
    strncpy(g_clients[client_idx].username, username, sizeof(g_clients[0].username) - 1);
    strncpy(g_clients[client_idx].role,     role,     sizeof(g_clients[0].role) - 1);
    g_clients[client_idx].tid          = pthread_self();

    /* ── Demo seed: give bob & carol 20 starter shares of each stock ──
     * So they can place SELL orders immediately during the demo.
     */
    if (strcmp(username, "bob") == 0 || strcmp(username, "carol") == 0) {
        const char *demo_stocks[] = { "TECHCORP", "FOODCO", "AUTOX" };
        int ns = (int)(sizeof(demo_stocks) / sizeof(demo_stocks[0]));
        for (int ds = 0; ds < ns && g_clients[client_idx].holding_count < MAX_HOLDINGS; ds++) {
            strncpy(g_clients[client_idx].holdings[g_clients[client_idx].holding_count].stock_name,
                    demo_stocks[ds],
                    sizeof(g_clients[0].holdings[0].stock_name) - 1);
            g_clients[client_idx].holdings[g_clients[client_idx].holding_count].qty = 20;
            g_clients[client_idx].holding_count++;
        }
        printf("[SERVER] Demo: seeded 20 shares x3 stocks for '%s'\n", username);
    }

    g_client_count++;
    pthread_mutex_unlock(&g_clients_mutex);

    /* Welcome message */
    char welcome[512];
    snprintf(welcome, sizeof(welcome),
             "\n[AUTH] Welcome, %s! Role: %s | Wallet: $%.2f\n"
             "Type /help for commands.\n\n",
             username, role, user->wallet);
    safe_send(fd, welcome);

    char log_msg[128];
    snprintf(log_msg, sizeof(log_msg),
             "LOGIN: user=%s role=%s ip=%s", username, role, ip);
    logger_send(log_msg);

    /* Announce to others */
    char announce[128];
    snprintf(announce, sizeof(announce),
             "[SERVER] %s (%s) has joined the exchange.\n", username, role);
    exchange_broadcast_except(announce, fd);

    printf("[SERVER] '%s' [%s] logged in from %s\n", username, role, ip);

    /* ---- Main Command Loop ---- */
    while (g_running) {
        safe_send(fd, "> ");

        n = recv(fd, buf, sizeof(buf) - 1, 0);
        if (n <= 0) break;   /* client disconnected */

        buf[n] = '\0';

        /* Check for quit */
        char tmp[BUF_SIZE];
        strncpy(tmp, buf, sizeof(tmp) - 1);
        tmp[strcspn(tmp, "\r\n")] = '\0';
        if (strcmp(tmp, "/quit") == 0 || strcmp(tmp, "/exit") == 0) {
            safe_send(fd, "Goodbye!\n");
            break;
        }

        process_command(fd, username, role, buf);
    }

    /* ---- Cleanup on disconnect ---- */
    printf("[SERVER] '%s' disconnected.\n", username);

    snprintf(log_msg, sizeof(log_msg), "LOGOUT: user=%s", username);
    logger_send(log_msg);

    snprintf(announce, sizeof(announce),
             "[SERVER] %s has left the exchange.\n", username);
    exchange_broadcast_except(announce, fd);

    /* Deregister from clients list */
    pthread_mutex_lock(&g_clients_mutex);
    if (client_idx >= 0)
        g_clients[client_idx].active = 0;
    pthread_mutex_unlock(&g_clients_mutex);

    /* ── POSIX Semaphore: release trader slot (V operation) ──
     * sem_post() increments the semaphore, unblocking any thread
     * waiting in sem_wait() (or allowing the next sem_trywait()).
     * ──────────────────────────────────────────────────────── */
    if (strcmp(role, ROLE_TRADER) == 0 && g_trader_sem) {
        sem_post(g_trader_sem);
        printf("[SERVER] Semaphore released for trader '%s'.\n", username);
    }

    auth_logout(username);
    auth_save_users();
    close(fd);
    return NULL;
}

/* ================================================================
 *  news_thread()
 *  Periodically broadcasts random market news.
 * ================================================================ */
static void *news_thread(void *arg)
{
    (void)arg;
    while (g_running) {
        sleep(NEWS_INTERVAL);
        if (g_running)
            exchange_market_news();
    }
    return NULL;
}

/* ================================================================
 *  sigint_handler()
 *  Graceful shutdown on Ctrl-C.
 * ================================================================ */
static void sigint_handler(int sig)
{
    (void)sig;
    printf("\n[SERVER] Shutting down...\n");
    g_running = 0;

    /* Notify logger to stop */
    if (g_msqid >= 0)
        logger_flush(g_msqid);

    if (g_server_fd >= 0) close(g_server_fd);
    auth_save_users();

    /* Clean up POSIX named semaphore */
    if (g_trader_sem) {
        sem_close(g_trader_sem);       /* close this process's handle */
        sem_unlink(TRADER_SEM_NAME);   /* remove from OS semaphore namespace */
        printf("[SERVER] POSIX semaphore '%s' removed.\n", TRADER_SEM_NAME);
    }

    exit(0);
}

/* ================================================================
 *  main()
 * ================================================================ */
int main(int argc, char *argv[])
{
    int port = DEFAULT_PORT;
    if (argc >= 2) port = atoi(argv[1]);

    signal(SIGINT,  sigint_handler);
    signal(SIGTERM, sigint_handler);
    signal(SIGPIPE, SIG_IGN);  /* ignore broken pipe on client disconnect */

    printf("===========================================\n");
    printf("  Mini Stock Exchange – SERVER v1.0        \n");
    printf("===========================================\n");

    /* Load users */
    if (auth_load_users() < 0) {
        fprintf(stderr, "[SERVER] FATAL: Could not load users.txt\n");
        return EXIT_FAILURE;
    }

    /* Connect to IPC message queue (logger must be running) */
    g_msqid = msgget((key_t)MSG_QUEUE_KEY, 0666);
    if (g_msqid < 0) {
        printf("[SERVER] WARNING: Logger not running. Log messages will be dropped.\n");
    } else {
        printf("[SERVER] Connected to IPC message queue (id=%d).\n", g_msqid);
    }

    /* Initialise exchange */
    exchange_init();

    /* ── Create POSIX Named Semaphore ────────────────────────────────
     * sem_open() creates a named semaphore visible in the OS namespace
     * (on Linux: /dev/shm/sem.stock_exchange_traders)
     * Initial value = MAX_TRADERS (5 slots available).
     * sem_unlink first to remove any leftover from a previous crash.
     * ─────────────────────────────────────────────────────────────── */
    sem_unlink(TRADER_SEM_NAME);  /* remove stale semaphore if exists */
    g_trader_sem = sem_open(TRADER_SEM_NAME, O_CREAT | O_EXCL, 0666, MAX_TRADERS);
    if (g_trader_sem == SEM_FAILED) {
        perror("[SERVER] sem_open failed");
        fprintf(stderr, "[SERVER] WARNING: Trader semaphore unavailable.\n");
        g_trader_sem = NULL;
    } else {
        printf("[SERVER] POSIX semaphore created: '%s' (capacity=%d)\n",
               TRADER_SEM_NAME, MAX_TRADERS);
    }

    /* Create TCP socket */
    g_server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (g_server_fd < 0) { perror("socket"); return EXIT_FAILURE; }

    /* Allow port reuse (avoids "Address already in use" during testing) */
    int opt = 1;
    setsockopt(g_server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    /* Bind to port */
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port        = htons(port);

    if (bind(g_server_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind"); return EXIT_FAILURE;
    }

    if (listen(g_server_fd, BACKLOG) < 0) {
        perror("listen"); return EXIT_FAILURE;
    }

    printf("[SERVER] Listening on port %d\n", port);
    printf("[SERVER] Waiting for clients... (Ctrl-C to stop)\n\n");

    /* Start news broadcast thread */
    pthread_t news_tid;
    pthread_create(&news_tid, NULL, news_thread, NULL);
    pthread_detach(news_tid);

    /* ---- Accept loop ---- */
    while (g_running) {
        struct sockaddr_in client_addr;
        socklen_t addr_len = sizeof(client_addr);

        int client_fd = accept(g_server_fd,
                               (struct sockaddr *)&client_addr,
                               &addr_len);
        if (client_fd < 0) {
            if (g_running) perror("accept");
            continue;
        }

        /* Guard max clients */
        pthread_mutex_lock(&g_clients_mutex);
        int count = g_client_count;
        pthread_mutex_unlock(&g_clients_mutex);

        if (count >= MAX_CLIENTS) {
            const char *msg = "[SERVER] Server full. Try later.\n";
            send(client_fd, msg, strlen(msg), MSG_NOSIGNAL);
            close(client_fd);
            continue;
        }

        /* Spawn a thread per client */
        ThreadArg *ta = malloc(sizeof(ThreadArg));
        ta->fd   = client_fd;
        ta->addr = client_addr;

        pthread_t tid;
        pthread_create(&tid, NULL, client_thread, ta);
        pthread_detach(tid);  /* let the thread clean itself up */
    }

    close(g_server_fd);
    return 0;
}
