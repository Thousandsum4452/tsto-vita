#include "fmt.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static bool is_flag(char c) { return c == '-' || c == '+' || c == ' ' || c == '#' || c == '0' || c == '\'' || c == '*' || c == '.' || c == '$' || (c >= '0' && c <= '9'); }

// One conversion's length modifier: kind 0 none/other, 1 z or t (drop), 2 j (-> ll), 3 hh
static int modifier(const char *p, int *len) {
    if (p[0] == 'h' && p[1] == 'h') { *len = 2; return 3; }
    if (p[0] == 'z' || p[0] == 't') { *len = 1; return 1; }
    if (p[0] == 'j') { *len = 1; return 2; }
    *len = 0;
    return 0;
}

static bool needs_fix(const char *f) {
    for (const char *p = strchr(f, '%'); p; p = strchr(p + 1, '%')) {
        const char *q = p + 1;
        if (*q == '%') { p = q; continue; }
        while (is_flag(*q)) q++;
        int len;
        if (modifier(q, &len)) return true;
    }
    return false;
}

const char *fmt_printf(const char *fmt, char *buf, size_t n) {
    if (!fmt || !needs_fix(fmt)) return fmt;
    size_t o = 0;
    for (const char *p = fmt; *p && o + 4 < n;) {
        if (*p != '%') { buf[o++] = *p++; continue; }
        buf[o++] = *p++;
        if (*p == '%') { buf[o++] = *p++; continue; }
        while (is_flag(*p) && o + 4 < n) buf[o++] = *p++;
        int len, kind = modifier(p, &len);
        if (kind == 2) { buf[o++] = 'l'; buf[o++] = 'l'; }
        else if (kind == 3) buf[o++] = 'h';
        p += len;
    }
    buf[o] = 0;
    return buf;
}

// ---- scanf -----------------------------------------------------------------------------------------
#define MAX_CONV 32

int fmt_vsscanf(const char *s, const char *fmt, va_list ap) {
    if (!needs_fix(fmt)) return vsscanf(s, fmt, ap);
    char nf[512];
    void *args[MAX_CONV] = {0};
    int temps[MAX_CONV];
    bool narrow[MAX_CONV] = {0};
    int nargs = 0;
    size_t o = 0;
    for (const char *p = fmt; *p && o + 4 < sizeof nf;) {
        if (*p != '%') { nf[o++] = *p++; continue; }
        nf[o++] = *p++;
        if (*p == '%') { nf[o++] = *p++; continue; }
        bool suppressed = *p == '*';
        while (is_flag(*p) && o + 4 < sizeof nf) nf[o++] = *p++;
        int len, kind = modifier(p, &len);
        if (kind == 2) { nf[o++] = 'l'; nf[o++] = 'l'; }
        p += len;
        // the remaining modifiers and the conversion itself
        while (*p == 'h' || *p == 'l' || *p == 'L' || *p == 'q') nf[o++] = *p++;
        char conv = *p;
        if (conv == '[') {                        // a character set: copy up to its closing ]
            nf[o++] = *p++;
            if (*p == '^') nf[o++] = *p++;
            if (*p == ']') nf[o++] = *p++;
            while (*p && *p != ']' && o + 2 < sizeof nf) nf[o++] = *p++;
        }
        if (*p) nf[o++] = *p++;
        if (suppressed) continue;
        if (nargs >= MAX_CONV) return -1;         // too many to rewrite safely
        args[nargs] = va_arg(ap, void *);
        if (kind == 3) {                          // %hh: read into an int, store one byte afterwards
            narrow[nargs] = true;
            temps[nargs] = 0;
        }
        nargs++;
    }
    nf[o] = 0;
    void *call[MAX_CONV];
    for (int i = 0; i < MAX_CONV; i++) call[i] = i < nargs && narrow[i] ? (void *)&temps[i] : args[i];
    int r = sscanf(s, nf, call[0], call[1], call[2], call[3], call[4], call[5], call[6], call[7], call[8], call[9],
                   call[10], call[11], call[12], call[13], call[14], call[15], call[16], call[17], call[18], call[19],
                   call[20], call[21], call[22], call[23], call[24], call[25], call[26], call[27], call[28], call[29],
                   call[30], call[31]);
    for (int i = 0; i < nargs && i < r; i++)
        if (narrow[i]) *(uint8_t *)args[i] = (uint8_t)temps[i];
    return r;
}
