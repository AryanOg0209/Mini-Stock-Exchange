/*
 * auth.c - Authentication and User Management Implementation
 * OS Lab Mini Project: Mini Stock Exchange Simulator
 *
 * Handles:
 *  - Loading users from users.txt with file locking
 *  - Login / logout with duplicate session prevention
 *  - Wallet persistence
 */

#include "auth.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/file.h>   /* flock() */
#include <fcntl.h>

/* ========== Global User Table ========== */
User            g_users[MAX_USERS];
int             g_user_count = 0;
pthread_mutex_t g_user_mutex = PTHREAD_MUTEX_INITIALIZER;

/* ================================================================
 *  auth_load_users()
 *  Read users.txt into g_users[].
 *  Format per line:  username password role wallet
 *  Returns number of users loaded, or -1 on error.
 * ================================================================ */
int auth_load_users(void)
{
    pthread_mutex_lock(&g_user_mutex);

    FILE *fp = fopen(USERS_FILE, "r");
    if (!fp) {
        fprintf(stderr, "[AUTH] Cannot open %s\n", USERS_FILE);
        pthread_mutex_unlock(&g_user_mutex);
        return -1;
    }

    /* Acquire shared read lock so logger / other processes don't interfere */
    flock(fileno(fp), LOCK_SH);

    g_user_count = 0;
    char line[128];

    while (fgets(line, sizeof(line), fp) && g_user_count < MAX_USERS) {
        /* Skip blank lines and comment lines */
        if (line[0] == '\n' || line[0] == '#') continue;

        User *u = &g_users[g_user_count];
        if (sscanf(line, "%31s %31s %15s %lf",
                   u->username, u->password, u->role, &u->wallet) == 4) {
            u->is_logged_in = 0;
            u->client_fd    = -1;
            g_user_count++;
        }
    }

    flock(fileno(fp), LOCK_UN);
    fclose(fp);

    pthread_mutex_unlock(&g_user_mutex);
    printf("[AUTH] Loaded %d users from %s\n", g_user_count, USERS_FILE);
    return g_user_count;
}

/* ================================================================
 *  auth_save_users()
 *  Write current g_users[] back to users.txt (with exclusive lock).
 *  Called after every wallet update so data persists across restarts.
 * ================================================================ */
int auth_save_users(void)
{
    /* Note: caller must NOT hold g_user_mutex when calling this */
    pthread_mutex_lock(&g_user_mutex);

    FILE *fp = fopen(USERS_FILE, "w");
    if (!fp) {
        fprintf(stderr, "[AUTH] Cannot write %s\n", USERS_FILE);
        pthread_mutex_unlock(&g_user_mutex);
        return -1;
    }

    /* Exclusive write lock */
    flock(fileno(fp), LOCK_EX);

    for (int i = 0; i < g_user_count; i++) {
        fprintf(fp, "%s %s %s %.2f\n",
                g_users[i].username,
                g_users[i].password,
                g_users[i].role,
                g_users[i].wallet);
    }

    flock(fileno(fp), LOCK_UN);
    fclose(fp);

    pthread_mutex_unlock(&g_user_mutex);
    return 0;
}

/* ================================================================
 *  auth_get_user()
 *  Return pointer to User struct for given username, else NULL.
 *  Caller should hold g_user_mutex or use only for reading.
 * ================================================================ */
User *auth_get_user(const char *username)
{
    for (int i = 0; i < g_user_count; i++) {
        if (strcmp(g_users[i].username, username) == 0)
            return &g_users[i];
    }
    return NULL;
}

/* ================================================================
 *  auth_login()
 *  Validate credentials and mark user as logged in.
 *  Returns pointer to User on success, NULL otherwise.
 *  Error strings (for client feedback) are set via err_msg if given.
 * ================================================================ */
User *auth_login(const char *username, const char *password)
{
    pthread_mutex_lock(&g_user_mutex);

    User *u = NULL;
    for (int i = 0; i < g_user_count; i++) {
        if (strcmp(g_users[i].username, username) == 0) {
            u = &g_users[i];
            break;
        }
    }

    if (!u) {
        pthread_mutex_unlock(&g_user_mutex);
        return NULL;   /* user does not exist */
    }

    if (strcmp(u->password, password) != 0) {
        pthread_mutex_unlock(&g_user_mutex);
        return NULL;   /* wrong password */
    }

    if (u->is_logged_in) {
        pthread_mutex_unlock(&g_user_mutex);
        return NULL;   /* duplicate session – deny */
    }

    /* Mark as logged in */
    u->is_logged_in = 1;

    pthread_mutex_unlock(&g_user_mutex);
    return u;
}

/* ================================================================
 *  auth_logout()
 *  Mark the user as not logged in.
 * ================================================================ */
void auth_logout(const char *username)
{
    pthread_mutex_lock(&g_user_mutex);

    User *u = auth_get_user(username);
    if (u) {
        u->is_logged_in = 0;
        u->client_fd    = -1;
    }

    pthread_mutex_unlock(&g_user_mutex);
}

/* ================================================================
 *  auth_is_logged_in()
 *  Returns 1 if user is currently logged in, 0 otherwise.
 * ================================================================ */
int auth_is_logged_in(const char *username)
{
    pthread_mutex_lock(&g_user_mutex);
    User *u = auth_get_user(username);
    int result = (u && u->is_logged_in) ? 1 : 0;
    pthread_mutex_unlock(&g_user_mutex);
    return result;
}

/* ================================================================
 *  auth_list_active()
 *  Fill buf with a list of currently logged-in users and their roles.
 * ================================================================ */
void auth_list_active(char *buf, int buf_size)
{
    pthread_mutex_lock(&g_user_mutex);

    int pos = 0;
    pos += snprintf(buf + pos, buf_size - pos,
                    "\n=== Active Users ===\n");

    int found = 0;
    for (int i = 0; i < g_user_count; i++) {
        if (g_users[i].is_logged_in) {
            pos += snprintf(buf + pos, buf_size - pos,
                            "  %-16s [%s]\n",
                            g_users[i].username,
                            g_users[i].role);
            found++;
        }
    }

    if (!found)
        pos += snprintf(buf + pos, buf_size - pos, "  (none)\n");

    pos += snprintf(buf + pos, buf_size - pos, "====================\n");

    pthread_mutex_unlock(&g_user_mutex);
}
