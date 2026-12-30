// The built-in server's login and town answers (src/server/login.c, town.c) on the PC bench: each request
// as the game sends it, each reply checked for what the game reads from it.
#include "../src/server/login.h"
#include "../src/server/town.h"
#include "../src/server/towns.h"
#include "../src/core/settings.h"
#include "../src/server/pb.h"
#include "../src/core/log.h"
#include "../src/platform/platform.h"
#include "../src/android/bionic.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

static int g_pass, g_fail;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// A request; the reply goes to *s (its body freed by the caller with reset())
static bool ask(HttpResponse *s, const char *host, const char *method, const char *path, const void *body, size_t n) {
    static HttpRequest q;
    memset(&q, 0, sizeof q);
    memset(s, 0, sizeof *s);
    snprintf(q.host, sizeof q.host, "%s", host);
    snprintf(q.method, sizeof q.method, "%s", method);
    snprintf(q.path, sizeof q.path, "%s", path);
    q.body = (unsigned char *)body;
    q.body_len = n;
    return login_handle(&q, s) || town_handle(&q, s);
}
static void reset(HttpResponse *s) { free(s->body); memset(s, 0, sizeof *s); }

static bool has(const HttpResponse *s, const char *text) {
    return s->body && memmem(s->body, s->body_len, text, strlen(text)) != NULL;
}

// The varint field `field` of a protobuf message (or -1)
static long long pb_int(const void *msg, size_t n, int field) {
    PbIn in;
    PbField f;
    pb_in(&in, msg, n);
    while (pb_next(&in, &f))
        if (f.field == field && f.wire == 0) return (long long)f.v;
    return -1;
}

static void *read_all(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *d = malloc((size_t)len + 1);
    *n = fread(d, 1, (size_t)len, f);
    fclose(f);
    return d;
}

