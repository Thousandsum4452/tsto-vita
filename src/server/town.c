// The game server ("Mayhem", http://mayhem.tsto.local/mh/...), the part that knows the player: their
// Mayhem id, their town and their donuts. Written from what the game sends and reads (its network
// handlers in libscorpio). server.c logs every request and its status; town events go under [town].
//
//   PUT /mh/users?...applicationUserId=<account>   the player's Mayhem id: XML
//        <Resources><URI>/users/<id></URI></Resources> (the game drops the first 7 characters,
//        "/users/", libscorpio 0xc09de8). The id is the account's (login.c).
//   POST protoWholeLandToken/<id>/   the right to write the town from this device (WholeLandTokenRequest
//        {requestId}) -> WholeLandTokenResponse {token, conflict = false}. There is one device, so there is
//        never a conflict.
//   checkToken/<id>/protoWholeLandToken/   the same reply, the token still good.
//   deleteToken/<id>/protoWholeLandToken/  (when the game pauses) -> DeleteTokenResponse {result = true}
//   GET /mh/synergyId/                the player's ids again: UserIndirectData {userId, telemetryId} (the game
//        needs telemetryId, libscorpio 0x43e654)
//   POST /mh/userstats                device statistics: accepted, nothing kept
//   GET friendData/origin             the player's friends: none (an empty GetFriendDataResponse)
//   GET  protoland/<id>/              the town (Data.LandMessage) from the chosen town's folder (towns.c); with none yet,
//        a LandMessage that holds nothing but the id. Without innerLandData the game makes a new town
//        (libscorpio 0xc5db5c) and uploads it. Not a 404: the game takes that as "no town" too, but then
//        waits forever for a reply that never comes (0.2.2 stopped there)
//   POST/PUT protoland/<id>/          the town, gzipped (http.c unpacks it), saved (the previous save is kept as town-previous.pb)
//   GET  protocurrency/<id>/          the donuts: Data.CurrencyData {id, vcTotalPurchased, vcTotalAwarded,
//        vcBalance, createdAt, updatedAt}, kept in its donuts.txt
//   POST extraLandUpdate/<id>/protoland/   Data.ExtraLandMessage: donut changes (currencyDelta) and events;
//        the changes are applied and both handed back as processed (Data.ExtraLandResponse)
//   GET  event/<id>/protoland/        events from friends: none (an empty Data.EventsMessage)
//   GET  offers/...                   store offers: none
// Protobuf messages are in the package "Data" of the game's own .proto files (tools/extract_protos.py).
#include "town.h"
#include "login.h"
#include "pb.h"
#include "towns.h"
#include "../core/log.h"
#include "../core/safely.h"
#include "../core/settings.h"
#include "../content/packages.h"
#include "../platform/platform.h"
#include "../android/bionic.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define XML_HEAD "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"

static void mayhem_id(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    char xml[256];
    snprintf(xml, sizeof xml, XML_HEAD "<Resources><URI>/users/%s</URI></Resources>", login_account()->user_id);
    http_set_text(s, 200, "application/xaml+xml", xml);
}

#define PLUGIN "/mh/games/bg_gameserver_plugin/"

static void send_pb(HttpResponse *s, PbOut *o) {
    if (o->failed) http_set_text(s, 500, "text/plain", "out of memory");
    else http_set_bytes(s, 200, "application/x-protobuf", o->data ? (const void *)o->data : "", o->len);
    pb_free(o);
}

// The town token: made from the request id the game sends, so the same game session gets the same token.
static char g_token[80];

static void land_token(const HttpRequest *q, HttpResponse *s) {
    char req[64];
    pb_find_string(q->body, q->body_len, 1, req, sizeof req);
    if (req[0]) snprintf(g_token, sizeof g_token, "%s", req);
    else if (!g_token[0]) snprintf(g_token, sizeof g_token, "tsto-vita-%s", login_account()->user_id);
    PbOut o;
    pb_init(&o);
    pb_string_field(&o, 1, g_token);         // token
    pb_varint_field(&o, 2, 0);               // conflict: no
    send_pb(s, &o);
}

static void check_token(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    if (!g_token[0]) snprintf(g_token, sizeof g_token, "tsto-vita-%s", login_account()->user_id);
    PbOut o;
    pb_init(&o);
    pb_string_field(&o, 1, g_token);
    pb_varint_field(&o, 2, 0);
    send_pb(s, &o);
}

