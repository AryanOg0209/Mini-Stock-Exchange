/*
 * exchange.c – Core Stock Exchange Logic
 * OS Lab Mini Project: Mini Stock Exchange Simulator
 *
 * Covers:
 *  - Stock initialisation
 *  - Order placement (buy / sell) with wallet & holdings checks
 *  - Order matching engine (price-time priority, simple)
 *  - Circuit breaker (auto-pause if price swings > 15%)
 *  - Market news generator
 *  - Portfolio / price display helpers
 *  - Broadcast to all connected clients
 */

#include "exchange.h"
#include "auth.h"
#include "logger.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sys/socket.h>

/* ================================================================
 *  Global Definitions
 * ================================================================ */
const char *STOCK_NAMES[NUM_STOCKS] = { "TECHCORP", "FOODCO", "AUTOX" };

Stock       g_stocks[NUM_STOCKS];
Order       g_buy_orders[MAX_ORDERS];
Order       g_sell_orders[MAX_ORDERS];
int         g_buy_count        = 0;
int         g_sell_count       = 0;
int         g_market_paused    = 0;
int         g_circuit_broken   = 0;
ClientInfo  g_clients[MAX_CLIENTS];
int         g_client_count     = 0;
int         g_order_id_counter = 1;

pthread_mutex_t g_market_mutex  = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t g_clients_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t g_log_mutex     = PTHREAD_MUTEX_INITIALIZER;

/* ================================================================
 *  exchange_init()
 *  Set default stock prices and reset order books.
 * ================================================================ */
void exchange_init(void)
{
    double defaults[NUM_STOCKS] = { 100.0, 80.0, 120.0 };

    for (int i = 0; i < NUM_STOCKS; i++) {
        strncpy(g_stocks[i].name, STOCK_NAMES[i], sizeof(g_stocks[i].name) - 1);
        g_stocks[i].price      = defaults[i];
        g_stocks[i].prev_price = defaults[i];
        g_stocks[i].open_price = defaults[i];
    }

    g_buy_count  = 0;
    g_sell_count = 0;

    srand((unsigned)time(NULL));

    /* ── Demo seed: give bob & carol 20 shares of every stock ──
     * This lets them place sell orders immediately for the demo.
     * (Holdings are in-memory per ClientInfo; seeded at login below.)
     */
    printf("[EXCHANGE] Market initialised with %d stocks.\n", NUM_STOCKS);
    printf("[EXCHANGE] Demo mode: bob & carol start with 20 shares each stock.\n");
}

/* ================================================================
 *  exchange_get_stock_index()
 *  Returns index 0..NUM_STOCKS-1 or -1 if unknown.
 * ================================================================ */
int exchange_get_stock_index(const char *name)
{
    for (int i = 0; i < NUM_STOCKS; i++) {
        if (strcmp(g_stocks[i].name, name) == 0)
            return i;
    }
    return -1;
}

/* ================================================================
 *  get_holding_qty()
 *  Return how many shares of stock_name the client holds.
 * ================================================================ */
static int get_holding_qty(ClientInfo *ci, const char *stock_name)
{
    for (int i = 0; i < ci->holding_count; i++) {
        if (strcmp(ci->holdings[i].stock_name, stock_name) == 0)
            return ci->holdings[i].qty;
    }
    return 0;
}

/* ================================================================
 *  update_holding()
 *  Add/remove qty from a client's holding. Negative delta = sell.
 *  Returns 0 on success, -1 on insufficient shares.
 * ================================================================ */
static int update_holding(ClientInfo *ci, const char *stock_name, int delta)
{
    /* Look for existing holding */
    for (int i = 0; i < ci->holding_count; i++) {
        if (strcmp(ci->holdings[i].stock_name, stock_name) == 0) {
            int new_qty = ci->holdings[i].qty + delta;
            if (new_qty < 0) return -1;  /* can't sell more than owned */
            ci->holdings[i].qty = new_qty;
            return 0;
        }
    }

    /* New holding (only for buy) */
    if (delta < 0) return -1;  /* selling a stock not owned */

    if (ci->holding_count >= MAX_HOLDINGS) return -1;

    strncpy(ci->holdings[ci->holding_count].stock_name, stock_name,
            sizeof(ci->holdings[0].stock_name) - 1);
    ci->holdings[ci->holding_count].qty = delta;
    ci->holding_count++;
    return 0;
}

