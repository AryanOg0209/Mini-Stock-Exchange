/*
 * auth.h - Authentication and User Management Header
 * OS Lab Mini Project: Mini Stock Exchange Simulator
 */

#ifndef AUTH_H
#define AUTH_H

#include <stdio.h>
#include <string.h>
#include <pthread.h>

/* ========== Constants ========== */
#define MAX_USERS        20
#define MAX_USERNAME     32
#define MAX_PASSWORD     32
#define MAX_ROLE         16
#define USERS_FILE       "users.txt"

/* ========== Role Definitions ========== */
#define ROLE_ADMIN       "admin"
#define ROLE_TRADER      "trader"
#define ROLE_VIEWER      "viewer"

/* ========== User Structure ========== */
typedef struct {
    char  username[MAX_USERNAME];
    char  password[MAX_PASSWORD];
    char  role[MAX_ROLE];
    double wallet;          /* virtual money balance */
    int   is_logged_in;     /* 1 = currently logged in */
    int   client_fd;        /* socket fd of connected client, -1 if none */
} User;

/* ========== Active Session Structure ========== */
typedef struct {
    char username[MAX_USERNAME];
    char role[MAX_ROLE];
    int  client_fd;
} Session;

/* ========== Global User Table ========== */
extern User      g_users[MAX_USERS];
extern int       g_user_count;
extern pthread_mutex_t g_user_mutex;

/* ========== Function Prototypes ========== */

/* Load all users from users.txt into g_users[] */
int  auth_load_users(void);

/* Save all users (with updated wallets) back to users.txt */
int  auth_save_users(void);

/* Authenticate a login attempt.
   Returns pointer to User on success, NULL on failure.
   Also enforces duplicate-login prevention. */
User *auth_login(const char *username, const char *password);

/* Mark user as logged out */
void auth_logout(const char *username);

/* Check if a username is currently logged in */
int  auth_is_logged_in(const char *username);

/* Get user by username (returns NULL if not found) */
User *auth_get_user(const char *username);

/* List all currently logged-in users into buffer */
void auth_list_active(char *buf, int buf_size);

#endif /* AUTH_H */
