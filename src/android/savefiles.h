#pragma once
// The files the game writes itself, in its own folder and in files/save: answered from memory, and written to the card by a thread of
// their own (savefiles.c). Paths are host paths.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

bool sf_is(const char *host);                    // one of them?
FILE *sf_open(const char *host, const char *mode);           // as fopen(): NULL with errno
bool sf_close(FILE *f, int *result);             // false: not one of those that sf_open() gave for writing
int sf_remove(const char *host);                 // as unlink()
typedef enum { SF_NOT_KNOWN, SF_MISSING, SF_THERE } SfState;
SfState sf_ask(const char *host, uint64_t *size, int64_t *when);             // without a look at the card. when: seconds since 1970
void sf_changed(const char *host);               // someone else is about to work on it, or on this folder: first what is still to be written
void sf_leave(const char *host);                 // it is worked on in another way: nothing is remembered about it from now on
bool sf_flush(unsigned ms);                      // waits until all is on the card; false: that took longer
