# =============================================================
# Makefile – Mini Stock Exchange OS Lab Project
# =============================================================
#
#  make          <- build all three binaries
#  make server   <- server only
#  make client   <- client only
#  make logger   <- logger only
#  make clean    <- remove binaries
#  make reset    <- clean + remove trades.txt
#
# =============================================================

CC      = gcc
CFLAGS  = -Wall -Wextra -g -pthread
LDFLAGS = -pthread

# On Linux, also link real-time library (not needed on macOS)
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Linux)
    LDFLAGS += -lrt
endif

# ---------------------------------------------------------------
# server links: server.c  auth.c  exchange.c  logger_ipc.c
#   logger_ipc.c provides logger_send() / logger_flush()
#   WITHOUT the main() that lives in logger.c
# ---------------------------------------------------------------
SERVER_SRCS = server.c auth.c exchange.c logger_ipc.c

# client is self-contained
CLIENT_SRCS = client.c

# logger binary: only logger.c (has its own main + logger_run)
LOGGER_SRCS = logger.c

HEADERS = auth.h exchange.h logger.h

# ---------------------------------------------------------------

.PHONY: all clean reset

all: server client logger
	@echo ""
	@echo "=== Build complete! ==="
	@echo "  Step 1:  ./logger          (start IPC logger process first)"
	@echo "  Step 2:  ./server          (start exchange server)"
	@echo "  Step 3:  ./client          (connect as a trader/admin/viewer)"
	@echo ""

server: $(SERVER_SRCS) $(HEADERS)
	$(CC) $(CFLAGS) -o server $(SERVER_SRCS) $(LDFLAGS)
	@echo "[OK] server built"

client: $(CLIENT_SRCS)
	$(CC) $(CFLAGS) -o client $(CLIENT_SRCS) $(LDFLAGS)
	@echo "[OK] client built"

logger: $(LOGGER_SRCS) $(HEADERS)
	$(CC) $(CFLAGS) -o logger $(LOGGER_SRCS) $(LDFLAGS)
	@echo "[OK] logger built"

clean:
	rm -f server client logger *.o
	@echo "[CLEAN] Done."

reset: clean
	rm -f trades.txt
	@echo "[RESET] trades.txt removed."