static void delete_token(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    PbOut o;
    pb_init(&o);
    pb_varint_field(&o, 1, 1);               // result: yes
    send_pb(s, &o);
}

static void synergy_id(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    PbOut o;
    pb_init(&o);
    pb_string_field(&o, 1, login_account()->user_id);   // userId
    pb_string_field(&o, 2, login_account()->user_id);   // telemetryId
    send_pb(s, &o);
}

static void empty_pb(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    http_set_bytes(s, 200, "application/x-protobuf", "", 0);
}

// An error the game reads: HTTP status plus a Data.ErrorMessage {code, type, message}. A reply it cannot
// parse is taken as error 503 whatever its status.
static void error_reply(HttpResponse *s, int status, int type, const char *message) {
    PbOut o;
    pb_init(&o);
    pb_varint_field(&o, 1, (uint64_t)status);    // code (the Code enum uses the HTTP numbers)
    pb_varint_field(&o, 2, (uint64_t)type);      // type
    pb_string_field(&o, 5, message);             // message
    if (o.failed) http_set_text(s, 500, "text/plain", "out of memory");
    else http_set_bytes(s, status, "application/x-protobuf", o.data, o.len);
    pb_free(&o);
}

// ---- the town -------------------------------------------------------------------------------------
// One lock for the files below: the game can send the town while it reads the donuts on another connection.
static pthread_mutex_t g_town_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile unsigned g_saves;
static volatile bool g_in_play, g_not_saved;

unsigned town_saves(void) { return g_saves; }
bool town_not_saved(void) { return g_not_saved; }
bool town_in_play(void) { return g_in_play; }

// Sends a saved town, with the player's own number in it (Data.LandMessage {id = 1}): in a copy of a town, or one from
// somebody else, it is another player's.
static bool send_town(HttpResponse *s, const char *file) {
    size_t n = 0;
    uint8_t *town = towns_read(file, &n);
    if (!town) return false;
    char id[24];
    const char *mine = login_account()->user_id;
    pb_find_string(town, n, 1, id, sizeof id);
    PbOut o;
    PbIn in;
    PbField f;
    pb_init(&o);
    pb_in(&in, town, n);
    if (strcmp(id, mine) && pb_next(&in, &f) && f.field == 1) {              // (the number is the first field)
        LOGI("town", "this town was player %s's: it is %s's now", id, mine);
        pb_string_field(&o, 1, mine);
        pb_raw(&o, in.p, (size_t)(in.end - in.p));
    }
    if (o.len && !o.failed) http_set_bytes(s, 200, "application/x-protobuf", o.data, o.len);
    else http_set_bytes(s, 200, "application/x-protobuf", town, n);
    pb_free(&o);
    free(town);
    return true;
}

// The game also keeps the town it played last in its own folder, under the player's number, and prefers it when it is newer. When
// another town is played now, that copy has to go.
static void forget_copy(void) {
    static const char *const ends[] = { "", "B", "Extra" };
    if (!strcmp(settings_get("town-in-game", ""), towns_chosen())) return;
    for (int i = 0; i < 3; i++) {
        char at[200], path[512];
        snprintf(at, sizeof at, BIONIC_FILES_DIR "/save/%s%s", login_account()->user_id, ends[i]);
        bionic_path(at, path, sizeof path);
        bionic_file_changed(path);
        remove(path);
    }
    settings_set("town-in-game", towns_chosen());
}

static bool g_big;
bool town_is_big(void) { return __atomic_load_n(&g_big, __ATOMIC_RELAXED); }

static void land_read(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    packages_release();                          // the game asks for the town: it has read all its packages in
    towns_wait();                                // the user may still be choosing
    pthread_mutex_lock(&g_town_lock);
    forget_copy();
    bool ok = send_town(s, "town.pb");
    if (!ok && (ok = send_town(s, "town-previous.pb")))                      // a save cut short: the one before
        LOGW("town", "town.pb is missing: the previous save is used");
    pthread_mutex_unlock(&g_town_lock);
    enum { BIG = 1 << 20 };                      // (a new town is 7 KB, one of 1,500 buildings half a megabyte)
    if (ok && s->body_len > BIG) { __atomic_store_n(&g_big, true, __ATOMIC_RELAXED); heap_keep_room(s->body_len + s->body_len / 6); }
    if (ok) { g_in_play = true; LOGI("town", "town sent to the game"); return; }
    LOGI("town", "no town on the memory card yet: an empty one is sent, and the game makes a new one");
    PbOut o;
    pb_init(&o);
    pb_string_field(&o, 1, login_account()->user_id);   // id, and nothing else
    send_pb(s, &o);
}

