/**
 * @file producer.h
 * @brief Üretici (producer) iş parçacığı veri yapıları ve giriş fonksiyonu.
 */

#ifndef PRODUCER_H
#define PRODUCER_H

#include "buffer.h"
#include "config.h"
#include "deadlock.h"
#include "metrics.h"

#include <stdatomic.h>
#include <stdbool.h>

/**
 * @brief Üretici ve tüketici iş parçacıklarına aktarılan ortak bağlam yapısı.
 */
typedef struct {
    int thread_idx;            /**< Metrik ve deadlock dizilerindeki indeks */
    const ThreadConfig *tcfg;  /**< Bu iş parçacığının yapılandırması */
    SharedBuffer *buffers;     /**< Tüm paylaşılan tamponların dizisi */
    int buffer_count;          /**< Toplam tampon sayısı */
    int in_buf_idx;            /**< Okuma tamponu indeksi (-1 ise yok) */
    int out_buf_idx;           /**< Yazma tamponu indeksi (-1 ise yok) */
    atomic_bool *running;      /**< Çalışmaya devam bayrağı */
    DeadlockTracker *deadlock; /**< Kilitlenme izleyici */
    Metrics *metrics;          /**< Performans metrikleri */
    bool deadlock_mode;        /**< true ise Deney 3 yapay kilitlenme modu */
} WorkerArgs;

/**
 * @brief Üretici iş parçacığı ana döngüsü.
 */
void *producer_thread(void *arg);

#endif /* PRODUCER_H */
