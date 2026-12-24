// The sounds of buildings and places, and the music.
//
// They are loops of half a megabyte in the packages. The game's sound thread does all of them: it opens a sound (reads the whole file and
// unpacks it, 95 ms on a Vita), and it hands OpenAL the next quarter of a second of each one that plays. So while it opens one, the others run dry. OpenAL
// stops those, the game sees sounds that should be heard and aren't, and has them opened again: the next ones run dry. At a place with more than some
// five sounds (fountains, flags, torches) that never ends. And it holds the lock of the sound it opens; in every frame the game
// goes through all of them to tell them where the listener is. So each frame waits for nearly every sound: 2 seconds.
// (0.2.7 to 0.3.7. On the bench with openings of 95 ms it begins by itself, with 7 ms it doesn't.)
//
// Here
// - a loop is read by a thread of its own. It counts as open meanwhile, and is silent; when it is there it begins (fill);
// - what was read is shared by all that play the same: twelve fountains had a megabyte each;
// - and it stays for a while when nobody plays it any more. To open a sound again costs nothing then.
#include "sounds.h"
#include "packed.h"
#include "../android/bionic.h"
#include "../android/spare.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { SMALL = 48 << 10, MOST_KB = 9 << 10, KEEP_KB = 3 << 10, KEEP_SHORT_KB = 1536, SOUNDS = 48, STACK = 128 << 10 };
typedef struct { uint32_t at, size; uint8_t *data; } InMemory;               // what the game's reader of .wav files reads from
typedef struct { uint32_t a[3]; InMemory *from; uint32_t b[88]; } Wav;
typedef struct { uint32_t a; Wav *wav; PackedFile *file; uint32_t b[3], flags; } Sound;
typedef struct { Sound *sound; uint32_t *buffers, source; uint32_t a[5]; } Channel;
_Static_assert((offsetof(Sound, flags) == 24 && sizeof(Channel) == 32) || sizeof(void *) != 4, "the game's layout");
enum { BEGIN = 0x10, SHOULD_PLAY = 0x20 };       // flags: it is to begin; it has begun
_Static_assert(sizeof(Wav) == 368 || sizeof(void *) != 4, "the game's layout");

typedef enum { NOTHING, WAITS, IS_READ, THERE, FAILED } State;
typedef struct { uint32_t text, end; State state; int players; uint32_t size; uint8_t *data; uint64_t used; PackedFile *file; } Loaded;
static Loaded g_sound[SOUNDS];
static struct { Sound *sound; Loaded *of; } g_silent[SOUNDS];                 // open, but what they play isn't there yet
static int g_n_silent;
static uint32_t g_kb;                            // of all that are there
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_work = PTHREAD_COND_INITIALIZER;
static bool g_runs;
static SoundCount g_count;
static void (*g_channel_lock)(void *), (*g_channel_unlock)(void *);         // the sound thread only holds the one of the channel it is at

static int (*g_open)(Sound *s);                  // 0: failed
static int (*g_close)(Sound *s);
static void (*g_fill)(void *all, Channel *c, int number);                     // the next pieces for one that plays; the sound thread does it for each
static int (*g_wav_init)(Wav *w, void *read, void *seek, void *a, InMemory *user, uint32_t b, uint32_t c);
static void *g_read, *g_seek;                    // the game's own, for a file in memory
static uint32_t kb(uint32_t bytes) { return (bytes + 1023) >> 10; }

