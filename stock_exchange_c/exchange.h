/*
 * exchange.h - Stock Exchange Core Header
 * OS Lab Mini Project: Mini Stock Exchange Simulator
 */

#ifndef EXCHANGE_H
#define EXCHANGE_H

#include <pthread.h>
#include "logger.h"   /* for LogMessage and MSG_QUEUE_KEY */

/* ========== Constants ========== */
#define NUM_STOCKS       3
#define MAX_ORDERS       200
#define MAX_HOLDINGS     10    /* max distinct stocks a trader can hold */
#define MAX_CLIENTS      20
#define CIRCUIT_BREAK_PCT 15.0 /* price swing % that triggers circuit breaker */

/* ========== Stock Names ========== */
extern const char *STOCK_NAMES[NUM_STOCKS];

/* ========== Stock Price Entry ========== */
typedef struct {
    char   name[16];
    double price;        /* current price */
    double prev_price;   /* price before last trade (for trend detection) */
    double open_price;   /* price at market open (for circuit breaker) */
} Stock;

/* ========== Order Types ========== */
typedef enum { ORDER_BUY, ORDER_SELL } OrderType;

/* ========== Order (Buy / Sell) Structure ========== */
typedef struct {
    int        order_id;
    OrderType  type;
    char       stock_name[16];
    int        qty;
    double     price;        /* limit price */
    char       trader[32];   /* username who placed the order */
    int        is_active;    /* 1 = pending, 0 = filled/cancelled */
} Order;

/* ========== Holding (per trader per stock) ========== */
typedef struct {
    char   stock_name[16];
    int    qty;
} Holding;

/* ========== Client Info (tracked by server) ========== */
typedef struct {
    int    fd;
    char   username[32];
    char   role[16];
    int    active;
    pthread_t tid;
    Holding holdings[MAX_HOLDINGS];
    int    holding_count;
} ClientInfo;

/* ========== Market State ========== */
extern Stock       g_stocks[NUM_STOCKS];
extern Order       g_buy_orders[MAX_ORDERS];
extern Order       g_sell_orders[MAX_ORDERS];
extern int         g_buy_count;
extern int         g_sell_count;
extern int         g_market_paused;     /* 0 = open, 1 = paused */
extern int         g_circuit_broken;    /* 1 = auto-paused by circuit breaker */
extern ClientInfo  g_clients[MAX_CLIENTS];
extern int         g_client_count;
extern int         g_order_id_counter;

/* ========== Synchronisation Primitives ========== */
extern pthread_mutex_t g_market_mutex;   /* protects order book & prices */
extern pthread_mutex_t g_clients_mutex;  /* protects g_clients[] */
extern pthread_mutex_t g_log_mutex;      /* protects log writes */

/* IPC types (MSG_QUEUE_KEY, LogMessage) are defined in logger.h */

/* ========== Function Prototypes ========== */

/* Initialise stocks with default prices */
void exchange_init(void);

/* Get stock index by name, returns -1 if not found */
int  exchange_get_stock_index(const char *name);

/* Place a buy order; returns order_id or -1 on error */
int  exchange_place_buy(const char *trader, const char *stock, int qty, double price, char *err_msg);

/* Place a sell order */
int  exchange_place_sell(const char *trader, const char *stock, int qty, double price, char *err_msg);

/* Try to match buy & sell orders; called after every new order */
void exchange_match_orders(void);

/* Return formatted price list into buf */
void exchange_get_prices(char *buf, int buf_size);

/* Return formatted portfolio for a trader into buf */
void exchange_get_portfolio(const char *trader, char *buf, int buf_size);

/* Return top trader (by wallet) into buf */
void exchange_top_trader(char *buf, int buf_size);

/* Broadcast a message to all connected clients */
void exchange_broadcast(const char *msg);

/* Broadcast to all except one fd */
void exchange_broadcast_except(const char *msg, int except_fd);

/* Trigger random market news */
void exchange_market_news(void);

#endif /* EXCHANGE_H */
