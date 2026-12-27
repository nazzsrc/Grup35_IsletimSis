/**
 * @file buffer.c
 * @brief Mutex + Semafor tabanlı sınırlı halka tampon uygulaması.
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "buffer.h"
#include "common/utils.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define SEM_WAIT_SLICE_MS 100

int buffer_init(SharedBuffer *buf, const char *name, int index, int capacity) {
    memset(buf, 0, sizeof(SharedBuffer));
    snprintf(buf->name, MAX_NAME_LEN, "%s", name);
    buf->index = index;
    buf->capacity = capacity;
    buf->items = (int *)calloc((size_t)capacity, sizeof(int));
    if (buf->items == NULL) {
        return -1;
    }

    if (pthread_mutex_init(&buf->mutex, NULL) != 0) {
        free(buf->items);
        buf->items = NULL;
        return -1;
    }
    if (sem_init(&buf->empty, 0, (unsigned int)capacity) != 0) {
        pthread_mutex_destroy(&buf->mutex);
        free(buf->items);
        buf->items = NULL;
        return -1;
    }
    if (sem_init(&buf->full, 0, 0) != 0) {
        sem_destroy(&buf->empty);
        pthread_mutex_destroy(&buf->mutex);
        free(buf->items);
        buf->items = NULL;
        return -1;
    }
    return 0;
}

void buffer_destroy(SharedBuffer *buf) {
    if (buf == NULL) {
        return;
    }
    sem_destroy(&buf->full);
    sem_destroy(&buf->empty);
    pthread_mutex_destroy(&buf->mutex);
    free(buf->items);
    buf->items = NULL;
}

static bool acquire_mutex_with_tracking(SharedBuffer *buf, int thread_idx,
                                        const char *thread_id,
                                        atomic_bool *running,
                                        DeadlockTracker *dt,
                                        Metrics *metrics,
                                        bool timed_mode) {
    bool contention = false;
    uint64_t wait_start = 0;
    if (pthread_mutex_trylock(&buf->mutex) != 0) {
        contention = true;
        wait_start = time_now_ns();
        deadlock_set_wait(dt, thread_idx, WAIT_MUTEX, buf->index);
        logger_log(LOG_WAIT, thread_id, "Tampon %s kilidi mesgul, bekleniyor", buf->name);

        if (!timed_mode) {
            pthread_mutex_lock(&buf->mutex);
        } else {
            /* Deadlock modunda kapanış anında uygulamanın asılı kalmaması için zaman aşımı */
            bool locked = false;
            while (atomic_load(running)) {
                struct timespec ts;
                make_abs_timeout_ms(&ts, 200);
                int rc = pthread_mutex_timedlock(&buf->mutex, &ts);
                if (rc == 0) {
                    locked = true;
                    break;
                }
                if (rc != ETIMEDOUT) {
                    deadlock_clear_wait(dt, thread_idx);
                    metrics_record_wait(metrics, thread_idx, time_now_ns() - wait_start, true);
                    metrics_record_contention(metrics, thread_idx);
                    return false;
                }
            }
            if (!atomic_load(running)) {
                /* Kilit tam kapanış anında alındıysa kilitli bırakmadan geri ver */
                if (locked) {
                    pthread_mutex_unlock(&buf->mutex);
                }
                deadlock_clear_wait(dt, thread_idx);
                metrics_record_wait(metrics, thread_idx, time_now_ns() - wait_start, true);
                metrics_record_contention(metrics, thread_idx);
                return false;
            }
        }
        deadlock_clear_wait(dt, thread_idx);
        metrics_record_wait(metrics, thread_idx, time_now_ns() - wait_start, true);
    }

    deadlock_set_mutex_owner(dt, thread_idx, buf->index);
    metrics_record_lock(metrics, thread_idx, contention);
    logger_log(LOG_LOCK, thread_id, "Tampon %s kilidini aldi", buf->name);
    return true;
}

static void release_mutex_with_tracking(SharedBuffer *buf, int thread_idx,
                                        const char *thread_id,
                                        DeadlockTracker *dt) {
    /* Log, kilit hâlâ bizdeyken yazılır. Aksi halde başka bir iş parçacığının
     * "aldi" satırı bizim "birakti" satırımızdan önce görünebilir. */
    logger_log(LOG_LOCK, thread_id, "Tampon %s kilidini birakti", buf->name);
    deadlock_clear_mutex_owner(dt, thread_idx, buf->index);
    pthread_mutex_unlock(&buf->mutex);
}

