#pragma once
// The debug log: <data folder>/log.txt. Every line has the time since the start. On the bench the lines also go
// to the terminal. The log of the run before is kept as log-previous.txt, but only when that run did not end by
// itself (a crash, a freeze, closed with the PS button).
// Never log anything private (passwords, tokens).
#include <stdarg.h>

enum { LOG_DEBUG, LOG_INFO, LOG_WARN, LOG_ERROR };

void log_init(const char *path);
void log_close(void);
void log_set_level(int level);          // lines below this level are dropped (default LOG_INFO)
void log_write(int level, const char *tag, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void log_vwrite(int level, const char *tag, const char *fmt, va_list ap);
void log_flush(void);

#define LOGD(tag, ...) log_write(LOG_DEBUG, tag, __VA_ARGS__)
#define LOGI(tag, ...) log_write(LOG_INFO, tag, __VA_ARGS__)
#define LOGW(tag, ...) log_write(LOG_WARN, tag, __VA_ARGS__)
#define LOGE(tag, ...) log_write(LOG_ERROR, tag, __VA_ARGS__)
