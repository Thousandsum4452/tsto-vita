#pragma once
// The files the game reads, read our way (readfile.c). What fopen() gives the game for them is one of these, which
// only looks like a FILE.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

FILE *rf_open(const char *host);                 // to read it; NULL: not there
FILE *rf_open_later(const char *host, uint32_t size);             // known to be there: the card is asked when something is read
FILE *rf_open_content(int id, const char *host, uint32_t size);   // a file of a content package: known to be there
FILE *rf_open_memory(const void *data, size_t n, bool give);      // give: closing it frees the data
FILE *rf_new(void);                              // an empty one in memory, to be written (and read)
size_t rf_write(FILE *f, const void *data, size_t n);
void *rf_take(FILE *f, size_t *size);            // what was written to it, for heap_give(); then rf_close(). NULL: there was no memory for all of it
bool rf_is(const FILE *f);                       // made by one of these, and not closed yet
int rf_close(FILE *f);

size_t rf_read(FILE *f, void *dst, size_t n);
int rf_getc(FILE *f);
int rf_ungetc(int c, FILE *f);
char *rf_gets(FILE *f, char *s, int n);
int rf_seek(FILE *f, long off, int whence);      // 0, or -1 for a place before the start
long rf_tell(FILE *f);
bool rf_eof(FILE *f);
bool rf_error(FILE *f);
void rf_clear(FILE *f);

// A content package's file, read by a thread of ours: beside the game, which has one place for all in each file that is open
typedef struct { int id; uint32_t size; char path[256]; } RfPackage;
bool rf_package(const FILE *f, RfPackage *p);    // which one is open there; false: none
bool rf_read_package(const RfPackage *p, uint32_t at, void *to, size_t n, bool keep);          // keep: somebody will want it again soon

void rf_forget(int id);                          // the file of that package has changed
void rf_in_play(void);                           // the loading is over: what is read from the packages stays in memory for a while from now on
bool rf_give_way(void);                          // gives that memory back; false: there was none

// What the memory card has cost since the start (for the log)
typedef struct { unsigned opens, reads, open_ms, read_ms, read_kb, ready_kb, ahead_kb; } CardTime;
CardTime rf_card_time(void);
