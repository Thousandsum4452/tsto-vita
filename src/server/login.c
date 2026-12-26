// The login, answered by the built-in server: EA's Nimble SDK inside the game logs the player in through
// its "Nexus" service before the town loads (NimbleNexusInitializationTask). Without an answer the game
// shows "Cannot connect". The replies below carry exactly what the game reads (seen in its Nimble code,
// libscorpio, which logs each step under [nimble]):
//
//   GET  /probe                      any JSON reply: the service is there
//   GET  /connect/auth               {"code": ...}: an auth code for the anonymous login
//   POST /connect/token              {"access_token", "token_type", "expires_in" (number), "refresh_token",
//                                    "refresh_token_expires_in" (number)}
//   GET  /connect/tokeninfo          {"persona_id", "telemetry_id", "authenticators": [{"authenticator_type",
//                                    "authenticator_pid_id"}], "stopProcess"} (all text)
//   GET  /proxy/identity/pids/.../personas/...   {"persona": {"personaId", "pidId", "name", "displayName",
//                                    "nickName", "namespaceName", "isVisible" (bool), "status", ...}}
//   GET  /proxy/identity/geoagerequirements      the age rules: {"geoAgeRequirements": {...}}
//   GET  /                           Nimble's feature-tuning settings: none ({})
//
// The player: one for all towns, made at the first login and kept as <data>/player.txt (ids only; nothing about the
// player is sent anywhere). The first time it is the player of the town played last (0.2.7 and before: one for each town).
#include "login.h"
#include "towns.h"
#include "../core/log.h"
#include "../core/safely.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static LoginAccount g_acct;
static bool g_loaded;
static pthread_mutex_t g_acct_lock = PTHREAD_MUTEX_INITIALIZER;   // the server answers on several threads

static void account_path(char *out, size_t n) { snprintf(out, n, "%s/player.txt", plat_data_dir()); }

// A 15-digit number that does not start with 0
static void random_digits(char *out, size_t n) {
    uint8_t r[15];
    plat_random(r, sizeof r);
    size_t k = 0;
    for (; k < sizeof r && k + 1 < n; k++) out[k] = (char)('0' + (k == 0 ? 1 + r[k] % 9 : r[k] % 10));
    out[k] = 0;
}

static void account_save(void) {
    char path[512];
    account_path(path, sizeof path);
    Safely s;
    FILE *f = safely_begin(&s, path);
    if (!f) { LOGW("login", "cannot write %s", path); return; }
    fprintf(f, "# The player's account on this memory card (made by the built-in server at the first login).\n");
    fprintf(f, "user_id=%s\npersona_id=%s\nname=%s\n", g_acct.user_id, g_acct.persona_id, g_acct.name);
    if (!safely_end(&s)) LOGW("login", "cannot write %s (memory card full?)", path);
}

static void account_load_locked(void) {
    if (g_loaded) return;
    g_loaded = true;
    char path[512], line[160];
    account_path(path, sizeof path);
    FILE *f = safely_read(path);
    bool made = !f;
    if (!f) { towns_file(path, sizeof path, "account.txt"); f = fopen(path, "r"); }
    if (f) {
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            char *eq = strchr(line, '=');
            if (line[0] == '#' || !eq) continue;
            *eq = 0;
            const char *v = eq + 1;
            if (!strcmp(line, "user_id")) snprintf(g_acct.user_id, sizeof g_acct.user_id, "%s", v);
            else if (!strcmp(line, "persona_id")) snprintf(g_acct.persona_id, sizeof g_acct.persona_id, "%s", v);
            else if (!strcmp(line, "name")) snprintf(g_acct.name, sizeof g_acct.name, "%s", v);
        }
        fclose(f);
    }
    if (!g_acct.user_id[0]) { random_digits(g_acct.user_id, sizeof g_acct.user_id); made = true; }
    if (!g_acct.persona_id[0]) { random_digits(g_acct.persona_id, sizeof g_acct.persona_id); made = true; }
    if (!g_acct.name[0]) { snprintf(g_acct.name, sizeof g_acct.name, "Springfielder"); made = true; }
    if (made) {
        account_save();
        LOGI("login", "the player is %s (persona %s) from now on", g_acct.user_id, g_acct.persona_id);
    }
}

