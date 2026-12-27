/**
 * @file metrics.h
 * @brief Performans metrikleri veri yapıları ve raporlama arayüzü.
 *
 * Ölçülen metrikler (Ödev Bölüm 2.c):
 *  - Verim (Throughput: öğe/saniye)
 *  - Ortalama bekleme süreleri (ms)
 *  - İş parçacığı bloke olma süreleri (ms)
 *  - Kilitlenme (deadlock) sıklığı
 *  - CPU kullanımı (POSIX getrusage ile isteğe bağlı ek metrik)
 */

#ifndef METRICS_H
#define METRICS_H

#include "config.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>

/**
 * @brief Tek bir iş parçacığına ait performans sayaçları.
 */
typedef struct {
    char id[MAX_NAME_LEN];      /**< İş parçacığı kimliği */
    ThreadRole role;            /**< Üretici / Tüketici / Dönüştürücü */
    uint64_t items_produced;    /**< Üretilen toplam öğe sayısı */
    uint64_t items_consumed;    /**< Tüketilen toplam öğe sayısı */
    uint64_t wait_time_ns;      /**< Toplam bekleme süresi (ns) */
    uint64_t wait_events;       /**< Bekleme olayı sayısı */
    uint64_t blocked_time_ns;   /**< Tampon dolu/boş veya kilit nedeniyle bloke kalınan süre (ns) */
    uint64_t blocked_events;    /**< Bloke olma olayı sayısı */
    uint64_t lock_acquisitions; /**< Başarılı kilit alma sayısı */
    uint64_t contention_events; /**< Kilit çekişmesi (trylock başarısız) sayısı */
} ThreadMetrics;

/**
 * @brief Tüm simülasyona ait performans metrik yapısı.
 */
typedef struct {
    pthread_mutex_t lock;
    ThreadMetrics threads[MAX_THREADS];
    int thread_count;
    uint64_t start_ns;
    uint64_t end_ns;
    uint64_t deadlock_count;
    uint64_t first_deadlock_ns;
    bool has_deadlock;
    double cpu_user_sec;
    double cpu_sys_sec;
    bool has_cpu_usage;
} Metrics;

/**
 * @brief Metrik yapısını başlatır.
 */
void metrics_init(Metrics *m, const SimConfig *cfg, uint64_t start_ns);

/**
 * @brief Metrik mutex'ini yok eder.
 */
void metrics_destroy(Metrics *m);

/**
 * @brief Üretim sayacını artırır.
 */
void metrics_record_produce(Metrics *m, int thread_idx);

/**
 * @brief Tüketim sayacını artırır.
 */
void metrics_record_consume(Metrics *m, int thread_idx);

/**
 * @brief Bekleme/bloke ve çekişme ölçümlerini kaydeder.
 */
void metrics_record_wait(Metrics *m, int thread_idx, uint64_t wait_ns, bool was_blocked);

/**
 * @brief Kilit alma ve varsa çekişme olayını kaydeder.
 */
void metrics_record_lock(Metrics *m, int thread_idx, bool had_contention);

/**
 * @brief Kilit alınamadan iptal edilen bir çekişme (contention) olayını kaydeder.
 */
void metrics_record_contention(Metrics *m, int thread_idx);

/**
 * @brief Tespit edilen bir kilitlenme olayını kaydeder.
 */
void metrics_record_deadlock(Metrics *m, uint64_t now_ns);

/**
 * @brief Bitiş zaman damgasını ve CPU kullanımını örnekler.
 */
void metrics_finalize(Metrics *m);

/**
 * @brief Performans özetini belirtilen akışa (stdout veya dosya) yazdırır.
 */
void metrics_print_summary(const Metrics *m, FILE *out);

#endif /* METRICS_H */