/* ================================================================
 *  get_client_by_name()
 *  Find ClientInfo* by username (must hold g_clients_mutex).
 * ================================================================ */
static ClientInfo *get_client_by_name(const char *username)
{
    for (int i = 0; i < g_client_count; i++) {
        if (g_clients[i].active &&
            strcmp(g_clients[i].username, username) == 0)
            return &g_clients[i];
    }
    return NULL;
}

/* ================================================================
 *  exchange_place_buy()
 *  Validate and enqueue a buy order.
 *  err_msg (size 256) is filled on error.
 *  Returns order_id >= 0 on success, -1 on failure.
 * ================================================================ */
int exchange_place_buy(const char *trader, const char *stock,
                        int qty, double price, char *err_msg)
{
    pthread_mutex_lock(&g_market_mutex);

    /* Market state checks */
    if (g_market_paused) {
        snprintf(err_msg, 256, "Market is currently PAUSED. Try again later.");
        pthread_mutex_unlock(&g_market_mutex);
        return -1;
    }
    if (qty <= 0 || price <= 0) {
        snprintf(err_msg, 256, "Invalid quantity or price.");
        pthread_mutex_unlock(&g_market_mutex);
        return -1;
    }
    if (exchange_get_stock_index(stock) < 0) {
        snprintf(err_msg, 256, "Unknown stock '%s'. Try TECHCORP, FOODCO or AUTOX.", stock);
        pthread_mutex_unlock(&g_market_mutex);
        return -1;
    }
    if (g_buy_count >= MAX_ORDERS) {
        snprintf(err_msg, 256, "Order book full. Try again.");
        pthread_mutex_unlock(&g_market_mutex);
        return -1;
    }

    /* Wallet check (DATA CONSISTENCY) */
    double cost = qty * price;
    pthread_mutex_lock(&g_user_mutex);
    User *u = auth_get_user(trader);
    if (!u || u->wallet < cost) {
        pthread_mutex_unlock(&g_user_mutex);
        snprintf(err_msg, 256,
                 "Insufficient balance. Need %.2f, have %.2f",
                 cost, u ? u->wallet : 0.0);
        pthread_mutex_unlock(&g_market_mutex);
        return -1;
    }
    /* Reserve funds immediately (atomic update) */
    u->wallet -= cost;
    pthread_mutex_unlock(&g_user_mutex);

    /* Enqueue the buy order */
    Order *o = &g_buy_orders[g_buy_count++];
    o->order_id = g_order_id_counter++;
    o->type     = ORDER_BUY;
    strncpy(o->stock_name, stock, sizeof(o->stock_name) - 1);
    o->qty      = qty;
    o->price    = price;
    strncpy(o->trader, trader, sizeof(o->trader) - 1);
    o->is_active = 1;

    int oid = o->order_id;
    pthread_mutex_unlock(&g_market_mutex);

    /* Try to match immediately */
    exchange_match_orders();
    return oid;
}

/* ================================================================
 *  exchange_place_sell()
 *  Validate and enqueue a sell order.
 * ================================================================ */