// A body gzipped as the game does it, unpacked again; cut short by `cut` bytes.
static bool gzip_round_trip(size_t n, size_t cut) {
    unsigned char *plain = malloc(n), *packed = malloc(n + n / 8 + 256);
    for (size_t i = 0; i < n; i++) plain[i] = (unsigned char)(i % 251 ? 0 : i >> 8);
    z_stream z;
    memset(&z, 0, sizeof z);
    deflateInit2(&z, 6, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    z.next_in = plain;
    z.avail_in = (uInt)n;
    z.next_out = packed;
    z.avail_out = (uInt)(n + n / 8 + 256);
    deflate(&z, Z_FINISH);
    static HttpRequest q;
    memset(&q, 0, sizeof q);
    q.body = packed;
    q.body_len = z.total_out - cut;
    deflateEnd(&z);
    http_unpack_body(&q);
    bool ok = cut ? q.body_len == 0 : q.body_len == n && !memcmp(q.body, plain, n);
    free(q.body);
    free(plain);
    return ok;
}

static bool g_was_wanted;
static void *choose_late(void *u) {
    (void)u;
    plat_sleep_ms(120);
    g_was_wanted = towns_wanted();
    towns_choose("Town 2");
    return NULL;
}

int main(void) {
    log_init(NULL);
    bionic_init();
    HttpResponse s;
    char text[128];

    // ---- the login ----
    CHECK(ask(&s, LOGIN_HOST, "GET", "/probe", NULL, 0) && s.status == 200 && has(&s, "{"));
    reset(&s);
    const LoginAccount *a = login_account();
    CHECK(strlen(a->user_id) == 15 && strlen(a->persona_id) == 15 && a->name[0]);
    char uid[24];
    snprintf(uid, sizeof uid, "%s", a->user_id);
    CHECK(ask(&s, LOGIN_HOST, "GET", "/connect/auth", NULL, 0) && s.status == 200 && has(&s, "\"code\":\""));
    reset(&s);
    CHECK(ask(&s, LOGIN_HOST, "POST", "/connect/token", "grant_type=authorization_code&code=x", 35) && s.status == 200);
    CHECK(has(&s, "\"access_token\":\"") && has(&s, "\"refresh_token\":\"") && has(&s, "\"token_type\":\"Bearer\""));
    CHECK(has(&s, "\"expires_in\":86400,") && has(&s, "\"refresh_token_expires_in\":31536000"));   // numbers
    reset(&s);
    CHECK(ask(&s, LOGIN_HOST, "GET", "/connect/tokeninfo", NULL, 0) && s.status == 200);
    snprintf(text, sizeof text, "\"persona_id\":\"%s\"", a->persona_id);
    CHECK(has(&s, text) && has(&s, "\"authenticators\":[{\"authenticator_type\":\"AUTHENTICATOR_ANONYMOUS\""));
    CHECK(has(&s, "\"telemetry_id\":\"") && has(&s, "\"stopProcess\":\"false\""));
    reset(&s);
    CHECK(ask(&s, LOGIN_HOST, "GET", "/proxy/identity/pids/me/personas/1", NULL, 0) && s.status == 200);
    snprintf(text, sizeof text, "{\"persona\":{\"personaId\":\"%s\"", a->persona_id);
    CHECK(has(&s, text) && has(&s, "\"isVisible\":true"));
    reset(&s);
    CHECK(!ask(&s, LOGIN_HOST, "GET", "/not-a-login-path", NULL, 0));
    CHECK(!ask(&s, "other.tsto.local", "GET", "/probe", NULL, 0));

    // the account stays the same at the next start (read back from the memory card)
    char path[512];
    snprintf(path, sizeof path, "%s/player.txt", plat_data_dir());
    size_t n = 0;
    char *acct = read_all(path, &n);
    CHECK(acct && strstr(acct, uid));
    free(acct);

    // ---- the game server ----
    CHECK(ask(&s, TOWN_HOST, "PUT", "/mh/users", NULL, 0) && s.status == 200);
    snprintf(text, sizeof text, "<Resources><URI>/users/%s</URI></Resources>", uid);
    CHECK(has(&s, text));
    reset(&s);

    char syn[64];
    CHECK(ask(&s, TOWN_HOST, "GET", "/mh/synergyId/", NULL, 0) && s.status == 200);
    CHECK(!strcmp(pb_find_string(s.body, s.body_len, 2, syn, sizeof syn), uid));   // telemetryId
    reset(&s);

    // the town token: the request id comes back as the token, without a conflict
    PbOut req;
    pb_init(&req);
    pb_string_field(&req, 1, "5a025fdf-0610-4d4c-ba4f-215dc8af7cf0");
    char tok[80];
    CHECK(ask(&s, TOWN_HOST, "POST", "/mh/games/bg_gameserver_plugin/protoWholeLandToken/1/", req.data, req.len));
    CHECK(s.status == 200 && !strcmp(pb_find_string(s.body, s.body_len, 1, tok, sizeof tok), "5a025fdf-0610-4d4c-ba4f-215dc8af7cf0"));
    CHECK(pb_int(s.body, s.body_len, 2) == 0);
    reset(&s);
    pb_free(&req);
    CHECK(ask(&s, TOWN_HOST, "GET", "/mh/games/bg_gameserver_plugin/checkToken/1/protoWholeLandToken/", NULL, 0));
    CHECK(s.status == 200 && !strcmp(pb_find_string(s.body, s.body_len, 1, tok, sizeof tok), "5a025fdf-0610-4d4c-ba4f-215dc8af7cf0"));
    reset(&s);
    CHECK(ask(&s, TOWN_HOST, "POST", "/mh/games/bg_gameserver_plugin/deleteToken/1/protoWholeLandToken/", "x", 1));
    CHECK(s.status == 200 && pb_int(s.body, s.body_len, 1) == 1);
    reset(&s);

    // uploads arrive gzipped; a damaged one counts as empty, so it can never replace a good town
    CHECK(gzip_round_trip(100, 0));
    CHECK(gzip_round_trip(300000, 0));           // unpacks to far more than four times its size
    CHECK(gzip_round_trip(300000, 9));

    // no town yet: a LandMessage with the id and no innerLandData (field 4), which makes the game start a new one
    CHECK(ask(&s, TOWN_HOST, "GET", "/mh/games/bg_gameserver_plugin/protoland/1/", NULL, 0));
    char land_id[64];
    CHECK(s.status == 200 && !strcmp(pb_find_string(s.body, s.body_len, 1, land_id, sizeof land_id), uid));
    CHECK(s.body_len == 2 + strlen(uid));
    reset(&s);
    // the game sends its new town; it comes back byte for byte
    unsigned char town1[2 + 15 + 4 + 4] = { 0x0a, 15 };
    static const unsigned char rest1[] = { 0x1a, 0x04, 0x18, 0x05, 0x28, 0x07, 0x22, 0x00 };          // userData {level 5, money 7}
    memcpy(town1 + 2, uid, 15);
    memcpy(town1 + 17, rest1, 8);
    CHECK(ask(&s, TOWN_HOST, "POST", "/mh/games/bg_gameserver_plugin/protoland/1/", town1, sizeof town1) && s.status == 200);
    CHECK(!strcmp(s.content_type, "application/xml; charset=UTF-8") && s.body_len > 40);          // any other type is a failed save to the game
    reset(&s);
    CHECK(ask(&s, TOWN_HOST, "GET", "/mh/games/bg_gameserver_plugin/protoland/1/", NULL, 0) && s.status == 200);
    CHECK(s.body_len == sizeof town1 && !memcmp(s.body, town1, sizeof town1));
    reset(&s);
    // a second save keeps the first as town-previous.pb, and the previous one is used when town.pb is gone
    static const unsigned char town2[] = { 0x0a, 0x03, '4', '5', '6' };
    CHECK(ask(&s, TOWN_HOST, "PUT", "/mh/games/bg_gameserver_plugin/protoland/1/", town2, sizeof town2) && s.status == 200);
    reset(&s);
    towns_file(path, sizeof path, "town-previous.pb");
    char *got = read_all(path, &n);
    CHECK(got && n == sizeof town1 && !memcmp(got, town1, n));
    free(got);
    towns_file(path, sizeof path, "town.pb");
    remove(path);
    CHECK(ask(&s, TOWN_HOST, "GET", "/mh/games/bg_gameserver_plugin/protoland/1/", NULL, 0) && s.status == 200);
    CHECK(s.body_len == sizeof town1);
    reset(&s);
    CHECK(ask(&s, TOWN_HOST, "POST", "/mh/games/bg_gameserver_plugin/protoland/1/", NULL, 0) && s.status == 400);   // empty
    reset(&s);
    // the card doesn't take a save: the game hears so, the town that was there stays, and the user can be told
    char blocked[600];
    towns_file(blocked, sizeof blocked, "town-new.pb");
    mkdir(blocked, 0777);
    CHECK(ask(&s, TOWN_HOST, "POST", "/mh/games/bg_gameserver_plugin/protoland/1/", town2, sizeof town2) && s.status == 500 && town_not_saved());
    reset(&s);
    rmdir(blocked);
    CHECK(ask(&s, TOWN_HOST, "GET", "/mh/games/bg_gameserver_plugin/protoland/1/", NULL, 0) && s.status == 200 && s.body_len == sizeof town1);
    reset(&s);
    CHECK(ask(&s, TOWN_HOST, "POST", "/mh/games/bg_gameserver_plugin/protoland/1/", town1, sizeof town1) && s.status == 200 && !town_not_saved());
    reset(&s);

    // the donuts: none at first; +12 and -5 from the game; the changes come back as processed
    CHECK(ask(&s, TOWN_HOST, "GET", "/mh/games/bg_gameserver_plugin/protocurrency/1/", NULL, 0) && s.status == 200);
    CHECK(pb_int(s.body, s.body_len, 4) == 0 && pb_int(s.body, s.body_len, 5) > 0);
    reset(&s);
    PbOut delta1, delta2, extra;
    pb_init(&delta1); pb_init(&delta2); pb_init(&extra);
    pb_varint_field(&delta1, 1, 1);
    pb_string_field(&delta1, 2, "tutorial");
    pb_varint_field(&delta1, 3, 12);
    pb_varint_field(&delta2, 1, 2);
    pb_varint_field(&delta2, 3, (uint64_t)(int64_t)-5);    // an int32 below 0 is sent as 10 bytes
    pb_bytes_field(&extra, 1, delta1.data, delta1.len);
    pb_bytes_field(&extra, 1, delta2.data, delta2.len);
    CHECK(ask(&s, TOWN_HOST, "POST", "/mh/games/bg_gameserver_plugin/extraLandUpdate/1/protoland/", extra.data, extra.len));
    CHECK(s.status == 200 && s.body_len == extra.len && !memcmp(s.body, extra.data, extra.len));
    reset(&s);
    pb_free(&delta1); pb_free(&delta2); pb_free(&extra);
    CHECK(ask(&s, TOWN_HOST, "GET", "/mh/games/bg_gameserver_plugin/protocurrency/1/", NULL, 0) && s.status == 200);
    CHECK(pb_int(s.body, s.body_len, 4) == 7 && pb_int(s.body, s.body_len, 3) == 12);
    reset(&s);

    CHECK(ask(&s, TOWN_HOST, "GET", "/mh/games/bg_gameserver_plugin/event/1/protoland/", NULL, 0) && s.status == 200 && s.body_len == 0);
    reset(&s);
    CHECK(!ask(&s, TOWN_HOST, "GET", "/mh/games/bg_gameserver_plugin/somethingNew/", NULL, 0));

    // ---- more than one town ----
    // this one so far, seen the way the menu shows it
    Town list[8];
    char name[48], copy[48], first[48];
    snprintf(first, sizeof first, "%s", towns_chosen());
    CHECK(!strcmp(first, "Town 1") && towns_list(list, 8) == 1 && list[0].started && list[0].level == 5 && list[0].money == 7 && list[0].donuts == 7);
    // a new one is empty and has a folder of its own; a copy holds the town and the donuts, but no account
    CHECK(towns_new(name, sizeof name) && !strcmp(name, "Town 2"));
    CHECK(towns_copy(first, copy, sizeof copy) && !strcmp(copy, "Town 1 copy") && towns_list(list, 8) == 3);
    snprintf(path, sizeof path, "%s/towns/%s/account.txt", plat_data_dir(), copy);
    CHECK(!read_all(path, &n));
    snprintf(path, sizeof path, "%s/towns/%s/donuts.txt", plat_data_dir(), copy);
    CHECK((got = read_all(path, &n)) && strstr(got, "balance=7"));
    free(got);
    CHECK(towns_copy(first, name, sizeof name) && !strcmp(name, "Town 1 copy 2") && towns_delete(name));
    // A copy for tests is played from then on, and the town itself isn't touched
    char played[48];
    snprintf(played, sizeof played, "%s", towns_chosen());
    towns_choose(first);
    CHECK(!towns_is_test() && towns_make_test() && towns_is_test() && !strcmp(towns_chosen(), "Town 1 test") && !strcmp(settings_get("town-in-game", ""), "Town 1 test"));
    towns_choose(first);
    CHECK(!towns_is_test() && towns_make_test() && !strcmp(towns_chosen(), "Town 1 test 2") && towns_is_test() && towns_delete("Town 1 test") && towns_delete("Town 1 test 2"));
    towns_choose(played);
    // a town from another player is sent with this player's number, and is otherwise the same
    towns_file(path, sizeof path, "town.pb");
    static const unsigned char other[] = { 0x0a, 0x03, '4', '5', '6', 0x1a, 0x02, 0x18, 0x09 };
    FILE *f = fopen(path, "wb");
    fwrite(other, 1, sizeof other, f);
    fclose(f);
    CHECK(ask(&s, TOWN_HOST, "GET", "/mh/games/bg_gameserver_plugin/protoland/1/", NULL, 0) && s.status == 200);
    CHECK(s.body_len == 17 + 4 && !memcmp(s.body + 2, uid, 15) && !memcmp(s.body + 17, other + 5, 4));
    reset(&s);
    // the choice is kept, a deleted one is gone
    towns_choose(copy);
    CHECK(!strcmp(settings_get("town", ""), copy) && !strcmp(towns_chosen(), copy));
    CHECK(towns_delete(copy) && towns_list(list, 8) == 2 && strcmp(towns_chosen(), copy));

    // choosing while the game loads: its question for the town waits, and the copy the game kept of another town goes
    char at[200], kept[512];
    static const char *const folders[] = { "", "/save" };
    snprintf(kept, sizeof kept, "%s/app", plat_data_dir());
    mkdir(kept, 0777);
    for (int i = 0; i < 2; i++) { snprintf(at, sizeof at, BIONIC_FILES_DIR "%s", folders[i]); mkdir(bionic_path(at, kept, sizeof kept), 0777); }
    snprintf(at, sizeof at, BIONIC_FILES_DIR "/save/%s", uid);
    bionic_path(at, kept, sizeof kept);
    f = fopen(kept, "wb");
    CHECK(f != NULL);
    if (f) { fputs("x", f); fclose(f); }
    towns_ask();
    CHECK(!towns_decided() && !towns_wanted());
    pthread_t late;
    pthread_create(&late, NULL, choose_late, NULL);
    CHECK(ask(&s, TOWN_HOST, "GET", "/mh/games/bg_gameserver_plugin/protoland/1/", NULL, 0) && s.status == 200);
    pthread_join(late, NULL);
    CHECK(g_was_wanted && towns_decided() && !towns_wanted() && towns_served() && !strcmp(towns_chosen(), "Town 2") && access(kept, F_OK) != 0);
    reset(&s);

    printf("server tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