// Saves the town: written to town-new.pb first, then the old save becomes town-previous.pb and the new one
// town.pb, so a save cut short (battery, crash) leaves the last whole one.
static void land_write(const HttpRequest *q, HttpResponse *s) {
    if (q->body_len == 0) { error_reply(s, 400, 6 /* INVALID_VALUE */, "empty town"); return; }
    char path[512], prev[512], tmp[512];
    towns_file(path, sizeof path, "town.pb");
    towns_file(prev, sizeof prev, "town-previous.pb");
    towns_file(tmp, sizeof tmp, "town-new.pb");
    pthread_mutex_lock(&g_town_lock);
    FILE *f = fopen(tmp, "wb");
    bool ok = f && fwrite(q->body, 1, q->body_len, f) == q->body_len;
    if (f && fclose(f) != 0) ok = false;
    if (ok) {
        remove(prev);
        rename(path, prev);                      // (no town.pb yet the first time)
        ok = rename(tmp, path) == 0;
    }
    pthread_mutex_unlock(&g_town_lock);
    if (!ok) {
        if (!g_not_saved) LOGE("town", "the town could not be saved to %s (memory card full?)", path);
        g_not_saved = true;
        error_reply(s, 500, 29 /* DATABASE_ERROR */, "cannot save");
        return;
    }
    if (g_not_saved) LOGI("town", "the town can be saved again");
    g_not_saved = false;
    g_in_play = true;
    packages_in_play();                             // the first save comes once the town is on the screen
    g_saves++;
    LOGI("town", "town saved (%zu bytes)", q->body_len);
    // The one answer of these that has to be XML: WholeLandWriteNetworkHandler (libscorpio 0x4349a8) goes by the type of the
    // answer, and takes a protobuf one as "the save failed". Up to 0.2.8 it got that: the game believed that no save had ever
    // worked, and crashed on the way home from another town, where a loading step waits for the save (patches.c).
    http_set_text(s, 200, "application/xml; charset=UTF-8", "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><WholeLandUpdateResponse/>");
}

// ---- the donuts -----------------------------------------------------------------------------------
typedef struct { long long balance, awarded, purchased, created, updated; } Donuts;

static long long now_ms(void) { return (long long)(bionic_now_us() / 1000); }   // the game's clock

static void donuts_load_locked(Donuts *d) {
    memset(d, 0, sizeof *d);
    char path[512], line[128];
    towns_file(path, sizeof path, "donuts.txt");
    FILE *f = safely_read(path);
    if (f) {
        while (fgets(line, sizeof line, f)) {
            long long v;
            if (sscanf(line, "balance=%lld", &v) == 1) d->balance = v;
            else if (sscanf(line, "awarded=%lld", &v) == 1) d->awarded = v;
            else if (sscanf(line, "purchased=%lld", &v) == 1) d->purchased = v;
            else if (sscanf(line, "created=%lld", &v) == 1) d->created = v;
            else if (sscanf(line, "updated=%lld", &v) == 1) d->updated = v;
        }
        fclose(f);
    }
    if (!d->created) d->created = d->updated = now_ms();
}

static void donuts_save_locked(const Donuts *d) {
    char path[512];
    towns_file(path, sizeof path, "donuts.txt");
    Safely s;
    FILE *f = safely_begin(&s, path);
    if (!f) { LOGE("town", "cannot write %s", path); return; }
    fprintf(f, "# The player's donuts, kept by the built-in server (changes come from the game).\n");
    fprintf(f, "balance=%lld\nawarded=%lld\npurchased=%lld\ncreated=%lld\nupdated=%lld\n", d->balance, d->awarded,
            d->purchased, d->created, d->updated);
    if (!safely_end(&s)) LOGE("town", "cannot write %s (memory card full?)", path);
}

