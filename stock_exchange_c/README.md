# Mini Stock Exchange / Trading Simulator
### OS Lab Mini Project – C Language (POSIX / Linux)

> **Educational Simulator Only** – This is NOT a real stock market platform.  
> Built to demonstrate OS lab concepts in a practical, explainable, demo-ready way.

---

## 📋 Project Summary

A terminal-based virtual stock exchange where multiple trader clients connect
to a central server using **TCP sockets**. The server handles all clients
**concurrently** using `pthreads`, protects shared data with **mutexes**, logs
every event to a **separate logger process** over a **System V Message Queue (IPC)**,
and enforces **role-based access** for Admin / Trader / Viewer users.

---

## ✨ Features

| Feature | Description |
|---|---|
| **TCP Socket Server** | Multi-client server using `socket/bind/listen/accept` |
| **Concurrent Clients** | Each client handled in its own `pthread` |
| **Role-Based Access** | Admin, Trader, Viewer with different permissions |
| **Login System** | Username + password from `users.txt`, no duplicate sessions |
| **Order Matching Engine** | Buy/Sell orders matched when buyer price ≥ seller price |
| **Wallet & Holdings** | Real-time balance and share tracking per trader |
| **File Locking** | `flock()` on `users.txt` and `trades.txt` |
| **IPC Logger Process** | Separate `./logger` process, communicates via Sys-V MQ |
| **Mutex Synchronisation** | Protects order book, wallets, client list, logs |
| **Circuit Breaker** | Auto-pauses market if any stock moves >15% from open |
| **Market News** | Random news broadcasts every 30 seconds |
| **Top Trader** | Shows trader with highest wallet |
| **Price Trend** | ↑ / ↓ / – arrows on live prices |
| **Data Consistency** | No negative wallet, no over-selling, atomic updates |

---

## 🏗️ Project Structure

```
stock_exchange_c/
├── server.c      ← TCP Server + pthread per client + command dispatcher
├── client.c      ← TCP Client + dual threads (send/recv)
├── auth.c        ← Login/logout + file locking on users.txt
├── auth.h
├── exchange.c    ← Order book + matching engine + circuit breaker
├── exchange.h
├── logger.c      ← IPC Logger process (System V Message Queue)
├── logger.h
├── Makefile      ← Build all three binaries
├── users.txt     ← User credentials and wallet balances
├── trades.txt    ← Trade log (appended by logger process)
└── README.md
```

---

## ⚙️ How to Compile

```bash
cd stock_exchange_c
make
```

This builds three binaries:
- `./server`
- `./client`
- `./logger`

> **Requirements:** `gcc`, Linux (or macOS). Uses standard POSIX libraries.

---

## 🚀 How to Run

Open **4 terminal windows** in the `stock_exchange_c/` directory.

### Terminal 1 – Start the Logger (IPC process)
```bash
./logger
```
> **Must start FIRST** so the message queue exists before the server connects.

### Terminal 2 – Start the Server
```bash
./server
```
> Defaults to port **9090**. Use `./server 8080` to change port.

### Terminal 3 – Connect as Trader (alice)
```bash
./client
```
> Default connects to `127.0.0.1:9090`. Use `./client <IP> <PORT>` for remote.

### Terminal 4 – Connect as Admin or another Trader
```bash
./client
```

---

## 👥 Default Accounts

| Username | Password | Role   | Starting Wallet |
|----------|----------|--------|----------------|
| admin    | admin123 | Admin  | $100,000        |
| alice    | pass     | Trader | $10,000         |
| bob      | pass     | Trader | $10,000         |
| carol    | pass     | Trader | $10,000         |
| guest    | guest    | Viewer | $0              |

---

## 📈 Available Stocks

| Stock    | Default Price |
|----------|--------------|
| TECHCORP | $100.00       |
| FOODCO   | $80.00        |
| AUTOX    | $120.00       |

---

## 💻 Commands Reference

### All Roles
```
/prices              View live stock prices with trend arrows
/top                 Show top trader by wallet balance
/help                Show command reference
/quit                Disconnect from server
```

### Trader / Admin
```
/buy  STOCK QTY PRICE     Place a buy limit order
/sell STOCK QTY PRICE     Place a sell limit order
/portfolio                View wallet balance and holdings
```
> Example: `/buy TECHCORP 5 100`

### Admin Only
```
/pause               Pause the market (all trading halted)
/resume              Resume the market
/users               List all currently connected users
/clearlogs           Clear trades.txt log file
/news                Trigger an immediate market news broadcast
```

---

## 🧪 Demo Scenario (for Viva / Demo)