static void account_load(void) {
    pthread_mutex_lock(&g_acct_lock);
    account_load_locked();
    pthread_mutex_unlock(&g_acct_lock);
}

static void json(HttpResponse *s, const char *text) { http_set_text(s, 200, "application/json", text); }

// The access and refresh tokens: the built-in server takes any token it is shown, so they only need to
// be the same every time for this account.
static void token_text(char *out, size_t n, const char *kind) { snprintf(out, n, "tsto-vita-%s-%s", kind, g_acct.user_id); }

static void probe(const HttpRequest *q, HttpResponse *s) { (void)q; json(s, "{}"); }

static void auth_code(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    char body[96];
    snprintf(body, sizeof body, "{\"code\":\"tsto-vita-code-%s\"}", g_acct.user_id);
    json(s, body);
}

static void token(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    char access[80], refresh[80], body[400];
    token_text(access, sizeof access, "access");
    token_text(refresh, sizeof refresh, "refresh");
    snprintf(body, sizeof body,
             "{\"access_token\":\"%s\",\"token_type\":\"Bearer\",\"expires_in\":86400,"
             "\"refresh_token\":\"%s\",\"refresh_token_expires_in\":31536000}", access, refresh);
    json(s, body);
}

static void token_info(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    char body[600];
    snprintf(body, sizeof body,
             "{\"client_id\":\"tsto-vita-client\",\"expires_in\":86400,\"pid_id\":\"%s\",\"pid_type\":\"NUCLEUS\","
             "\"user_id\":\"%s\",\"persona_id\":\"%s\",\"telemetry_id\":\"%s\",\"is_underage\":false,"
             "\"authenticators\":[{\"authenticator_type\":\"AUTHENTICATOR_ANONYMOUS\",\"authenticator_pid_id\":\"%s\"}],"
             "\"stopProcess\":\"false\"}",
             g_acct.user_id, g_acct.user_id, g_acct.persona_id, g_acct.user_id, g_acct.user_id);
    json(s, body);
}

static void persona(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    char body[700];
    snprintf(body, sizeof body,
             "{\"persona\":{\"personaId\":\"%s\",\"pidId\":\"%s\",\"name\":\"%s\",\"displayName\":\"%s\","
             "\"nickName\":\"%s\",\"namespaceName\":\"cem_ea_id\",\"isVisible\":true,\"status\":\"ACTIVE\","
             "\"statusReasonCode\":\"\",\"showPersona\":\"EVERYONE\",\"dateCreated\":\"2026-01-01T00:00Z\","
             "\"lastAuthenticated\":\"2026-01-01T00:00Z\"}}",
             g_acct.persona_id, g_acct.user_id, g_acct.name, g_acct.name, g_acct.name);
    json(s, body);
}

static void age_rules(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    json(s, "{\"geoAgeRequirements\":{\"minLegalRegAge\":13,\"minLegalContactAge\":13,\"country\":\"US\"}}");
}

static void feature_tuning(const HttpRequest *q, HttpResponse *s) { (void)q; json(s, "{}"); }

const LoginAccount *login_account(void) {
    account_load();
    return &g_acct;
}

bool login_handle(const HttpRequest *q, HttpResponse *s) {
    if (strcmp(q->host, LOGIN_HOST)) return false;
    account_load();
    const char *p = q->path;
    bool get = !strcmp(q->method, "GET"), post = !strcmp(q->method, "POST");
    if (get && !strcmp(p, "/probe")) probe(q, s);
    else if (get && !strcmp(p, "/connect/auth")) auth_code(q, s);
    else if (post && !strcmp(p, "/connect/token")) token(q, s);
    else if (get && !strcmp(p, "/connect/tokeninfo")) token_info(q, s);
    else if (get && !strncmp(p, "/proxy/identity/pids/", 21) && strstr(p, "/personas")) persona(q, s);
    else if (get && !strcmp(p, "/proxy/identity/geoagerequirements")) age_rules(q, s);
    else if (get && !strcmp(p, "/")) feature_tuning(q, s);
    else return false;
    return true;
}
