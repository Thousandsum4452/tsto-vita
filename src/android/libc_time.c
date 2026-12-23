// Time.
// Android (32-bit) has a 32-bit time_t and a 44-byte struct tm; the host may differ, so the date
// arithmetic here is our own and the host is only asked for "now" and the time zone.
//
// The game's wall clock = the real clock + an offset (bionic_set_clock_offset_ms). This is the knob
// for the timer settings: the built-in server uses the same clock, so the two always agree.
// The other clock, the one that only counts on (CLOCK_MONOTONIC), stands still while the Vita is in standby, as on a phone. But
// the game works out from it how far its jobs are (libscorpio 0xc45eb8: the server's time once, then this clock), and a phone's app
// asks the server again when it wakes up. So here the time in standby is added to it.
#include "bionic.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <string.h>
#include <time.h>

typedef struct { int32_t tv_sec, tv_nsec; } BTimespec;
typedef struct { int32_t tv_sec, tv_usec; } BTimeval;
typedef struct {
    int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst;
    long tm_gmtoff;
    const char *tm_zone;
} BTm;
_Static_assert(sizeof(BTm) == 44, "bionic struct tm is 44 bytes");

static int64_t g_offset_ms;                       // read and written atomically

int64_t bionic_clock_offset_ms(void) { return __atomic_load_n(&g_offset_ms, __ATOMIC_RELAXED); }
void bionic_set_clock_offset_ms(int64_t ms) {
    __atomic_store_n(&g_offset_ms, ms, __ATOMIC_RELAXED);
    LOGI("time", "game clock offset now %lld s", (long long)(ms / 1000));
}

// The game's "now" in microseconds since 1970.
int64_t bionic_now_us(void) { return plat_realtime_us() + bionic_clock_offset_ms() * 1000; }

static int64_t g_slept_us;                       // read and written atomically
int bionic_notice_sleep(void) {
    static int64_t real_before, app_before;
    const int64_t real = plat_realtime_us(), app = (int64_t)plat_us(), gap = (real - real_before) - (app - app_before);
    const bool first = !real_before;
    real_before = real;
    app_before = app;
    if (first || (gap < 2000000 && gap > -2000000)) return 0;
    if (gap < 0) { LOGW("time", "the console's clock went back by %lld s: the game's goes on", (long long)(-gap / 1000000)); return 0; }
    __atomic_add_fetch(&g_slept_us, gap, __ATOMIC_RELAXED);
    LOGI("time", "%lld s have passed without the app (standby): the game's clock follows", (long long)(gap / 1000000));
    return (int)(gap / 1000000);
}