// ---- what is there (all under the lock) --------------------------------------------------------------------------------------
static Loaded *find(const ZipEntry *e) {
    for (int i = 0; i < SOUNDS; i++) if (g_sound[i].state && g_sound[i].text == e->text && g_sound[i].end == e->end) return &g_sound[i];
    return NULL;
}
static void drop(Loaded *l) {
    heap_give(l->data);
    g_kb -= kb(l->size);
    memset(l, 0, sizeof *l);
}
static Loaded *oldest(void) {                    // of those that nobody plays
    Loaded *o = NULL;
    for (int i = 0; i < SOUNDS; i++) if (g_sound[i].state == THERE && !g_sound[i].players && (!o || g_sound[i].used < o->used)) o = &g_sound[i];
    return o;
}
static void keep_less(uint32_t most_kb) {        // of those that nobody plays
    uint32_t idle = 0;
    for (int i = 0; i < SOUNDS; i++) if (g_sound[i].state == THERE && !g_sound[i].players) idle += kb(g_sound[i].size);
    for (Loaded *o; idle > most_kb && (o = oldest()); ) { idle -= kb(o->size); drop(o); }
}
static bool give_way(void) {                     // somebody has no memory left
    if (pthread_mutex_trylock(&g_lock)) return false;
    const bool some = oldest() != NULL;
    keep_less(0);
    pthread_mutex_unlock(&g_lock);
    return some;
}
static Loaded *make(const ZipEntry *e) {         // NULL: too many are playing
    Loaded *l = NULL;
    while (g_kb + kb(e->size) > MOST_KB) { Loaded *o = oldest(); if (!o) return NULL; drop(o); }
    for (int i = 0; i < SOUNDS && !l; i++) if (!g_sound[i].state) l = &g_sound[i];
    if (!l) for (int i = 0; i < SOUNDS && !l; i++) if (g_sound[i].state == FAILED && !g_sound[i].players) l = &g_sound[i];
    if (!l && (l = oldest())) drop(l);
    if (!l) return NULL;
    *l = (Loaded){ .text = e->text, .end = e->end, .state = IS_READ, .size = e->size, .used = plat_ms() };
    g_kb += kb(e->size);
    return l;
}

// ---- reading -------------------------------------------------------------------------------------------------------------------
static uint8_t *read_all(PackedFile *f) {
    uint8_t *data = heap_take(f->entry->size);
    if (data && !packed_read_all(f, data)) { heap_give(data); data = NULL; }
    return data;
}
static void is_there(Loaded *l, uint8_t *data) { // (under the lock)
    l->data = data;
    l->state = data ? THERE : FAILED;
    l->used = plat_ms();
    if (!data) { g_kb -= kb(l->size); l->size = 0; }
}
static void *read_loops(void *unused) {
    (void)unused;
    plat_thread_is(THREAD_OF_THE_GAME);
    pthread_mutex_lock(&g_lock);
    for (;;) {
        Loaded *l = NULL;
        for (int i = 0; i < SOUNDS; i++) if (g_sound[i].state == WAITS && (!l || g_sound[i].used < l->used)) l = &g_sound[i];
        if (!l) { pthread_cond_wait(&g_work, &g_lock); continue; }
        PackedFile *f = l->file;
        l->file = NULL;
        l->state = IS_READ;                      // (nobody else touches it from now on)
        pthread_mutex_unlock(&g_lock);
        const uint64_t begun = plat_ms();
        uint8_t *data = read_all(f);
        const uint32_t ms = (uint32_t)(plat_ms() - begun);
        packed_done(f);
        pthread_mutex_lock(&g_lock);
        is_there(l, data);
        g_count.read++;
        g_count.ms += ms;
        if (!data) LOGW("sound", "%s%s can't be read", packed_text(l->text), packed_text(l->end));
    }
    return NULL;
}
static bool reader_runs(void) {
    if (g_runs) return true;
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, STACK);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    g_runs = pthread_create(&t, &a, read_loops, NULL) == 0;
    pthread_attr_destroy(&a);
    return g_runs;
}

// ---- the game opens and closes a sound -----------------------------------------------------------------------------------------
static bool is_loop(const ZipEntry *e) { return strstr(packed_text(e->end), "loop") || strstr(packed_text(e->text), "loop") || strstr(packed_text(e->text), "amb_"); }

