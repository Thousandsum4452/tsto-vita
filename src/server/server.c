// The built-in server: first version. It answers what is written so far and logs every request
// (at debug level with its headers and the start of its body) so the next answers can be written.
#include "server.h"
#include "http.h"
#include "content.h"
#include "../content/packages.h"
#include "login.h"
#include "town.h"
#include "../core/log.h"
#include "../android/bionic.h"
#include "../platform/platform.h"
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static bool ends_with(const char *s, const char *tail) {
    size_t n = strlen(s), t = strlen(tail);
    return n > t && !strcmp(s + n - t, tail);
}

// Our names (*.tsto.local, from the settings setup wrote) and EA's content host, which the game has
// built in as plain http (tstodlc.eamobile.com): content is served from the memory card.
static bool accepts(const char *host, int port, void *user) {
    (void)user;
    return port == 80 && (ends_with(host, ".tsto.local") || ends_with(host, ".tstodlc.eamobile.com"));
}

static void log_request(const HttpRequest *q) {
    LOGD("server", "%s %s%s query: %s", q->method, q->host, q->path, q->query[0] ? "(present)" : "(none)");
    LOGD("server", "headers:\n%s", q->headers);
    if (q->body_len) {
        char hex[3 * 48 + 1] = "", txt[49] = "";
        size_t k = q->body_len < 48 ? q->body_len : 48;
        for (size_t i = 0; i < k; i++) {
            snprintf(hex + 3 * i, 4, "%02x ", q->body[i]);
            txt[i] = q->body[i] >= 32 && q->body[i] < 127 ? (char)q->body[i] : '.';
        }
        txt[k] = 0;
        LOGD("server", "body starts: %s| %s", hex, txt);
    }
}

// ---- the answers -----------------------------------------------------------------------------------
// GET /mh/games/lobby/time: the server's clock. The game reads <Time><epochMilliseconds> (seen in its
// parser next to the string). Our clock is the game's own (bionic_now_us), timer settings included.
static void lobby_time(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    char xml[200];
    snprintf(xml, sizeof xml, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
             "<Time><epochMilliseconds>%lld</epochMilliseconds></Time>", (long long)(bionic_now_us() / 1000));
    http_set_text(s, 200, "application/xml", xml);
}

// POST trackinglog/ (and the other telemetry): the game's reports to EA. Accepted and dropped.
static void accept_and_drop(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    http_set_bytes(s, 200, "application/x-protobuf", "", 0);
}

// Protobuf writing (just what the answers below need)
static size_t pb_varint(uint8_t *out, uint32_t v) {
    size_t n = 0;
    do { out[n++] = (uint8_t)((v & 0x7f) | (v > 0x7f ? 0x80 : 0)); v >>= 7; } while (v);
    return n;
}

// Appends field `field` (length-delimited) holding data[0..n) to buf; returns the new length
static size_t pb_bytes(uint8_t *buf, size_t at, size_t cap, int field, const void *data, size_t n) {
    uint8_t head[8];
    size_t h = pb_varint(head, (uint32_t)(field << 3 | 2));
    h += pb_varint(head + h, (uint32_t)n);
    if (at + h + n > cap) return at;
    memcpy(buf + at, head, h);
    memcpy(buf + at + h, data, n);
    return at + h + n;
}

// GET protoClientConfig/: the server's settings for the client (Data.ClientConfigResponse:
// repeated ClientConfigItem items = 2; item {int32 clientConfigId = 1; string name = 2; string value = 3}).
// The game looks them up by name (libscorpio 0xc0b074); anything not listed keeps its built-in default.
//
// EnableBGDownloadAndroid (default on): with it on, the game fetches content packages through Android's
// download service (BackgroundDownloaderJava, which the Vita does not have), and at the next start it treats
// a file left in its DOWNLOADCACHE folder as finished before it has registered that package;
// ScorpioDLCIndex::receiveFile (libscorpio 0x476d08) then reads through a null entry (the 0.1.3 crash at
// 0x476ee4). Off, the game downloads the packages itself over HTTP from the built-in server, the way the PC
// port (Untapped) runs it.
//
// CoppaEnabledRow / CoppaEnabledNa (default on): the date of birth screen of a first start (menu 66). Its
// Month and Year boxes are Android pickers (ScorpioJNI.showPicker) that the Vita does not have, and there is
// no one to protect from an online service here, so it is off.
//
// LargeDownloadPromptEnabled (default on): with 100 MB or more of content to install, the game first asks "large
// download, continue?", but only after the date of birth screen has run (download manager flag 1 << 21, tested at
// libscorpio 0x47c84c). With that screen off (below) it waited for ever without a word: the 0.2.1 stop at
// "16/1048 updates". Off, it installs at once, which is right here: the files come from the memory card.
//
// ServerSaveInterval: seconds between uploads of the town, that is, saves to the memory card (default 10;
// Untapped's notes, docs/CODE-MAP.md). The game also saves when it is paused.
static const char *const g_client_settings[][2] = {
    {"EnableBGDownloadAndroid", "0"},
    {"LargeDownloadPromptEnabled", "0"},
    {"ServerSaveInterval", "30"},
    {"CoppaEnabledRow", "0"},
    {"CoppaEnabledNa", "0"},
};