int exchange_place_sell(const char *trader, const char *stock,
                         int qty, double price, char *err_msg)
{
    pthread_mutex_lock(&g_market_mutex);

    if (g_market_paused) {
        snprintf(err_msg, 256, "Market is currently PAUSED.");
        pthread_mutex_unlock(&g_market_mutex);
        return -1;
    }
    if (qty <= 0 || price <= 0) {
        snprintf(err_msg, 256, "Invalid quantity or price.");
        pthread_mutex_unlock(&g_market_mutex);
        return -1;
    }
    if (exchange_get_stock_index(stock) < 0) {
        snprintf(err_msg, 256, "Unknown stock '%s'.", stock);
        pthread_mutex_unlock(&g_market_mutex);
        return -1;
    }
    if (g_sell_count >= MAX_ORDERS) {
        snprintf(err_msg, 256, "Order book full.");
        pthread_mutex_unlock(&g_market_mutex);
        return -1;
    }

    /* Holdings check (DATA CONSISTENCY) */
    pthread_mutex_lock(&g_clients_mutex);
    ClientInfo *ci = get_client_by_name(trader);
    if (!ci) {
        pthread_mutex_unlock(&g_clients_mutex);
        snprintf(err_msg, 256, "Session error. Please reconnect.");
        pthread_mutex_unlock(&g_market_mutex);
        return -1;
    }
    int owned = get_holding_qty(ci, stock);
    if (owned < qty) {
        pthread_mutex_unlock(&g_clients_mutex);
        snprintf(err_msg, 256,
                 "Insufficient shares. You own %d of %s.", owned, stock);
        pthread_mutex_unlock(&g_market_mutex);
        return -1;
    }
    /* Reserve shares (atomic update) */
    update_holding(ci, stock, -qty);
    pthread_mutex_unlock(&g_clients_mutex);

    /* Enqueue sell order */
    Order *o = &g_sell_orders[g_sell_count++];
    o->order_id = g_order_id_counter++;
    o->type     = ORDER_SELL;
    strncpy(o->stock_name, stock, sizeof(o->stock_name) - 1);
    o->qty      = qty;
    o->price    = price;
    strncpy(o->trader, trader, sizeof(o->trader) - 1);
    o->is_active = 1;

    int oid = o->order_id;
    pthread_mutex_unlock(&g_market_mutex);

    exchange_match_orders();
    return oid;
}

/* ================================================================
 *  check_circuit_breaker()
 *  If |change| > CIRCUIT_BREAK_PCT, pause the market automatically.
 *  Must be called while holding g_market_mutex.
 * ================================================================ */
static void check_circuit_breaker(int stock_idx)
{
    double open  = g_stocks[stock_idx].open_price;
    double curr  = g_stocks[stock_idx].price;
    if (open == 0) return;

    double change_pct = ((curr - open) / open) * 100.0;
    if (change_pct < 0) change_pct = -change_pct;

    if (change_pct >= CIRCUIT_BREAK_PCT && !g_circuit_broken) {
        g_circuit_broken = 1;
        g_market_paused  = 1;

        char msg[256];
        snprintf(msg, sizeof(msg),
                 "\n[!] CIRCUIT BREAKER: %s moved %.1f%% from open price!"
                 " Market AUTO-PAUSED. Admin must /resume.\n",
                 g_stocks[stock_idx].name, change_pct);

        exchange_broadcast(msg);
        logger_send(msg);
        printf("%s", msg);
    }
}

/* ================================================================
 *  compact_orders()
 *  Remove filled orders from the array (shift left).
 * ================================================================ */
static void compact_orders(Order *arr, int *count)
{
    int w = 0;
    for (int r = 0; r < *count; r++) {
        if (arr[r].is_active)
            arr[w++] = arr[r];
    }
    *count = w;
}

/* ================================================================
 *  exchange_match_orders()
 *  Simple price-priority matching engine.
 *  A trade executes if buyer_price >= seller_price and same stock.
 *  Trade price = seller's asking price.
 * ================================================================ */
