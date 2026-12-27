/**
 * @file deadlock.h
 * @brief Bekleme Grafiği (Wait-for Graph) ve DFS döngü tespitine dayalı
 *        kilitlenme (deadlock) analiz ve izleme modülü.
 *
 * Tespit edilen durumlar (Ödev Bölüm 1.d):
 *  - Mutex seviyesinde döngüsel bekleme (ör. Deney 3: A->B vs B->A kilit sırası)
 *  - Tampon dolu/boş seviyesinde döngüsel bekleme (ör. Deney 5: A>C>B ve B>C>A)
 *  - Bloke olmuş iş parçacıkları ve bekleme süreleri
 *  - Kaynak çekişmesi (resource contention) özeti
 */

#ifndef DEADLOCK_H
#define DEADLOCK_H

#include "config.h"
#include "metrics.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

/**
 * @brief İş parçacığının bekleyebileceği kaynak türü.
 */
typedef enum {
    WAIT_NONE = 0,       /**< Beklemiyor (çalışıyor veya uyuyor) */
    WAIT_MUTEX,          /**< Bir tamponun mutex kilidini bekliyor */
    WAIT_BUF_EMPTY_SLOT, /**< Tampon dolu olduğu için boş yuva bekliyor (push) */
    WAIT_BUF_FULL_SLOT   /**< Tampon boş olduğu için veri bekliyor (pop) */
} WaitResourceType;

/**
 * @brief Her iş parçacığının canlı senkronizasyon durumu.
 */
typedef struct {
    char id[MAX_NAME_LEN];
    ThreadRole role;
    int in_buf_idx;              /**< Okuduğu tampon indeksi (-1 ise yok) */
    int out_buf_idx;             /**< Yazdığı tampon indeksi (-1 ise yok) */
    WaitResourceType wait_type;  /**< Şu an beklediği kaynak türü */
    int wait_buf_idx;            /**< Beklediği tampon indeksi (-1 ise yok) */
    uint64_t wait_start_ns;      /**< Beklemenin başladığı zaman damgası */
    uint32_t held_mutex_mask;    /**< Şu an tuttuğu tampon mutex bitmask'i */
} ThreadState;

#define MAX_RECENT_CYCLES 8

/**
 * @brief Aynı kilitlenmenin tekrar tekrar sayılmaması için döngü kaydı.
 */
typedef struct {
    char sig[640];
    uint64_t last_seen_ns; /**< Döngünün en son görüldüğü an */
} CycleHistoryEntry;

/**
 * @brief Kilitlenme izleyici (DeadlockTracker) veri yapısı.
 */
typedef struct {
    pthread_mutex_t lock;
    ThreadState threads[MAX_THREADS];
    int thread_count;
    char buffer_names[MAX_BUFFERS][MAX_NAME_LEN];
    int buffer_count;
    int mutex_owner[MAX_BUFFERS];    /**< Her tampon mutex'inin sahibi (-1 ise boş) */
    int check_interval_ms;           /**< İzleme periyodu (ms) */
    int stall_threshold_ms;          /**< Tampon bazlı bekleme eşiği (ms) */
    atomic_bool *running;            /**< Ana simülasyon çalışma bayrağı */
    Metrics *metrics;                /**< Kilitlenme sayacını güncellemek için */
    CycleHistoryEntry recent_cycles[MAX_RECENT_CYCLES]; /**< Çoklu döngü spam önleme */
    int recent_cycle_count;
    int recent_cycle_next;
    int checks_performed;            /**< Yapılan toplam kontrol sayısı */
} DeadlockTracker;

/**
 * @brief İzleyici yapısını başlatır.
 */
void deadlock_init(DeadlockTracker *dt, const SimConfig *cfg,
                   atomic_bool *running, Metrics *metrics);

/**
 * @brief İzleyici kaynaklarını serbest bırakır.
 */
void deadlock_destroy(DeadlockTracker *dt);

/**
 * @brief İş parçacığının bir kaynağı beklemeye başladığını bildirir.
 */
void deadlock_set_wait(DeadlockTracker *dt, int thread_idx,
                       WaitResourceType type, int buf_idx);

/**
 * @brief İş parçacığının bekleme durumunu temizler.
 */
void deadlock_clear_wait(DeadlockTracker *dt, int thread_idx);

/**
 * @brief İş parçacığının bir tampon mutex kilidini aldığını bildirir.
 */
void deadlock_set_mutex_owner(DeadlockTracker *dt, int thread_idx, int buf_idx);

/**
 * @brief İş parçacığının bir tampon mutex kilidini bıraktığını bildirir.
 */
void deadlock_clear_mutex_owner(DeadlockTracker *dt, int thread_idx, int buf_idx);

/**
 * @brief İzleme (watchdog) iş parçacığı giriş fonksiyonu.
 */
void *deadlock_watchdog_thread(void *arg);

#endif /* DEADLOCK_H */
