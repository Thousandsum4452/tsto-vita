// The game's OpenAL imports. On the Vita they go to openal-soft, on the bench to a silent stand-in
// (src/platform/bench/fake_al.c). Functions with float arguments get softfp wrappers.
// Generated once from tools/imports_needed.txt; edit by hand from now on.
#include "sound_memory.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include "../core/work.h"
#include "../platform/platform.h"

void alBufferData(unsigned, int, const void*, int, int);
void alGetBufferi(unsigned, int, int*);
void alDeleteBuffers(int, const unsigned*);
void alDeleteSources(int, const unsigned*);
void alDistanceModel(int);
void alGenBuffers(int, unsigned*);
void alGenSources(int, unsigned*);
int alGetError(void);
void alGetListener3f(int, float*, float*, float*);
void alGetSourcef(unsigned, int, float*);
void alGetSourcefv(unsigned, int, float*);
void alGetSourcei(unsigned, int, int*);
const char* alGetString(int);
void alGetListenerf(int, float*);
void alListener3f(int, float, float, float);
SFP static void sfp_alListener3f(int a0, float a1, float a2, float a3) { alListener3f(a0, a1, a2, a3); }
void alListenerf(int, float);
SFP static void sfp_alListenerf(int a0, float a1) { alListenerf(a0, a1); }
void alListenerfv(int, const float*);
void alSource3f(unsigned, int, float, float, float);
SFP static void sfp_alSource3f(unsigned a0, int a1, float a2, float a3, float a4) { alSource3f(a0, a1, a2, a3, a4); }
void alSourcePause(unsigned);
void alSourcePlay(unsigned);
void alSourceQueueBuffers(unsigned, int, const unsigned*);
void alSourceRewind(unsigned);
void alSourceStop(unsigned);
void alSourceUnqueueBuffers(unsigned, int, unsigned*);
void alSourcef(unsigned, int, float);
SFP static void sfp_alSourcef(unsigned a0, int a1, float a2) { alSourcef(a0, a1, a2); }
void alSourcei(unsigned, int, int);
unsigned char alcCloseDevice(void*);
void* alcCreateContext(void*, const int*);
void alcDestroyContext(void*);
void* alcGetCurrentContext(void);
unsigned char alcMakeContextCurrent(void*);
void* alcOpenDevice(const char*);
void alcProcessContext(void*);
void alcSuspendContext(void*);

static void buffer_data(unsigned buffer, int format, const void *data, int size, int rate) {
    uint64_t begun = work_begin();
    alBufferData(buffer, format, data, size, rate);
    int there = 0;
    alGetBufferi(buffer, 0x2004 /* AL_SIZE */, &there);
    if (size > 0 && !there) {                    // the game starts the sound again then, and again: see sound_memory.c
        static unsigned times;
        const SoundMemory m = sound_memory();
        times++;
        if (!(times & (times - 1))) LOGE("sound", "a sound of %d KB was refused (%u times by now; the sounds have %u KB, and %u KB from elsewhere)", size >> 10, times, (unsigned)(m.used >> 10), (unsigned)(m.elsewhere >> 10));
        if (!work_is_main_thread()) plat_sleep_ms(100);                     // (its own thread: then not as fast as the card can)
    }
    work_end(WORK_SOUNDS, begun, size > 0 ? (size_t)size : 0);
}

// The log says whether the sound came up: silence has no other sign
static void *open_device(const char *name) {
    void *d = alcOpenDevice(name);
    if (d) LOGI("sound", "the sound device is open");
    else LOGE("sound", "the sound device could not be opened: no sound");
    return d;
}
// The library makes 256 voices at once, 8 MB of them. No more than a few dozen sounds are ever played together; should there be more, it makes more itself
void AllocateVoices(void *context, int voices, int sends) __attribute__((weak));
static void *create_context(void *device, const int *how) {
    enum { VOICES = 48 };
    void *c = alcCreateContext(device, how);
    if (c && AllocateVoices) AllocateVoices(c, VOICES, 0);                    // (nothing plays yet, so nobody looks at them)
    return c;
}
static void play(unsigned source) {
    static bool told;
    if (!told) {
        float volume = 0, master = 0;
        alGetSourcef(source, 0x100a /* AL_GAIN */, &volume);
        alGetListenerf(0x100a, &master);
        LOGI("sound", "the first sound plays (its volume %.2f, of all %.2f; it may still fade in)", (double)volume, (double)master);
        told = true;
    }
    alSourcePlay(source);
}

const SymEntry g_al_syms[] = {
    SYM_AS("alBufferData", buffer_data),
    SYM(alDeleteBuffers),
    SYM(alDeleteSources),
    SYM(alDistanceModel),
    SYM(alGenBuffers),
    SYM(alGenSources),
    SYM(alGetError),
    SYM(alGetListener3f),
    SYM(alGetSourcef),
    SYM(alGetSourcefv),
    SYM(alGetSourcei),
    SYM(alGetString),
    SYM_AS("alListener3f", sfp_alListener3f),
    SYM_AS("alListenerf", sfp_alListenerf),
    SYM(alListenerfv),
    SYM_AS("alSource3f", sfp_alSource3f),
    SYM(alSourcePause),
    SYM_AS("alSourcePlay", play),
    SYM(alSourceQueueBuffers),
    SYM(alSourceRewind),
    SYM(alSourceStop),
    SYM(alSourceUnqueueBuffers),
    SYM_AS("alSourcef", sfp_alSourcef),
    SYM(alSourcei),
    SYM(alcCloseDevice),
    SYM_AS("alcCreateContext", create_context),
    SYM(alcDestroyContext),
    SYM(alcGetCurrentContext),
    SYM(alcMakeContextCurrent),
    SYM_AS("alcOpenDevice", open_device),
    SYM(alcProcessContext),
    SYM(alcSuspendContext),
    SYM_END
};
