/**
 * @file utils.c
 * @brief Ortak yardımcı fonksiyonların (zamanlama, loglama, metin işleme) uygulaması.
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "utils.h"

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Global loglayıcı durumu */
static struct {
    pthread_mutex_t mutex;   /**< Log satırlarının birbirine karışmasını önleyen kilit */
    FILE *file;              /**< İsteğe bağlı log dosyası işaretçisi */
    bool quiet_stdout;       /**< Sessiz terminal modu (benchmark I/O yükünü azaltır) */
    uint64_t start_ns;       /**< Simülasyon başlangıç zaman damgası */
    bool initialized;        /**< Başlatılma durumu */
} g_logger = {
    .mutex = PTHREAD_MUTEX_INITIALIZER,
    .file = NULL,
    .quiet_stdout = false,
    .start_ns = 0,
    .initialized = false
};

static const char *log_level_tag(LogLevel level) {
    switch (level) {
        case LOG_INFO:     return "BILGI";
        case LOG_PRODUCE:  return "URETIM";
        case LOG_CONSUME:  return "TUKETIM";
        case LOG_LOCK:     return "KILIT";
        case LOG_WAIT:     return "BEKLEME";
        case LOG_DEADLOCK: return "DEADLOCK";
        case LOG_WARN:     return "UYARI";
        case LOG_ERROR:    return "HATA";
        default:           return "DIGER";
    }
}

uint64_t time_now_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

double time_elapsed_sec(uint64_t start_ns) {
    uint64_t now = time_now_ns();
    if (now < start_ns) {
        return 0.0;
    }
    return (double)(now - start_ns) / 1e9;
}

double ns_to_ms(uint64_t ns) {
    return (double)ns / 1e6;
}

void sleep_ms(int ms) {
    if (ms <= 0) {
        return;
    }
    struct timespec req;
    struct timespec rem;
    req.tv_sec = ms / 1000;
    req.tv_nsec = (long)(ms % 1000) * 1000000L;

    /* Sinyal kesilirse kalan süreyi tamamlamaya devam et */
    while (nanosleep(&req, &rem) == -1 && errno == EINTR) {
        req = rem;
    }
}

void make_abs_timeout_ms(struct timespec *ts, int timeout_ms) {
    clock_gettime(CLOCK_REALTIME, ts);
    ts->tv_sec += timeout_ms / 1000;
    ts->tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
    if (ts->tv_nsec >= 1000000000L) {
        ts->tv_sec += 1;
        ts->tv_nsec -= 1000000000L;
    }
}

int logger_init(const char *log_file_path, bool quiet_stdout, uint64_t start_ns) {
    pthread_mutex_lock(&g_logger.mutex);
    g_logger.quiet_stdout = quiet_stdout;
    g_logger.start_ns = start_ns;
    g_logger.file = NULL;

    if (log_file_path != NULL && log_file_path[0] != '\0') {
        g_logger.file = fopen(log_file_path, "w");
        if (g_logger.file == NULL) {
            pthread_mutex_unlock(&g_logger.mutex);
            return -1;
        }
    }

    g_logger.initialized = true;
    pthread_mutex_unlock(&g_logger.mutex);
    return 0;
}

void logger_close(void) {
    pthread_mutex_lock(&g_logger.mutex);
    if (g_logger.file != NULL) {
        fflush(g_logger.file);
        fclose(g_logger.file);
        g_logger.file = NULL;
    }
    g_logger.initialized = false;
    pthread_mutex_unlock(&g_logger.mutex);
}

void logger_log(LogLevel level, const char *thread_name, const char *fmt, ...) {
    pthread_mutex_lock(&g_logger.mutex);
    bool write_stdout = true;
    if (g_logger.quiet_stdout) {
        write_stdout = (level == LOG_INFO ||
                        level == LOG_DEADLOCK ||
                        level == LOG_WARN ||
                        level == LOG_ERROR);
    }
    bool write_file = (g_logger.file != NULL);
    uint64_t start_ns = g_logger.start_ns;
    pthread_mutex_unlock(&g_logger.mutex);

    /* Ne dosyaya ne de terminale yazılacaksa formatlama maliyetinden kaçın */
    if (!write_stdout && !write_file) {
        return;
    }

    char message[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);

    double elapsed = (start_ns > 0) ? time_elapsed_sec(start_ns) : 0.0;
    const char *tag = log_level_tag(level);
    const char *who = (thread_name != NULL) ? thread_name : "SISTEM";

    pthread_mutex_lock(&g_logger.mutex);
    if (write_stdout) {
        FILE *stream = (level == LOG_ERROR) ? stderr : stdout;
        fprintf(stream, "[%07.3fs] [%-8s] [%-6s] %s\n", elapsed, tag, who, message);
        fflush(stream);
    }
    if (g_logger.file != NULL) {
        fprintf(g_logger.file, "[%07.3fs] [%-8s] [%-6s] %s\n", elapsed, tag, who, message);
    }
    pthread_mutex_unlock(&g_logger.mutex);
}

void strip_inline_comment(char *s) {
    if (s == NULL) {
        return;
    }
    char *pos = strstr(s, "//");
    if (pos != NULL) {
        *pos = '\0';
    }
}

char *str_trim(char *s) {
    if (s == NULL) {
        return NULL;
    }
    while (*s != '\0' && isspace((unsigned char)*s)) {
        s++;
    }
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
    return s;
}