static void currency_message(PbOut *o, const Donuts *d) {
    pb_string_field(o, 1, login_account()->user_id);           // id
    pb_varint_field(o, 2, (uint64_t)d->purchased);             // vcTotalPurchased
    pb_varint_field(o, 3, (uint64_t)d->awarded);               // vcTotalAwarded
    pb_varint_field(o, 4, (uint64_t)(d->balance < 0 ? 0 : d->balance));   // vcBalance
    pb_varint_field(o, 5, (uint64_t)d->created);               // createdAt
    pb_varint_field(o, 6, (uint64_t)d->updated);               // updatedAt
}

static void currency(const HttpRequest *q, HttpResponse *s) {
    (void)q;
    Donuts d;
    pthread_mutex_lock(&g_town_lock);
    donuts_load_locked(&d);
    pthread_mutex_unlock(&g_town_lock);
    PbOut o;
    pb_init(&o);
    currency_message(&o, &d);
    send_pb(s, &o);
}

// extraLandUpdate: each currencyDelta {id, reason, amount, ...} changes the balance and comes back as
// processed; events come back as processed too (there is no one to deliver them to).
static void extra_land(const HttpRequest *q, HttpResponse *s) {
    PbOut o;
    pb_init(&o);
    PbIn in;
    PbField f;
    long long change = 0, gained = 0;            // the net change, and what was given (vcTotalAwarded)
    int ndeltas = 0;
    pb_in(&in, q->body, q->body_len);
    while (pb_next(&in, &f)) {
        if (f.wire != 2) continue;
        if (f.field == 1) {                      // currencyDelta
            PbIn din;
            PbField df;
            pb_in(&din, f.data, f.len);
            while (pb_next(&din, &df)) {
                if (df.field != 3 || df.wire != 0) continue;           // amount (int32)
                long long amount = (long long)(int32_t)(uint32_t)df.v;
                change += amount;
                if (amount > 0) gained += amount;
            }
            ndeltas++;
            pb_bytes_field(&o, 1, f.data, f.len);    // processedCurrencyDelta
        } else if (f.field == 2) {
            pb_bytes_field(&o, 2, f.data, f.len);    // processedEvent
        }
    }
    if (ndeltas) {
        Donuts d;
        pthread_mutex_lock(&g_town_lock);
        donuts_load_locked(&d);
        d.balance += change;
        d.awarded += gained;
        if (d.balance < 0) d.balance = 0;
        d.updated = now_ms();
        donuts_save_locked(&d);
        pthread_mutex_unlock(&g_town_lock);
        LOGI("town", "donuts: %+lld (%d changes), now %lld", change, ndeltas, d.balance);
    }
    send_pb(s, &o);
}

static bool starts(const char *s, const char *prefix) { return !strncmp(s, prefix, strlen(prefix)); }

bool town_handle(const HttpRequest *q, HttpResponse *s) {
    if (strcmp(q->host, TOWN_HOST)) return false;
    const char *p = q->path;
    bool get = !strcmp(q->method, "GET"), post = !strcmp(q->method, "POST");
    if (!strcmp(q->method, "PUT") && !strcmp(p, "/mh/users")) mayhem_id(q, s);
    else if (post && starts(p, PLUGIN "protoWholeLandToken/")) land_token(q, s);
    else if ((get || post) && starts(p, PLUGIN "checkToken/")) check_token(q, s);
    else if ((get || post) && starts(p, PLUGIN "deleteToken/")) delete_token(q, s);
    else if (get && !strcmp(p, "/mh/synergyId/")) synergy_id(q, s);
    else if (post && !strcmp(p, "/mh/userstats")) empty_pb(q, s);
    else if (get && starts(p, PLUGIN "friendData")) empty_pb(q, s);
    else if (get && starts(p, PLUGIN "protoland/")) land_read(q, s);
    else if ((post || !strcmp(q->method, "PUT")) && starts(p, PLUGIN "protoland/")) land_write(q, s);
    else if (get && starts(p, PLUGIN "protocurrency/")) currency(q, s);
    else if (post && starts(p, PLUGIN "extraLandUpdate/")) extra_land(q, s);
    else if (get && starts(p, PLUGIN "event/")) empty_pb(q, s);
    else if (get && starts(p, PLUGIN "offers/")) empty_pb(q, s);
    else return false;
    return true;
}
