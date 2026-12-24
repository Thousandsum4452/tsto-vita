// Silent OpenAL stand-ins for the bench: every call succeeds; sources report "stopped" so the game
// never waits on a sound to end.
#include "fake.h"
#include <string.h>

static unsigned g_next = 1;
static int g_dev, g_ctx;
FakeAlStats g_fake_al;

void alGetBufferi(unsigned b, int p, int *v) { (void)b; (void)p; *v = 1; }
void alBufferData(unsigned b, int f, const void *d, int n, int r) { (void)b; (void)f; (void)d; (void)r; g_fake_al.bytes += (unsigned long)n; }
void alDeleteBuffers(int n, const unsigned *b) { (void)n; (void)b; }
void alDeleteSources(int n, const unsigned *s) { (void)n; (void)s; }
void alDistanceModel(int m) { (void)m; }
void alGenBuffers(int n, unsigned *b) { for (int i = 0; i < n; i++) b[i] = g_next++; }
void alGenSources(int n, unsigned *s) { for (int i = 0; i < n; i++) s[i] = g_next++; }
int alGetError(void) { return 0; }
void alGetListener3f(int p, float *a, float *b, float *c) { (void)p; *a = *b = *c = 0; }
void alGetListenerf(int p, float *v) { (void)p; *v = 0; }
void alGetSourcef(unsigned s, int p, float *v) { (void)s; (void)p; *v = 0; }
void alGetSourcefv(unsigned s, int p, float *v) { (void)s; (void)p; v[0] = v[1] = v[2] = 0; }
// Buffers queued on each source. The game takes back exactly as many as "processed" says, so this has
// to be the true number: a made-up large one kept its sound thread busy for minutes.
static int g_queued[4096];
static int queued(unsigned s) { return __atomic_load_n(&g_queued[s % 4096], __ATOMIC_ACQUIRE); }

void alGetSourcei(unsigned s, int p, int *v) {
    if (p == 0x1010) *v = 0x1014;                // AL_SOURCE_STATE -> AL_STOPPED
    else if (p == 0x1016) *v = queued(s);        // AL_BUFFERS_PROCESSED: everything queued has played
    else *v = 0;
}
const char *alGetString(int p) { (void)p; return "bench"; }
void alListener3f(int p, float a, float b, float c) { (void)p; (void)a; (void)b; (void)c; }
void alListenerf(int p, float v) { (void)p; (void)v; }
void alListenerfv(int p, const float *v) { (void)p; (void)v; }
void alSource3f(unsigned s, int p, float a, float b, float c) { (void)s; (void)p; (void)a; (void)b; (void)c; }
void alSourcePause(unsigned s) { (void)s; }
void alSourcePlay(unsigned s) { (void)s; g_fake_al.plays++; }
void alSourceQueueBuffers(unsigned s, int n, const unsigned *b) { (void)b; __atomic_add_fetch(&g_queued[s % 4096], n, __ATOMIC_ACQ_REL); }
void alSourceRewind(unsigned s) { (void)s; }
void alSourceStop(unsigned s) { (void)s; }
void alSourceUnqueueBuffers(unsigned s, int n, unsigned *b) {
    for (int i = 0; i < n; i++) b[i] = 0;
    if (n > 0 && queued(s) >= n) __atomic_sub_fetch(&g_queued[s % 4096], n, __ATOMIC_ACQ_REL);
}
void alSourcef(unsigned s, int p, float v) { (void)s; (void)p; (void)v; }
void alSourcei(unsigned s, int p, int v) { (void)s; (void)p; (void)v; }
unsigned char alcCloseDevice(void *d) { (void)d; return 1; }
void *alcCreateContext(void *d, const int *a) { (void)d; (void)a; return &g_ctx; }
void alcDestroyContext(void *c) { (void)c; }
void *alcGetCurrentContext(void) { return &g_ctx; }
unsigned char alcMakeContextCurrent(void *c) { (void)c; return 1; }
void *alcOpenDevice(const char *n) { (void)n; return &g_dev; }
void alcProcessContext(void *c) { (void)c; }
void alcSuspendContext(void *c) { (void)c; }
