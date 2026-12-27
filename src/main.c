/**
 * @file main.c
 * @brief Programın giriş noktası: CLI argümanlarını işler, yapılandırmayı yükler,
 *        tamponları ve iş parçacıklarını başlatır, süre sonunda performans
 *        raporunu üretip kaynakları temizler.
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "buffer.h"
#include "common/utils.h"
#include "config.h"
#include "consumer.h"
#include "deadlock.h"
#include "metrics.h"
#include "producer.h"

#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static atomic_bool g_running = true;
static volatile sig_atomic_t g_stop_signal = 0;

static void handle_signal(int sig) {
    (void)sig;
    g_stop_signal = 1;
}

static void print_usage(const char *prog) {
    printf("Kullanim: %s <yapilandirma_dosyasi> [secenekler]\n\n", prog);
    printf("Secenekler:\n");
    printf("  --log <dosya>          Tum olay loglarini belirtilen dosyaya yazar\n");
    printf("  --summary-file <dosya> Performans raporunu belirtilen dosyaya da yazar\n");
    printf("  --quiet                Yuksek frekansli loglari terminale basmaz (benchmark)\n");
    printf("  --deadlock-mode        Deney 3 icin zit kilit siralamasiyla yapay deadlock olusturur\n");
    printf("  -h, --help             Bu yardim mesajini gosterir\n");
}

int main(int argc, char *argv[]) {
    const char *cfg_path = NULL;
    const char *log_path = NULL;
    const char *summary_path = NULL;
    bool quiet_stdout = false;
    bool deadlock_mode = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            return 0;
        } else if (strcmp(argv[i], "--quiet") == 0) {
            quiet_stdout = true;
        } else if (strcmp(argv[i], "--deadlock-mode") == 0) {
            deadlock_mode = true;
        } else if (strcmp(argv[i], "--log") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Hata: '--log' secenegi icin dosya adi belirtilmedi.\n");
                return 1;
            }
            log_path = argv[++i];
        } else if (strcmp(argv[i], "--summary-file") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Hata: '--summary-file' secenegi icin dosya adi belirtilmedi.\n");
                return 1;
            }
            summary_path = argv[++i];
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "Hata: Bilinmeyen secenek '%s'\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        } else if (cfg_path == NULL) {
            cfg_path = argv[i];
        } else {
            fprintf(stderr, "Hata: Birden fazla yapilandirma dosyasi verildi.\n");
            return 1;
        }
    }

    if (cfg_path == NULL) {
        fprintf(stderr, "Hata: Yapilandirma dosyasi belirtilmedi.\n");
        print_usage(argv[0]);
        return 1;
    }

    SimConfig cfg;
    char err_buf[256];
    if (config_load(cfg_path, &cfg, err_buf, sizeof(err_buf)) != 0) {
        fprintf(stderr, "Yapilandirma hatasi (%s): %s\n", cfg_path, err_buf);
        return 1;
    }

    if (deadlock_mode && cfg.buffer_count < 2) {
        fprintf(stderr, "Uyari: --deadlock-mode en az 2 tampon gerektirir (normal modda calisacak).\n");
        deadlock_mode = false;
    }

    config_print(&cfg);

    /* CTRL+C ve SIGTERM için temiz kapanış işleyicileri (POSIX sigaction) */
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    uint64_t start_ns = time_now_ns();
    if (logger_init(log_path, quiet_stdout, start_ns) != 0) {
        fprintf(stderr, "Hata: Log dosyasi acilamadi: %s\n", log_path);
        return 1;
    }

    logger_log(LOG_INFO, "SISTEM", "Simulasyon baslatildi (dosya=%s, sure=%d sn, deadlock_modu=%s)",
               cfg_path, cfg.duration_sec, deadlock_mode ? "ACIK" : "KAPALI");

    /* Tamponları oluştur */
    SharedBuffer buffers[MAX_BUFFERS];
    int initialized_bufs = 0;
    for (int i = 0; i < cfg.buffer_count; i++) {
        if (buffer_init(&buffers[i], cfg.buffers[i].name, i, cfg.buffers[i].capacity) != 0) {
            fprintf(stderr, "Hata: Tampon '%s' baslatilamadi.\n", cfg.buffers[i].name);
            for (int j = 0; j < initialized_bufs; j++) {
                buffer_destroy(&buffers[j]);
            }
            logger_close();
            return 1;
        }
        initialized_bufs++;
    }

    Metrics metrics;
    metrics_init(&metrics, &cfg, start_ns);

    DeadlockTracker deadlock;
    deadlock_init(&deadlock, &cfg, &g_running, &metrics);

    /* Kilitlenme izleyici (watchdog) iş parçacığını başlat */
    pthread_t watchdog_tid;
    if (pthread_create(&watchdog_tid, NULL, deadlock_watchdog_thread, &deadlock) != 0) {
        fprintf(stderr, "Hata: Deadlock izleme is parcacigi olusturulamadi.\n");
        deadlock_destroy(&deadlock);
        metrics_destroy(&metrics);
        for (int j = 0; j < initialized_bufs; j++) {
            buffer_destroy(&buffers[j]);
        }
        logger_close();
        return 1;
    }

    /* Üretici / tüketici iş parçacıklarını başlat */
    pthread_t worker_tids[MAX_THREADS];
    WorkerArgs worker_args[MAX_THREADS];
    int created_threads = 0;

    for (int i = 0; i < cfg.thread_count; i++) {
        WorkerArgs *wa = &worker_args[i];
        memset(wa, 0, sizeof(WorkerArgs));
        wa->thread_idx = i;
        wa->tcfg = &cfg.threads[i];
        wa->buffers = buffers;
        wa->buffer_count = cfg.buffer_count;
        wa->in_buf_idx = config_find_buffer(&cfg, cfg.threads[i].input_buffer);
        wa->out_buf_idx = config_find_buffer(&cfg, cfg.threads[i].output_buffer);
        wa->running = &g_running;
        wa->deadlock = &deadlock;
        wa->metrics = &metrics;
        wa->deadlock_mode = deadlock_mode;

        void *(*entry)(void *) = (cfg.threads[i].role == THREAD_PRODUCER)
                                     ? producer_thread
                                     : consumer_thread;
        if (pthread_create(&worker_tids[i], NULL, entry, wa) != 0) {
            fprintf(stderr, "Hata: '%s' is parcacigi olusturulamadi.\n", cfg.threads[i].id);
            atomic_store(&g_running, false);
            break;
        }
        created_threads++;
    }

    /* Belirlenen çalışma süresi boyunca bekle (sinyallere hızlı tepki için 100ms dilimler) */
    int total_slices = cfg.duration_sec * 10;
    for (int s = 0; s < total_slices && !g_stop_signal && atomic_load(&g_running); s++) {
        sleep_ms(100);
    }

    atomic_store(&g_running, false);
    logger_log(LOG_INFO, "SISTEM", "Sure doldu, is parcaciklari sonlandiriliyor...");

    for (int i = 0; i < created_threads; i++) {
        pthread_join(worker_tids[i], NULL);
    }
    pthread_join(watchdog_tid, NULL);

    metrics_finalize(&metrics);
    metrics_print_summary(&metrics, stdout);

    if (summary_path != NULL && summary_path[0] != '\0') {
        FILE *sf = fopen(summary_path, "w");
        if (sf != NULL) {
            metrics_print_summary(&metrics, sf);
            fclose(sf);
            printf("Ozet raporu kaydedildi: %s\n", summary_path);
        } else {
            fprintf(stderr, "Uyari: Ozet dosyasi acilamadi: %s\n", summary_path);
        }
    }

    deadlock_destroy(&deadlock);
    metrics_destroy(&metrics);
    for (int i = 0; i < initialized_bufs; i++) {
        buffer_destroy(&buffers[i]);
    }
    logger_close();

    return 0;
}
