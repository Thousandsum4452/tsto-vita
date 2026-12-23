#pragma once
// Writing a crash report to the log: where it happened in the game (library!function+offset), the
// registers, and the game's functions found on the stack (a heuristic backtrace).
#include <stdint.h>

typedef struct { uint32_t r[16]; uint32_t cpsr; uint32_t fault_addr; const char *what; } CrashInfo;
void crash_report(const CrashInfo *c);
