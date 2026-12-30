#pragma once
// What the loader needs from the system under it. Two implementations:
//   src/platform/vita   the PS Vita (code memory through the kubridge plugin, vitaGL, ...)
//   src/platform/bench  32-bit ARM Linux run under qemu-arm on a PC: the same loader, shims and
//                       game code, without a screen, so start-up can be tested before the Vita.
// Everything else in src/ is shared and must not include Vita or Linux headers directly.
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

// ---- memory for the game's libraries ----------------------------------------------------------
// A library is mapped at a fixed address: its code range read+execute, its data ranges read+write.
// plat_code_write() can still write into a code range (loading, hooks); plat_flush_code() then
// makes the new instructions visible to the CPU. Ranges are page aligned (4 KB).
bool plat_map_code(uintptr_t addr, size_t size);
bool plat_map_data(uintptr_t addr, size_t size);
void plat_code_write(void *dst, const void *src, size_t n);
void plat_flush_code(void *addr, size_t n);
uintptr_t plat_image_area(void);          // first address for libraries (they follow each other)

// ---- memory when all else is used up (android/heap.c) ----------------------------------------------
// Straight from the system, for big blocks only. NULL: it has none, or needs the rest itself
void *plat_more_memory(size_t n);
size_t plat_memory_size(const void *p);   // 0: p isn't from there
bool plat_give_memory(void *p);           // false: the same

// ---- folders and time ---------------------------------------------------------------------------
void plat_photo_export(const char *path); // a picture into the console's Photos app, if it has one that takes it
const char *plat_data_dir(void);          // our folder: "ux0:data/tsto-vita" or the bench's folder
uint64_t plat_ms(void);                   // monotonic milliseconds
uint64_t plat_us(void);                   // monotonic microseconds
int64_t plat_realtime_us(void);           // wall clock, microseconds since 1970 (UTC)
int32_t plat_utc_offset_s(void);          // the console's time zone (+ daylight saving), seconds east of UTC
void plat_sleep_ms(unsigned ms);
void plat_wait_for_screen(void);          // until the screen begins with its next picture (60 a second)
bool plat_is_bench(void);

// ---- plain files --------------------------------------------------------------------------------------
// Straight to the system. On a Vita with a big memory card every look-up of a path costs 5 to 10 ms (the 0.2.2
// and 0.2.3 logs), and the C library's open() does two of them; these do one.
int plat_open(const char *path, bool write);             // a handle, or -1; write: an empty file is made
int plat_open_more(const char *path);                    // to read and to write what is there already; an empty file is made if there is none
int plat_read(int h, void *buf, size_t n);               // bytes read; 0 at the end, -1 on an error
int plat_read_at(int h, void *buf, size_t n, int64_t offset);    // the same from a place of its own; the position stays
int plat_write(int h, const void *buf, size_t n);
bool plat_seek(int h, int64_t offset);                   // from the start
int64_t plat_size(int h);                                // the file's size; the position goes back to the start
void plat_close(int h);
// What a struct dirent from readdir() is, without another look-up: 1 a folder, 2 a file, 0 it doesn't say
int plat_dirent_type(const void *dirent);

// ---- system ----------------------------------------------------------------------------------------
uint32_t plat_thread_id(void);
// Each thread says once what it is there for. The Vita gives a core to whoever is more urgent; threads that are equally urgent wait until the other one is
// done. So the one that draws comes first, and a save of the town, seconds of work, can't stand in its way
typedef enum { THREAD_DRAWS, THREAD_HAND, THREAD_OF_THE_GAME, THREAD_HELPS } ThreadKind;
void plat_thread_is(ThreadKind kind);
void plat_random(void *buf, size_t n);    // unpredictable bytes
bool plat_disk_space(const char *host_path, uint64_t *total, uint64_t *avail);
void plat_exit(int code) __attribute__((noreturn));
// The app's page on the home screen gets the files in this folder (setup/livearea.c). Negative: the system's error, and it stays as it was
int plat_home_page(const char *dir);
int plat_app_stamp(void);                 // another number after the app was installed anew

// ---- crashes ---------------------------------------------------------------------------------------
// On a crash: the fault address, registers and the game functions on the stack go to the log
// (crash_report() in src/core/crash.c), then the app ends.
void plat_install_crash_handler(void);
bool plat_readable(uintptr_t a);          // is there memory at a? (for crash reports)
uintptr_t plat_stack_end(uintptr_t sp);   // the top of the stack holding sp (0: unknown)
uintptr_t plat_stack_start(void);         // the lowest address of the stack of the thread that asks (0: unknown)
