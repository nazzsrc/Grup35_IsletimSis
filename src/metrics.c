/**
 * @file metrics.c
 * @brief Performans ölçüm sayaçları ve özet raporlama uygulaması.
 */

#include "metrics.h"
#include "common/utils.h"

#include <string.h>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/resource.h>
#define HAS_GETRUSAGE 1
#else
#define HAS_GETRUSAGE 0
#endif

void metrics_init(Metrics *m, const SimConfig *cfg, uint64_t start_ns) {
    memset(m, 0, sizeof(Metrics));
    pthread_mutex_init(&m->lock, NULL);
    m->thread_count = cfg->thread_count;
    m->start_ns = start_ns;

    for (int i = 0; i < cfg->thread_count; i++) {
        snprintf(m->threads[i].id, MAX_NAME_LEN, "%s", cfg->threads[i].id);
        m->threads[i].role = cfg->threads[i].role;
    }
}

void metrics_destroy(Metrics *m) {
    pthread_mutex_destroy(&m->lock);
}

void metrics_record_produce(Metrics *m, int thread_idx) {
    if (m == NULL || thread_idx < 0 || thread_idx >= m->thread_count) {
        return;
    }
    pthread_mutex_lock(&m->lock);
    m->threads[thread_idx].items_produced++;
    pthread_mutex_unlock(&m->lock);
}

void metrics_record_consume(Metrics *m, int thread_idx) {
    if (m == NULL || thread_idx < 0 || thread_idx >= m->thread_count) {
        return;
    }
    pthread_mutex_lock(&m->lock);
    m->threads[thread_idx].items_consumed++;
    pthread_mutex_unlock(&m->lock);
}

void metrics_record_wait(Metrics *m, int thread_idx, uint64_t wait_ns, bool was_blocked) {
    if (m == NULL || thread_idx < 0 || thread_idx >= m->thread_count) {
        return;
    }
    pthread_mutex_lock(&m->lock);
    m->threads[thread_idx].wait_time_ns += wait_ns;
    m->threads[thread_idx].wait_events++;
    if (was_blocked) {
        m->threads[thread_idx].blocked_time_ns += wait_ns;
        m->threads[thread_idx].blocked_events++;
    }
    pthread_mutex_unlock(&m->lock);
}

void metrics_record_lock(Metrics *m, int thread_idx, bool had_contention) {
    if (m == NULL || thread_idx < 0 || thread_idx >= m->thread_count) {
        return;
    }
    pthread_mutex_lock(&m->lock);
    m->threads[thread_idx].lock_acquisitions++;
    if (had_contention) {
        m->threads[thread_idx].contention_events++;
    }
    pthread_mutex_unlock(&m->lock);
}

void metrics_record_contention(Metrics *m, int thread_idx) {
    if (m == NULL || thread_idx < 0 || thread_idx >= m->thread_count) {
        return;
    }
    pthread_mutex_lock(&m->lock);
    m->threads[thread_idx].contention_events++;
    pthread_mutex_unlock(&m->lock);
}

void metrics_record_deadlock(Metrics *m, uint64_t now_ns) {
    if (m == NULL) {
        return;
    }
    pthread_mutex_lock(&m->lock);
    m->deadlock_count++;
    if (!m->has_deadlock) {
        m->has_deadlock = true;
        m->first_deadlock_ns = now_ns;
    }
    pthread_mutex_unlock(&m->lock);
}

void metrics_finalize(Metrics *m) {
    if (m == NULL) {
        return;
    }
    pthread_mutex_lock(&m->lock);
    m->end_ns = time_now_ns();
#if HAS_GETRUSAGE
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0) {
        m->cpu_user_sec = (double)ru.ru_utime.tv_sec + (double)ru.ru_utime.tv_usec / 1e6;
        m->cpu_sys_sec  = (double)ru.ru_stime.tv_sec + (double)ru.ru_stime.tv_usec / 1e6;
        m->has_cpu_usage = true;
    }
#endif
    pthread_mutex_unlock(&m->lock);
}

static const char *role_label(ThreadRole role) {
    switch (role) {
        case THREAD_PRODUCER:    return "URETICI";
        case THREAD_CONSUMER:    return "TUKETICI";
        case THREAD_TRANSFORMER: return "DONUSTURUCU";
        default:                 return "BILINMIYOR";
    }
}