static void client_config(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    uint8_t out[1024], item[256];
    size_t n = 0;
    for (size_t i = 0; i < sizeof g_client_settings / sizeof g_client_settings[0]; i++) {
        const char *name = g_client_settings[i][0], *value = g_client_settings[i][1];
        size_t k = pb_bytes(item, 0, sizeof item, 2, name, strlen(name));
        k = pb_bytes(item, k, sizeof item, 3, value, strlen(value));
        n = pb_bytes(out, n, sizeof out, 2, item, k);
    }
    http_set_bytes(s, 200, "application/x-protobuf", out, n);
}

// GET /mh/gameplayconfig: gameplay settings (Data.GameplayConfigResponse, name/value items). Empty: defaults.
static void gameplay_config(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    http_set_bytes(s, 200, "application/x-protobuf", "", 0);
}

// Content (asked for under the address that is built into the game):
// served from the memory card (content.c says where it looks).
static void content(const HttpRequest *q, HttpResponse *s) {
    char path[512], rel[256] = "";
    ContentState st = content_find(q->path, path, sizeof path, rel, sizeof rel);
    if (st == CONTENT_FOUND && strncmp(rel, "dlc/", 4)) packages_before_delivery();   // not the indexes
    if (st == CONTENT_FOUND && http_set_file(s, path, "application/zip")) return;
    // The game asks for its exact-version index first (DLCIndex-v4-69-5-...zip, which EA never had)
    // and goes on with the 4.69 index when that one is not found: normal, not worth a warning.
    bool expected = !strncmp(rel, "dlc/DLCIndex-v4-69-5-", 21);
    if (st == CONTENT_DAMAGED)
        LOGW("server", "content damaged on the memory card: %s (%s is empty or not a whole zip: "
             "copy it again)", rel, path);
    else if (expected)
        LOGI("server", "not on the memory card (normal, the game goes on with the 4.69 index): %s", rel);
    else
        LOGW("server", "content not on the memory card: %s (looked in %s/dlc and its folders)", rel, plat_data_dir());
    if (!expected) {
        char want[16], have[16];
        if (st == CONTENT_MISSING && content_other_size(rel, want, sizeof want, have, sizeof have))
            LOGW("server", "  the card has this package in the size \"%s\", but the game on the Vita uses \"%s\"", have, want);
        content_note_missing(rel);
        static bool told;
        if (!told) {
            told = true;
            LOGW("server", "  the missing files are listed in missing-content.txt: copy them into the dlc folder, "
                 "then start TSTO Vita again");
        }
    }
    http_set_text(s, 404, "text/plain", "not found");
}

typedef struct { const char *method, *path; void (*fn)(const HttpRequest *, HttpResponse *); } Route;
static const Route g_routes[] = {
    {"GET", "/mh/games/lobby/time", lobby_time},
    {"GET", "/mh/games/bg_gameserver_plugin/protoClientConfig/", client_config},
    {"GET", "/mh/gameplayconfig", gameplay_config},
    {"POST", "/mh/games/bg_gameserver_plugin/trackinglog/", accept_and_drop},
    {"POST", "/mh/games/bg_gameserver_plugin/trackingmetrics/", accept_and_drop},
    {"POST", "/mh/games/bg_gameserver_plugin/telemetrylog/", accept_and_drop},
    {NULL, NULL, NULL}
};

static void handle(const HttpRequest *q, HttpResponse *s, void *user) {
    (void)user;
    log_request(q);
    for (const Route *r = g_routes; r->path; r++) {
        if (!strcmp(r->method, q->method) && !strcmp(r->path, q->path)) { r->fn(q, s); return; }
    }
    if (login_handle(q, s)) return;              // the login (login.c)
    if (town_handle(q, s)) return;               // the player's id and town (town.c)
    // content: EA's CDN path, or the content address setup wrote into the game's settings (DLCLocation)
    if (!strcmp(q->method, "GET") && (!strncmp(q->path, CONTENT_CDN_PREFIX, strlen(CONTENT_CDN_PREFIX)) ||
                                      !strncmp(q->path, "/gameasset/", 11))) {
        content(q, s);
        return;
    }
    // Not answered yet: everything about the request goes in the log (where it went, what it asked, the start
    // of what it sent), so the next answer can be written from it.
    char body[3 * 64 + 1] = "", text[65] = "";
    size_t k = q->body_len < 64 ? q->body_len : 64;
    for (size_t i = 0; i < k; i++) {
        snprintf(body + 3 * i, 4, "%02x ", q->body[i]);
        text[i] = q->body[i] >= 32 && q->body[i] < 127 ? (char)q->body[i] : '.';
    }
    text[k] = 0;
    LOGW("server", "no answer yet for %s %s%s%s%s (%zu bytes sent%s%s)", q->method, q->host, q->path,
         q->query[0] ? "?" : "", q->query, q->body_len, k ? ": " : "", text);
    if (k) LOGI("server", "  bytes: %s", body);
    if (q->headers[0]) LOGI("server", "  headers: %.600s", q->headers);
    // The game server's other requests (friends, offers, statistics...): an empty protobuf message, which the
    // game reads as one with every field at its default, so a request nobody has written an answer for yet
    // does not stop the game with "Cannot connect".
    if (!strncmp(q->path, "/mh/games/bg_gameserver_plugin/", 31)) {
        LOGW("server", "  answered with an empty message");
        http_set_bytes(s, 200, "application/x-protobuf", "", 0);
        return;
    }
    http_set_text(s, 404, "text/plain", "not here yet");
}

static void serve(VConn *c, void *user) { http_serve(c, handle, user); }

void server_start(void) {
    VnetHandler h = { accepts, serve, NULL };
    vnet_set_handler(&h);
    LOGI("server", "built-in server ready");
}