void exchange_match_orders(void)
{
    pthread_mutex_lock(&g_market_mutex);

    if (g_market_paused) {
        pthread_mutex_unlock(&g_market_mutex);
        return;
    }

    int matched = 1;
    while (matched) {
        matched = 0;

        for (int bi = 0; bi < g_buy_count; bi++) {
            Order *buy = &g_buy_orders[bi];
            if (!buy->is_active) continue;

            for (int si = 0; si < g_sell_count; si++) {
                Order *sell = &g_sell_orders[si];
                if (!sell->is_active) continue;

                /* Check: same stock, price compatible */
                if (strcmp(buy->stock_name, sell->stock_name) != 0) continue;
                if (buy->price < sell->price)                        continue;

                /* --- TRADE EXECUTES --- */
                int    trade_qty   = (buy->qty < sell->qty) ? buy->qty : sell->qty;
                double trade_price = sell->price;  /* seller sets trade price */
                double trade_cost  = trade_qty * trade_price;

                /* Update stock price & trend */
                int idx = exchange_get_stock_index(buy->stock_name);
                if (idx >= 0) {
                    g_stocks[idx].prev_price = g_stocks[idx].price;
                    g_stocks[idx].price      = trade_price;
                }

                /* Update buyer wallet: refund difference (since we reserved at buy->price) */
                double paid    = trade_qty * buy->price;
                double refund  = paid - trade_cost;

                pthread_mutex_lock(&g_user_mutex);
                User *buyer  = auth_get_user(buy->trader);
                User *seller = auth_get_user(sell->trader);

                if (buyer)  buyer->wallet  += refund;    /* refund overpayment */
                if (seller) seller->wallet += trade_cost; /* credit seller */
                pthread_mutex_unlock(&g_user_mutex);

                /* Credit buyer's holdings */
                pthread_mutex_lock(&g_clients_mutex);
                ClientInfo *buyer_ci = get_client_by_name(buy->trader);
                if (buyer_ci)
                    update_holding(buyer_ci, buy->stock_name, trade_qty);
                pthread_mutex_unlock(&g_clients_mutex);

                /* Reduce order quantities */
                buy->qty  -= trade_qty;
                sell->qty -= trade_qty;
                if (buy->qty  == 0) buy->is_active  = 0;
                if (sell->qty == 0) sell->is_active = 0;

                /* Circuit breaker check */
                if (idx >= 0)
                    check_circuit_breaker(idx);

                /* Build notification + log */
                char note[512];
                snprintf(note, sizeof(note),
                         "\n[TRADE] %s <-> %s | %s x%d @ %.2f"
                         " | Buyer wallet: %.2f | Seller wallet: %.2f\n",
                         buy->trader, sell->trader,
                         buy->stock_name, trade_qty, trade_price,
                         buyer  ? buyer->wallet  : 0.0,
                         seller ? seller->wallet : 0.0);

                pthread_mutex_unlock(&g_market_mutex);

                exchange_broadcast(note);
                logger_send(note + 1); /* skip leading \n for log */
                auth_save_users();     /* persist wallet changes */

                pthread_mutex_lock(&g_market_mutex);
                matched = 1;
                break;  /* restart scan after a match */
            }
            if (matched) break;
        }
    }

    /* Remove filled orders */
    compact_orders(g_buy_orders,  &g_buy_count);
    compact_orders(g_sell_orders, &g_sell_count);

    pthread_mutex_unlock(&g_market_mutex);
}

/* ================================================================
 *  exchange_get_prices()
 *  Format all stock prices with trend arrow into buf.
 * ================================================================ */
void exchange_get_prices(char *buf, int buf_size)
{
    pthread_mutex_lock(&g_market_mutex);

    int pos = 0;
    pos += snprintf(buf + pos, buf_size - pos,
                    "\n=== Live Market Prices ===\n");

    if (g_market_paused)
        pos += snprintf(buf + pos, buf_size - pos,
                        "  [MARKET PAUSED]\n");

    for (int i = 0; i < NUM_STOCKS; i++) {
        const char *trend = "";
        if      (g_stocks[i].price > g_stocks[i].prev_price) trend = " ↑";
        else if (g_stocks[i].price < g_stocks[i].prev_price) trend = " ↓";
        else                                                   trend = " –";

        double change_pct = 0.0;
        if (g_stocks[i].open_price > 0)
            change_pct = ((g_stocks[i].price - g_stocks[i].open_price)
                          / g_stocks[i].open_price) * 100.0;

        pos += snprintf(buf + pos, buf_size - pos,
                        "  %-10s  $%7.2f  %s  (%+.1f%% from open)\n",
                        g_stocks[i].name,
                        g_stocks[i].price,
                        trend,
                        change_pct);
    }
    pos += snprintf(buf + pos, buf_size - pos,
                    "==========================\n");

    pthread_mutex_unlock(&g_market_mutex);
}

/* ================================================================
 *  exchange_get_portfolio()
 *  Show a trader's wallet and holdings.
 * ================================================================ */