void metrics_print_summary(const Metrics *m, FILE *out) {
    if (m == NULL || out == NULL) {
        return;
    }

    double duration_sec = (m->end_ns > m->start_ns)
                              ? (double)(m->end_ns - m->start_ns) / 1e9
                              : 0.0;
    uint64_t total_prod = 0;
    uint64_t total_cons = 0;
    uint64_t total_wait_ns = 0;
    uint64_t total_wait_ev = 0;
    uint64_t total_block_ns = 0;
    uint64_t total_block_ev = 0;
    uint64_t total_locks = 0;
    uint64_t total_contention = 0;

    for (int i = 0; i < m->thread_count; i++) {
        const ThreadMetrics *tm = &m->threads[i];
        total_prod       += tm->items_produced;
        total_cons       += tm->items_consumed;
        total_wait_ns    += tm->wait_time_ns;
        total_wait_ev    += tm->wait_events;
        total_block_ns   += tm->blocked_time_ns;
        total_block_ev   += tm->blocked_events;
        total_locks      += tm->lock_acquisitions;
        total_contention += tm->contention_events;
    }

    double prod_tp = (duration_sec > 0.0) ? (double)total_prod / duration_sec : 0.0;
    double cons_tp = (duration_sec > 0.0) ? (double)total_cons / duration_sec : 0.0;
    double avg_wait_ms = (total_wait_ev > 0) ? ns_to_ms(total_wait_ns) / (double)total_wait_ev : 0.0;
    double avg_block_ms = (total_block_ev > 0) ? ns_to_ms(total_block_ns) / (double)total_block_ev : 0.0;
    double dl_per_min = (duration_sec > 0.0) ? (double)m->deadlock_count / (duration_sec / 60.0) : 0.0;

    fprintf(out, "\n==================== PERFORMANS RAPORU ====================\n");
    fprintf(out, "Calisma Suresi            : %.3f sn\n", duration_sec);
    fprintf(out, "Toplam Uretilen Oge       : %llu\n", (unsigned long long)total_prod);
    fprintf(out, "Toplam Tuketilen Oge      : %llu\n", (unsigned long long)total_cons);
    fprintf(out, "Uretim Verimi (Throughput): %.2f oge/sn\n", prod_tp);
    fprintf(out, "Tuketim Verimi(Throughput): %.2f oge/sn\n", cons_tp);
    fprintf(out, "Ortalama Bekleme Suresi   : %.3f ms (%llu olay)\n",
            avg_wait_ms, (unsigned long long)total_wait_ev);
    fprintf(out, "Toplam Bloke Suresi       : %.3f ms (%llu olay, ort: %.3f ms)\n",
            ns_to_ms(total_block_ns), (unsigned long long)total_block_ev, avg_block_ms);
    fprintf(out, "Toplam Kilit Alma         : %llu (cekisme: %llu)\n",
            (unsigned long long)total_locks, (unsigned long long)total_contention);
    fprintf(out, "Deadlock Sayisi           : %llu (%.2f olay/dk)\n",
            (unsigned long long)m->deadlock_count, dl_per_min);
    if (m->has_deadlock && m->first_deadlock_ns >= m->start_ns) {
        fprintf(out, "Ilk Deadlock Zamani       : %.3f sn\n",
                (double)(m->first_deadlock_ns - m->start_ns) / 1e9);
    }
    if (m->has_cpu_usage) {
        double total_cpu = m->cpu_user_sec + m->cpu_sys_sec;
        double cpu_pct = (duration_sec > 0.0) ? (total_cpu / duration_sec) * 100.0 : 0.0;
        fprintf(out, "CPU Kullanimi             : user=%.3fs, sys=%.3fs, toplam=%.3fs (%.1f%%)\n",
                m->cpu_user_sec, m->cpu_sys_sec, total_cpu, cpu_pct);
    }

    fprintf(out, "\n--- Is Parcacigi Bazli Detaylar ---\n");
    fprintf(out, "%-6s %-12s %8s %8s %11s %12s %9s\n",
            "ID", "ROL", "URETIM", "TUKETIM", "ORT.BEK(ms)", "BLOKE(ms)", "CEKISME");
    for (int i = 0; i < m->thread_count; i++) {
        const ThreadMetrics *tm = &m->threads[i];
        double tw = (tm->wait_events > 0) ? ns_to_ms(tm->wait_time_ns) / (double)tm->wait_events : 0.0;
        fprintf(out, "%-6s %-12s %8llu %8llu %11.3f %12.3f %9llu\n",
                tm->id,
                role_label(tm->role),
                (unsigned long long)tm->items_produced,
                (unsigned long long)tm->items_consumed,
                tw,
                ns_to_ms(tm->blocked_time_ns),
                (unsigned long long)tm->contention_events);
    }
    fprintf(out, "===========================================================\n");
    fflush(out);
}