static int play_from(Sound *s, Loaded *l) {      // (under the lock)
    Wav *w = heap_take(sizeof *w);
    InMemory *m = heap_take(sizeof *m);
    if (w && m) {
        *m = (InMemory){ 0, l->size, l->data };
        if (g_wav_init(w, g_read, g_seek, NULL, m, 0, 0)) { s->wav = w; l->players++; l->used = plat_ms(); return 1; }
    }
    heap_give(w);
    heap_give(m);
    s->wav = NULL;
    return 0;
}
static int silent_until(Sound *s, Loaded *l) {   // (under the lock)
    if (g_n_silent == SOUNDS) return 0;
    g_silent[g_n_silent].sound = s;
    g_silent[g_n_silent++].of = l;
    s->wav = NULL;
    l->players++;
    return 1;
}
static int open_sound(Sound *s) {
    PackedFile *f = s ? s->file : NULL;
    if (!packed_is(f) || f->entry->method != DEFLATED || f->entry->size < SMALL) return g_open(s);
    const ZipEntry *e = f->entry;
    pthread_mutex_lock(&g_lock);
    Loaded *l = find(e);
    int ok = 0;
    if (l && l->state == THERE) { ok = play_from(s, l); g_count.shared++; }
    else if (l && l->state != FAILED) { ok = silent_until(s, l); g_count.waited++; }
    else if (!l && (l = make(e))) {
        if (is_loop(e) && reader_runs()) {       // the thread gets the game's file, and closes it
            l->file = f;
            l->state = WAITS;
            s->file = NULL;
            pthread_cond_signal(&g_work);
            ok = silent_until(s, l);
            g_count.waited++;
        } else {                                 // the music, or something that is said once: now
            pthread_mutex_unlock(&g_lock);
            uint8_t *data = read_all(f);
            pthread_mutex_lock(&g_lock);
            is_there(l, data);
            g_count.at_once++;
            if (data) ok = play_from(s, l);
        }
    } else if (!l) g_count.too_many++;
    pthread_mutex_unlock(&g_lock);
    return ok;
}
// The sound thread comes by at each channel all the time: is what it waits for there?
static void fill(void *all, Channel *c, int number) {
    if (g_n_silent) {
        uint32_t *lock = *(uint32_t **)((char *)all + 44) + number;
        g_channel_lock(lock);
        pthread_mutex_lock(&g_lock);
        for (int i = 0; c->sound && i < g_n_silent; i++) {
            Sound *s = c->sound;
            Loaded *l = g_silent[i].of;
            if (g_silent[i].sound != s || (l->state != THERE && l->state != FAILED)) continue;
            g_silent[i] = g_silent[--g_n_silent];
            l->players--;
            if (l->state == THERE && play_from(s, l) && (s->flags & SHOULD_PLAY)) s->flags = (s->flags & ~SHOULD_PLAY) | BEGIN;
            break;
        }
        pthread_mutex_unlock(&g_lock);
        g_channel_unlock(lock);
    }
    g_fill(all, c, number);
}
static int close_sound(Sound *s) {
    if (!s) return 1;                            // (as the game does; the kept start of its function can't jump there)
    if (g_n_silent && !s->wav) {
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < g_n_silent; i++) if (g_silent[i].sound == s) { g_silent[i].of->players--; g_silent[i] = g_silent[--g_n_silent]; break; }
        pthread_mutex_unlock(&g_lock);
    }
    if (s->wav && s->wav->from && s->wav->from->data) {
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < SOUNDS; i++) {
            if (g_sound[i].state != THERE || g_sound[i].data != s->wav->from->data) continue;
            g_sound[i].players--;
            g_sound[i].used = plat_ms();
            s->wav->from->data = NULL;           // (the game frees it otherwise)
            keep_less(spare_is_short() || heap_is_full() ? KEEP_SHORT_KB : KEEP_KB);
            break;
        }
        pthread_mutex_unlock(&g_lock);
    }
    return g_close(s);
}
SoundCount sounds_count(void) {
    pthread_mutex_lock(&g_lock);
    SoundCount c = g_count;
    memset(&g_count, 0, sizeof g_count);
    for (int i = 0; i < SOUNDS; i++) if (g_sound[i].state == THERE) { c.there++; c.players += (unsigned)g_sound[i].players; }
    c.kb = g_kb;
    pthread_mutex_unlock(&g_lock);
    return c;
}