// ---- calendar arithmetic (proleptic Gregorian, days since 1970-01-01) -----------------------------
int64_t bionic_days(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}
static bool is_leap(int64_t y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

static void tm_from_seconds(int64_t t, int64_t gmtoff, BTm *tm) {
    int64_t s = t + gmtoff;
    int64_t days = s / 86400, rem = s % 86400;
    if (rem < 0) { rem += 86400; days--; }
    tm->tm_hour = (int)(rem / 3600);
    tm->tm_min = (int)(rem % 3600 / 60);
    tm->tm_sec = (int)(rem % 60);
    tm->tm_wday = (int)((4 + days) % 7 + 7) % 7;  // 1970-01-01 was a Thursday
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = (int64_t)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1;
    unsigned m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
    tm->tm_year = (int)(y - 1900);
    tm->tm_mon = (int)m - 1;
    tm->tm_mday = (int)d;
    static const int cum[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    tm->tm_yday = cum[m - 1] + (int)d - 1 + (m > 2 && is_leap(y));
    tm->tm_isdst = 0;
    tm->tm_gmtoff = (long)gmtoff;
    tm->tm_zone = gmtoff ? "LOC" : "UTC";
}

static int64_t seconds_from_tm(const BTm *tm) {   // as UTC; normalises out-of-range fields
    int64_t mon = tm->tm_mon, year = (int64_t)tm->tm_year + 1900;
    year += mon / 12;
    mon %= 12;
    if (mon < 0) { mon += 12; year--; }
    int64_t days = bionic_days(year, (unsigned)mon + 1, 1) + tm->tm_mday - 1;
    return days * 86400 + (int64_t)tm->tm_hour * 3600 + (int64_t)tm->tm_min * 60 + tm->tm_sec;
}

// ---- now ------------------------------------------------------------------------------------------
static int32_t bx_time(int32_t *out) {
    int32_t t = (int32_t)(bionic_now_us() / 1000000);
    if (out) *out = t;
    return t;
}
static int bx_gettimeofday(BTimeval *tv, void *tz) {
    (void)tz;
    if (tv) {
        int64_t us = bionic_now_us();
        tv->tv_sec = (int32_t)(us / 1000000);
        tv->tv_usec = (int32_t)(us % 1000000);
    }
    return 0;
}
static int bx_clock_gettime(int clk, BTimespec *ts) {
    int64_t us = clk == 0 ? bionic_now_us() : (int64_t)plat_us() + __atomic_load_n(&g_slept_us, __ATOMIC_RELAXED);      // 0: CLOCK_REALTIME
    ts->tv_sec = (int32_t)(us / 1000000);
    ts->tv_nsec = (int32_t)(us % 1000000) * 1000;
    return 0;
}

// ---- conversions ------------------------------------------------------------------------------------
static BTm g_tm_static;                          // what gmtime()/localtime() return, as on Android
long g_bionic_timezone;                          // Android's "timezone": seconds west of UTC

static BTm *bx_gmtime_r(const int32_t *t, BTm *out) { tm_from_seconds(*t, 0, out); return out; }
static BTm *bx_gmtime(const int32_t *t) { return bx_gmtime_r(t, &g_tm_static); }
static BTm *bx_localtime_r(const int32_t *t, BTm *out) {
    int32_t off = plat_utc_offset_s();
    g_bionic_timezone = -off;
    tm_from_seconds(*t, off, out);
    return out;
}
static BTm *bx_localtime(const int32_t *t) { return bx_localtime_r(t, &g_tm_static); }
static int32_t bx_mktime(BTm *tm) {
    int32_t off = plat_utc_offset_s();
    int64_t t = seconds_from_tm(tm) - off;
    tm_from_seconds(t, off, tm);                  // mktime also normalises the fields
    return (int32_t)t;
}
SFP static double bx_difftime(int32_t a, int32_t b) { return (double)a - (double)b; }

static size_t bx_strftime(char *buf, size_t max, const char *fmt, const BTm *bt) {
    struct tm h;
    memset(&h, 0, sizeof h);
    h.tm_sec = bt->tm_sec; h.tm_min = bt->tm_min; h.tm_hour = bt->tm_hour;
    h.tm_mday = bt->tm_mday; h.tm_mon = bt->tm_mon; h.tm_year = bt->tm_year;
    h.tm_wday = bt->tm_wday; h.tm_yday = bt->tm_yday; h.tm_isdst = bt->tm_isdst;
    return strftime(buf, max, fmt, &h);
}
static char *bx_asctime(const BTm *tm) {
    static char buf[32];
    static const char wd[] = "SunMonTueWedThuFriSat", mn[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    snprintf(buf, sizeof buf, "%.3s %.3s %2d %02d:%02d:%02d %d\n", wd + 3 * (tm->tm_wday % 7),
             mn + 3 * (tm->tm_mon % 12), tm->tm_mday, tm->tm_hour, tm->tm_min, tm->tm_sec, tm->tm_year + 1900);
    return buf;
}
static char *bx_ctime(const int32_t *t) { return bx_asctime(bx_localtime(t)); }

// ---- sleeping -----------------------------------------------------------------------------------------
static int bx_nanosleep(const BTimespec *req, BTimespec *rem) {
    struct timespec h = { .tv_sec = req->tv_sec, .tv_nsec = req->tv_nsec };
    nanosleep(&h, NULL);
    if (rem) rem->tv_sec = rem->tv_nsec = 0;
    return 0;
}
static int bx_usleep(unsigned us) {
    struct timespec h = { .tv_sec = us / 1000000, .tv_nsec = (long)(us % 1000000) * 1000 };
    nanosleep(&h, NULL);
    return 0;
}
static unsigned bx_sleep(unsigned s) { bx_usleep(s * 1000000u); return 0; }

const SymEntry g_bionic_time_syms[] = {
    SYM_AS("time", bx_time), SYM_AS("gettimeofday", bx_gettimeofday), SYM_AS("clock_gettime", bx_clock_gettime),
    SYM_AS("gmtime", bx_gmtime), SYM_AS("gmtime_r", bx_gmtime_r), SYM_AS("localtime", bx_localtime),
    SYM_AS("localtime_r", bx_localtime_r), SYM_AS("mktime", bx_mktime), SYM_AS("difftime", bx_difftime),
    SYM_AS("strftime", bx_strftime), SYM_AS("asctime", bx_asctime), SYM_AS("ctime", bx_ctime),
    SYM_AS("timezone", &g_bionic_timezone),
    SYM_AS("nanosleep", bx_nanosleep), SYM_AS("usleep", bx_usleep), SYM_AS("sleep", bx_sleep),
    SYM_END
};