int buffer_push(SharedBuffer *buf, int value, int thread_idx, const char *thread_id,
                atomic_bool *running, DeadlockTracker *dt, Metrics *metrics,
                int *out_count) {
    uint64_t wait_start = time_now_ns();
    bool was_blocked = false;
    bool logged_wait = false;

    /* Önce hızlı deneme: tampon boşsa bloklanma maliyeti olmadan devam et */
    if (sem_trywait(&buf->empty) != 0) {
        was_blocked = true;
        deadlock_set_wait(dt, thread_idx, WAIT_BUF_EMPTY_SLOT, buf->index);

        while (atomic_load(running)) {
            struct timespec ts;
            make_abs_timeout_ms(&ts, SEM_WAIT_SLICE_MS);
            if (sem_timedwait(&buf->empty, &ts) == 0) {
                goto slot_acquired;
            }
            if (errno == EINTR) {
                continue;
            }
            if (errno == ETIMEDOUT && !logged_wait) {
                logged_wait = true;
                logger_log(LOG_WAIT, thread_id,
                           "Tampon %s dolu, bos yuva bekleniyor", buf->name);
            }
        }
        deadlock_clear_wait(dt, thread_idx);
        metrics_record_wait(metrics, thread_idx, time_now_ns() - wait_start, true);
        return -1;
    }

slot_acquired:
    deadlock_clear_wait(dt, thread_idx);
    uint64_t wait_ns = time_now_ns() - wait_start;
    metrics_record_wait(metrics, thread_idx, wait_ns, was_blocked);

    if (!atomic_load(running)) {
        sem_post(&buf->empty);
        return -1;
    }

    acquire_mutex_with_tracking(buf, thread_idx, thread_id, running, dt, metrics, false);

    /* Kritik bölge: dairesel tampona ekleme */
    buf->items[buf->tail] = value;
    buf->tail = (buf->tail + 1) % buf->capacity;
    buf->count++;
    if (out_count != NULL) {
        *out_count = buf->count;
    }

    release_mutex_with_tracking(buf, thread_idx, thread_id, dt);
    sem_post(&buf->full);
    return 0;
}

int buffer_pop(SharedBuffer *buf, int *out_value, int thread_idx, const char *thread_id,
               atomic_bool *running, DeadlockTracker *dt, Metrics *metrics,
               int *out_count) {
    uint64_t wait_start = time_now_ns();
    bool was_blocked = false;
    bool logged_wait = false;

    if (sem_trywait(&buf->full) != 0) {
        was_blocked = true;
        deadlock_set_wait(dt, thread_idx, WAIT_BUF_FULL_SLOT, buf->index);

        while (atomic_load(running)) {
            struct timespec ts;
            make_abs_timeout_ms(&ts, SEM_WAIT_SLICE_MS);
            if (sem_timedwait(&buf->full, &ts) == 0) {
                goto item_acquired;
            }
            if (errno == EINTR) {
                continue;
            }
            if (errno == ETIMEDOUT && !logged_wait) {
                logged_wait = true;
                logger_log(LOG_WAIT, thread_id,
                           "Tampon %s bos, veri bekleniyor", buf->name);
            }
        }
        deadlock_clear_wait(dt, thread_idx);
        metrics_record_wait(metrics, thread_idx, time_now_ns() - wait_start, true);
        return -1;
    }

item_acquired:
    deadlock_clear_wait(dt, thread_idx);
    uint64_t wait_ns = time_now_ns() - wait_start;
    metrics_record_wait(metrics, thread_idx, wait_ns, was_blocked);

    if (!atomic_load(running)) {
        sem_post(&buf->full);
        return -1;
    }

    acquire_mutex_with_tracking(buf, thread_idx, thread_id, running, dt, metrics, false);

    /* Kritik bölge: dairesel tampondan çıkarma (veri silinir) */
    int val = buf->items[buf->head];
    buf->items[buf->head] = 0;
    buf->head = (buf->head + 1) % buf->capacity;
    buf->count--;
    if (out_value != NULL) {
        *out_value = val;
    }
    if (out_count != NULL) {
        *out_count = buf->count;
    }

    release_mutex_with_tracking(buf, thread_idx, thread_id, dt);
    sem_post(&buf->empty);
    return 0;
}

int buffer_lock_timed(SharedBuffer *buf, int thread_idx, const char *thread_id,
                      atomic_bool *running, DeadlockTracker *dt, Metrics *metrics) {
    bool ok = acquire_mutex_with_tracking(buf, thread_idx, thread_id,
                                          running, dt, metrics, true);
    return ok ? 0 : -1;
}

void buffer_unlock(SharedBuffer *buf, int thread_idx, const char *thread_id,
                   DeadlockTracker *dt) {
    release_mutex_with_tracking(buf, thread_idx, thread_id, dt);
}
