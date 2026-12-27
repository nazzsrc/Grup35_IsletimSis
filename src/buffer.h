/**
 * @file buffer.h
 * @brief Mutex ve Semafor ile korunan sınırlı halka tampon (bounded ring buffer).
 */

#ifndef BUFFER_H
#define BUFFER_H

#include "config.h"
#include "deadlock.h"
#include "metrics.h"

#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdbool.h>

/**
 * @brief Paylaşılan sınırlı tampon yapısı.
 */
typedef struct {
    char name[MAX_NAME_LEN]; /**< Tampon adı (A, B, ...) */
    int index;               /**< Tampon dizin indeksi */
    int *items;              /**< Dairesel öğe dizisi */
    int capacity;            /**< Maksimum kapasite */
    int head;                /**< Çıkarma (okuma) indeksi */
    int tail;                /**< Ekleme (yazma) indeksi */
    int count;               /**< Anlık öğe sayısı */
    pthread_mutex_t mutex;   /**< Kritik bölge kilidi */
    sem_t empty;             /**< Boş yuva semaforu */
    sem_t full;              /**< Dolu yuva semaforu */
} SharedBuffer;

/**
 * @brief Tamponu ve senkronizasyon araçlarını başlatır.
 * @return Başarıda 0, hatada -1.
 */
int buffer_init(SharedBuffer *buf, const char *name, int index, int capacity);

/**
 * @brief Tampon belleğini ve senkronizasyon nesnelerini serbest bırakır.
 */
void buffer_destroy(SharedBuffer *buf);

/**
 * @brief Tampona bir tamsayı ekler. Tampon doluysa boş yuva açılana kadar bekler.
 * @return Başarıda 0, kapanış nedeniyle iptal edilirse -1.
 */
int buffer_push(SharedBuffer *buf, int value, int thread_idx, const char *thread_id,
                atomic_bool *running, DeadlockTracker *dt, Metrics *metrics,
                int *out_count);

/**
 * @brief Tampondan bir tamsayı çıkarır. Tampon boşsa veri gelene kadar bekler.
 * @return Başarıda 0, kapanış nedeniyle iptal edilirse -1.
 */
int buffer_pop(SharedBuffer *buf, int *out_value, int thread_idx, const char *thread_id,
               atomic_bool *running, DeadlockTracker *dt, Metrics *metrics,
               int *out_count);

/**
 * @brief Deney 3 (yapay deadlock modu) için bir tamponun mutex kilidini
 *        zaman aşımlı olarak almaya çalışır. Kilit alınırsa DeadlockTracker'a kaydeder.
 * @return Başarıda 0, kapanış nedeniyle çıkılırsa -1.
 */
int buffer_lock_timed(SharedBuffer *buf, int thread_idx, const char *thread_id,
                      atomic_bool *running, DeadlockTracker *dt, Metrics *metrics);

/**
 * @brief Deney 3 için alınan mutex kilidini bırakır ve DeadlockTracker'ı günceller.
 */
void buffer_unlock(SharedBuffer *buf, int thread_idx, const char *thread_id,
                   DeadlockTracker *dt);

#endif /* BUFFER_H */
