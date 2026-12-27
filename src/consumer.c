/**
 * @file consumer.c
 * @brief Tüketici ve dönüştürücü (tüket -> işle -> üret) iş parçacığı uygulaması.
 */

#include "consumer.h"
#include "common/utils.h"

static void run_consumer_deadlock_mode(WorkerArgs *wa) {
    /* Tüketiciler de zıt sırada (çift: B->A, tek: A->B) kilit alarak çekişmeyi artırır */
    int first_idx  = (wa->thread_idx % 2 == 0) ? 1 : 0;
    int second_idx = (wa->thread_idx % 2 == 0) ? 0 : 1;
    SharedBuffer *first  = &wa->buffers[first_idx];
    SharedBuffer *second = &wa->buffers[second_idx];
    int seq = 0;

    while (atomic_load(wa->running)) {
        if (buffer_lock_timed(first, wa->thread_idx, wa->tcfg->id,
                              wa->running, wa->deadlock, wa->metrics) != 0) {
            break;
        }

        sleep_ms(20);

        if (buffer_lock_timed(second, wa->thread_idx, wa->tcfg->id,
                              wa->running, wa->deadlock, wa->metrics) != 0) {
            buffer_unlock(first, wa->thread_idx, wa->tcfg->id, wa->deadlock);
            break;
        }

        seq++;
        metrics_record_consume(wa->metrics, wa->thread_idx);
        logger_log(LOG_CONSUME, wa->tcfg->id,
                   "[DEADLOCK MODU] Cift kilit alindi (%s->%s), islem #%d tamamlandi",
                   first->name, second->name, seq);

        buffer_unlock(second, wa->thread_idx, wa->tcfg->id, wa->deadlock);
        buffer_unlock(first, wa->thread_idx, wa->tcfg->id, wa->deadlock);

        sleep_ms(wa->tcfg->interval_ms);
    }
}

void *consumer_thread(void *arg) {
    WorkerArgs *wa = (WorkerArgs *)arg;

    if (wa->deadlock_mode && wa->buffer_count >= 2) {
        logger_log(LOG_INFO, wa->tcfg->id,
                   "Tuketici baslatildi [DEADLOCK MODU] (kilit sirasi: %s -> %s, sure: %d ms)",
                   wa->buffers[(wa->thread_idx % 2 == 0) ? 1 : 0].name,
                   wa->buffers[(wa->thread_idx % 2 == 0) ? 0 : 1].name,
                   wa->tcfg->interval_ms);
        run_consumer_deadlock_mode(wa);
        return NULL;
    }

    SharedBuffer *in_buf = &wa->buffers[wa->in_buf_idx];
    bool is_transformer = (wa->tcfg->role == THREAD_TRANSFORMER);
    SharedBuffer *out_buf = is_transformer ? &wa->buffers[wa->out_buf_idx] : NULL;

    if (is_transformer) {
        logger_log(LOG_INFO, wa->tcfg->id,
                   "Donusturucu baslatildi (%s -> %s, islem suresi: %d ms)",
                   in_buf->name, out_buf->name, wa->tcfg->interval_ms);
    } else {
        logger_log(LOG_INFO, wa->tcfg->id,
                   "Tuketici baslatildi (%s ->, islem suresi: %d ms)",
                   in_buf->name, wa->tcfg->interval_ms);
    }

    while (atomic_load(wa->running)) {
        int item = 0;
        int in_count = 0;

        if (buffer_pop(in_buf, &item, wa->thread_idx, wa->tcfg->id,
                       wa->running, wa->deadlock, wa->metrics, &in_count) != 0) {
            break;
        }

        metrics_record_consume(wa->metrics, wa->thread_idx);
        logger_log(LOG_CONSUME, wa->tcfg->id,
                   "Oge=%d <- Tampon %s alindi ve silindi (doluluk: %d/%d)",
                   item, in_buf->name, in_count, in_buf->capacity);

        /* Hesaplama süresini simüle et */
        sleep_ms(wa->tcfg->interval_ms);
        if (!atomic_load(wa->running)) {
            break;
        }

        /* Dönüştürücü tüketiciyse işlenen veriyi çıkış tamponuna ekle */
        if (is_transformer && out_buf != NULL) {
            int out_item = item + 1;
            int out_count = 0;
            if (buffer_push(out_buf, out_item, wa->thread_idx, wa->tcfg->id,
                            wa->running, wa->deadlock, wa->metrics, &out_count) == 0) {
                metrics_record_produce(wa->metrics, wa->thread_idx);
                logger_log(LOG_PRODUCE, wa->tcfg->id,
                           "Oge=%d -> Tampon %s eklendi [donusturuldu] (doluluk: %d/%d)",
                           out_item, out_buf->name, out_count, out_buf->capacity);
            } else {
                break;
            }
        }
    }

    return NULL;
}