void exchange_get_portfolio(const char *trader, char *buf, int buf_size)
{
    int pos = 0;

    pthread_mutex_lock(&g_user_mutex);
    User *u = auth_get_user(trader);
    double wallet = u ? u->wallet : 0.0;
    pthread_mutex_unlock(&g_user_mutex);

    pos += snprintf(buf + pos, buf_size - pos,
                    "\n=== Portfolio: %s ===\n", trader);
    pos += snprintf(buf + pos, buf_size - pos,
                    "  Wallet Balance: $%.2f\n", wallet);
    pos += snprintf(buf + pos, buf_size - pos,
                    "  Holdings:\n");

    pthread_mutex_lock(&g_clients_mutex);
    ClientInfo *ci = get_client_by_name(trader);
    if (ci && ci->holding_count > 0) {
        for (int i = 0; i < ci->holding_count; i++) {
            if (ci->holdings[i].qty > 0) {
                pos += snprintf(buf + pos, buf_size - pos,
                                "    %-10s : %d shares\n",
                                ci->holdings[i].stock_name,
                                ci->holdings[i].qty);
            }
        }
    } else {
        pos += snprintf(buf + pos, buf_size - pos,
                        "    (no holdings)\n");
    }
    pthread_mutex_unlock(&g_clients_mutex);

    snprintf(buf + pos, buf_size - pos,
             "=========================\n");
}

/* ================================================================
 *  exchange_top_trader()
 *  Find and format the trader with the highest wallet.
 * ================================================================ */
void exchange_top_trader(char *buf, int buf_size)
{
    pthread_mutex_lock(&g_user_mutex);

    double best_wallet = -1.0;
    const char *best_name = "(none)";

    for (int i = 0; i < g_user_count; i++) {
        if (strcmp(g_users[i].role, ROLE_TRADER) == 0 &&
            g_users[i].wallet > best_wallet) {
            best_wallet = g_users[i].wallet;
            best_name   = g_users[i].username;
        }
    }

    snprintf(buf, buf_size,
             "\n[TOP TRADER] %s with $%.2f\n", best_name, best_wallet);

    pthread_mutex_unlock(&g_user_mutex);
}

/* ================================================================
 *  exchange_broadcast()
 *  Send msg to ALL connected clients.
 * ================================================================ */
void exchange_broadcast(const char *msg)
{
    pthread_mutex_lock(&g_clients_mutex);
    for (int i = 0; i < g_client_count; i++) {
        if (g_clients[i].active) {
            send(g_clients[i].fd, msg, strlen(msg), MSG_NOSIGNAL);
        }
    }
    pthread_mutex_unlock(&g_clients_mutex);
}

/* ================================================================
 *  exchange_broadcast_except()
 *  Broadcast to all except one fd (avoid echoing back to sender).
 * ================================================================ */
void exchange_broadcast_except(const char *msg, int except_fd)
{
    pthread_mutex_lock(&g_clients_mutex);
    for (int i = 0; i < g_client_count; i++) {
        if (g_clients[i].active && g_clients[i].fd != except_fd) {
            send(g_clients[i].fd, msg, strlen(msg), MSG_NOSIGNAL);
        }
    }
    pthread_mutex_unlock(&g_clients_mutex);
}

/* ================================================================
 *  exchange_market_news()
 *  Broadcast a random "market news" message to all clients.
 * ================================================================ */
void exchange_market_news(void)
{
    const char *news[] = {
        "[NEWS] TECHCORP launches next-gen AI chip! Shares surging.",
        "[NEWS] FOODCO reports bumper harvest season. Analysts bullish.",
        "[NEWS] AUTOX unveils new electric vehicle lineup.",
        "[NEWS] TECHCORP faces regulatory scrutiny over data practices.",
        "[NEWS] FOODCO expands to 15 new markets this quarter.",
        "[NEWS] AUTOX recalls 10,000 units — investors cautious.",
        "[NEWS] Global interest rates hold steady — markets stable.",
        "[NEWS] TECHCORP CEO steps down. Interim CEO appointed.",
        "[NEWS] FOODCO partners with major supermarket chain.",
        "[NEWS] AUTOX wins government EV subsidy contract.",
    };

    int n = sizeof(news) / sizeof(news[0]);
    int idx = rand() % n;

    char buf[300];
    snprintf(buf, sizeof(buf), "\n%s\n", news[idx]);
    exchange_broadcast(buf);
    logger_send(news[idx]);
}