### Step 1 – Place a Buy Order (alice – Terminal 3)
```
> /buy TECHCORP 5 100
[BUY ORDER #1] TECHCORP x5 @ 100.00  (pending match)
```

### Step 2 – Place a Sell Order (bob – Terminal 4)
```
> /sell TECHCORP 5 95
[SELL ORDER #2] TECHCORP x5 @ 95.00  (pending match)
```

> 💥 **Trade executes immediately** because buyer price (100) ≥ seller price (95)  
> Both terminals see: `[TRADE] alice <-> bob | TECHCORP x5 @ 95.00`

### Step 3 – Check Wallets
```
> /portfolio
  Wallet Balance: $9525.00
  Holdings:
    TECHCORP : 5 shares
```

### Step 4 – Admin Pauses Market
```
> /pause
[ADMIN] Market has been PAUSED by admin.
```

### Step 5 – Check Logger Output (Terminal 1)
```
[LOGGER] >> BUY ORDER: trader=alice stock=TECHCORP qty=5 price=100.00
[LOGGER] >> SELL ORDER: trader=bob stock=TECHCORP qty=5 price=95.00
[LOGGER] >> [TRADE] alice <-> bob | TECHCORP x5 @ 95.00 ...
[LOGGER] >> ADMIN ACTION: Market paused
```

### Step 6 – Trigger Circuit Breaker
Place enough orders to move stock price >15% from open, market auto-pauses.

---

## 🎓 OS Concepts Covered

| Concept | Where |
|---|---|
| **Role-Based Authorization** | `auth.c/h` – Admin/Trader/Viewer roles enforce command access |
| **File Locking** | `flock()` in `auth.c` (users.txt) and `logger.c` (trades.txt) |
| **Socket Programming** | `server.c` – `socket/bind/listen/accept`; `client.c` – `socket/connect` |
| **Concurrency** | `server.c` – `pthread_create()` per client + detached news thread |
| **Mutex Synchronisation** | `exchange.h` – `g_market_mutex`, `g_clients_mutex`, `g_user_mutex` |
| **Semaphore (simulated)** | `g_active_traders` counter with mutex cap = `MAX_TRADERS` |
| **IPC – Message Queue** | `logger.c` – `msgget/msgsnd/msgrcv` (System V) |
| **Data Consistency** | Wallet reserved before order, holdings reserved before sell |
| **Circuit Breaker** | `exchange.c` – auto-pause if price swings >15% |
| **Market News (Innovation)** | Periodic random broadcasts via dedicated pthread |

---

## 🔍 Viva Explanation Notes

**Q: How do multiple clients connect at once?**  
A: The server calls `accept()` in a loop. For each new client it calls `pthread_create()` giving each client its own thread. All threads run concurrently.

**Q: How is data protected from race conditions?**  
A: Three mutexes: `g_market_mutex` guards the order book and prices; `g_clients_mutex` guards the connected clients list; `g_user_mutex` guards wallet updates. All shared writes use `pthread_mutex_lock/unlock`.

**Q: What is the IPC mechanism?**  
A: A **System V Message Queue** (`msgget/msgsnd/msgrcv`). The server sends log strings via `msgsnd`. The logger process blocks on `msgrcv` in a loop, appends to `trades.txt` with `flock()` exclusive locking.

**Q: How is the circuit breaker innovative?**  
A: When any stock's price moves >15% from its open price after a trade, `check_circuit_breaker()` sets `g_market_paused=1` and broadcasts a warning. Only admin can resume with `/resume`.

**Q: How does order matching work?**  
A: For every buy order, we scan all sell orders. If `buy.price >= sell.price` and same stock, a trade executes at the seller's price. Buyer's wallet is reserved upfront; the difference is refunded after trade.

**Q: How is file locking implemented?**  
A: `flock(fileno(fp), LOCK_EX)` before writing `users.txt` or `trades.txt`, and `flock(fileno(fp), LOCK_SH)` before reading. This ensures only one thread/process modifies the file at a time.

---

## 🛠️ Makefile Targets

```bash
make          # Build all: server, client, logger
make server   # Build server only
make client   # Build client only
make logger   # Build logger only
make clean    # Remove binaries
make reset    # Remove binaries + trades.txt
```

---

## 📁 Data Files

- **`users.txt`** – Loaded at server startup. Updated on every wallet change.  
  Format: `username password role wallet`

- **`trades.txt`** – Appended by logger process.  
  Format: `[YYYY-MM-DD HH:MM:SS] EVENT`

---

*Mini Stock Exchange – OS Lab Mini Project | C Language | POSIX | Educational Use Only*
