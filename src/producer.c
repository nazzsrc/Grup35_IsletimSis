/**
 * @file producer.c
 * @brief Üretici iş parçacığı uygulaması.
 *
 * Normal modda her interval_ms milisaniyede bir tamsayı üretip hedef tampona ekler.
 * Deney 3 (--deadlock-mode) modunda ise en az iki tampon varken kilitleri zıt
 * sırada alarak yapay fakat gerçek bir kilitlenme (deadlock) oluşturur.
 */

#include "producer.h"
#include "common/utils.h"

#include <stdio.h>

static void run_producer_deadlock_mode(WorkerArgs *wa) {
    /* Çift indeksli üreticiler A->B, tek indeksli üreticiler B->A sırasıyla kilit alır */
    int first_idx  = (wa->thread_idx % 2 == 0) ? 0 : 1;
    int second_idx = (wa->thread_idx % 2 == 0) ? 1 : 0;
    SharedBuffer *first  = &wa->buffers[first_idx];
    SharedBuffer *second = &wa->buffers[second_idx];
    int seq = 0;

    while (atomic_load(wa->running)) {
        sleep_ms(wa->tcfg->interval_ms);
        if (!atomic_load(wa->running)) {
            break;
        }

        if (buffer_lock_timed(first, wa->thread_idx, wa->tcfg->id,
                              wa->running, wa->deadlock, wa->metrics) != 0) {
            break;
        }

        /* Kilitlerin çakışmasını ve döngüsel beklemeyi garanti etmek için kısa bekleme */
        sleep_ms(20);

        if (buffer_lock_timed(second, wa->thread_idx, wa->tcfg->id,
                              wa->running, wa->deadlock, wa->metrics) != 0) {
            buffer_unlock(first, wa->thread_idx, wa->tcfg->id, wa->deadlock);
            break;
        }

        seq++;
        metrics_record_produce(wa->metrics, wa->thread_idx);
        logger_log(LOG_PRODUCE, wa->tcfg->id,
                   "[DEADLOCK MODU] Cift kilit alindi (%s->%s), oge #%d islendi",
                   first->name, second->name, seq);

        buffer_unlock(second, wa->thread_idx, wa->tcfg->id, wa->deadlock);
        buffer_unlock(first, wa->thread_idx, wa->tcfg->id, wa->deadlock);
    }
}

void *producer_thread(void *arg) {
    WorkerArgs *wa = (WorkerArgs *)arg;

    if (wa->deadlock_mode && wa->buffer_count >= 2) {
        logger_log(LOG_INFO, wa->tcfg->id,
                   "Uretici baslatildi [DEADLOCK MODU] (kilit sirasi: %s -> %s, aralik: %d ms)",
                   wa->buffers[(wa->thread_idx % 2 == 0) ? 0 : 1].name,
                   wa->buffers[(wa->thread_idx % 2 == 0) ? 1 : 0].name,
                   wa->tcfg->interval_ms);
        run_producer_deadlock_mode(wa);
        return NULL;
    }

    SharedBuffer *out_buf = &wa->buffers[wa->out_buf_idx];
    int seq = 0;

    logger_log(LOG_INFO, wa->tcfg->id,
               "Uretici baslatildi (-> %s, aralik: %d ms)",
               out_buf->name, wa->tcfg->interval_ms);

    while (atomic_load(wa->running)) {
        sleep_ms(wa->tcfg->interval_ms);
        if (!atomic_load(wa->running)) {
            break;
        }

        seq++;
        int item = (wa->thread_idx + 1) * 100000 + seq;
        int cur_count = 0;

        if (buffer_push(out_buf, item, wa->thread_idx, wa->tcfg->id,
                        wa->running, wa->deadlock, wa->metrics, &cur_count) == 0) {
            metrics_record_produce(wa->metrics, wa->thread_idx);
            logger_log(LOG_PRODUCE, wa->tcfg->id,
                       "Oge=%d -> Tampon %s eklendi (doluluk: %d/%d)",
                       item, out_buf->name, cur_count, out_buf->capacity);
        } else {
            break;
        }
    }

    return NULL;
}