// Everything that makes a noise has a number and a place, and when it moves (or the map does), the game goes through all of them, a thousand
// and more, to find it. In a frame that is done for a few. Here it is remembered where in the list the number was
typedef struct { uint32_t a[3], place[3], number; } Source;
typedef struct { const uintptr_t *functions; uint32_t a[2]; const Source *source; } Playing;
typedef struct { Playing **first, **last; uint32_t a; Playing **first_too, **last_too; uint32_t b[2]; Source **sources, **sources_end; } Player;
_Static_assert(offsetof(Player, sources) == 28 || sizeof(void *) != 4, "the game's layout");
static void put_source(Player *all, uint32_t number, const uint32_t place[3]) {
    enum { MOVED = 10, ROWS = 64 };              // MOVED: a place in the table of functions
    static struct { uint32_t number; int at; } known[ROWS];
    const int n = (int)(all->sources_end - all->sources), row = (int)(number % ROWS);
    int at = known[row].number == number ? known[row].at : n;
    if (at >= n || all->sources[at]->number != number) for (at = 0; at < n && all->sources[at]->number != number; ) at++;
    if (at == n) return;
    known[row].number = number;
    known[row].at = at;
    Source *s = all->sources[at];
    memcpy(s->place, place, sizeof s->place);
    for (int i = 0; i < 2; i++)
        for (Playing **p = i ? all->first_too : all->first; p != (i ? all->last_too : all->last); p++)
            if ((*p)->source == s) ((void (*)(Playing *, uint32_t, uint32_t, uint32_t))(*p)->functions[MOVED])(*p, s->place[0], s->place[1], s->place[2]);
}

#define OPEN 0x12ff038u
#define PUT_SOURCE 0x12f24c4u
#define CLOSE 0x12ff540u
#define FILL 0x12f5ad4u
#define WAV_INIT 0x12f6168u
#define MEMORY_READ 0x12fefacu
#define MEMORY_SEEK 0x12feff8u
#define LOCK 0x12ec354u
#define UNLOCK 0x12ec35cu
void sounds_apply(const SoModule *m) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { OPEN, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd014u, 0xe3a08000u } }, { CLOSE, { 0xe3500000u, 0x0a000028u, 0xe92d4830u, 0xe28db008u } },
        { PUT_SOURCE, { 0xe92d4df0u, 0xe28db018u, 0xe1a08000u, 0xe590001cu } },
        { FILL, { 0xe92d48f0u, 0xe28db010u, 0xe24dd010u, 0xe3510000u } },
        { MEMORY_READ, { 0xe92d4830u, 0xe28db008u, 0xe1a05000u, 0xe5900000u } }, { MEMORY_SEEK, { 0xe3520000u, 0x0a000008u, 0xe890000cu, 0xe0821001u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("patch", "sounds are read as the game does it: the library is not the one it was written for (%#x)", (unsigned)known[i].at);
            return;
        }
    g_wav_init = (int (*)(Wav *, void *, void *, void *, InMemory *, uint32_t, uint32_t))(m->base + WAV_INIT);
    g_read = (void *)(m->base + MEMORY_READ);
    g_seek = (void *)(m->base + MEMORY_SEEK);
    g_channel_lock = (void (*)(void *))(m->base + LOCK);
    g_channel_unlock = (void (*)(void *))(m->base + UNLOCK);
    g_open = (int (*)(Sound *))so_hook_keep(m->base + OPEN, (void *)open_sound);
    g_close = (int (*)(Sound *))so_hook_keep(m->base + CLOSE, (void *)close_sound);
    g_fill = (void (*)(void *, Channel *, int))so_hook_keep(m->base + FILL, (void *)fill);
    so_hook_arm(m->base + PUT_SOURCE, (void *)put_source);
    spare_when_empty(give_way);
    LOGI("patch", "sounds are read by a thread of their own, once for all that play them");
}
