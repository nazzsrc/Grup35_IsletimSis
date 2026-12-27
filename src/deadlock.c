/**
 * @file deadlock.c
 * @brief Bekleme Grafiği (Wait-for Graph) kurulumu, DFS ile döngüsel bekleme
 *        (circular wait) tespiti ve izleme iş parçacığı uygulaması.
 */

#include "deadlock.h"
#include "common/utils.h"

#include <stdio.h>
#include <string.h>

#define COLOR_WHITE 0 /* Henüz ziyaret edilmedi */
#define COLOR_GRAY  1 /* Aktif DFS yığınında (ziyaret ediliyor) */
#define COLOR_BLACK 2 /* Tamamlandı */

void deadlock_init(DeadlockTracker *dt, const SimConfig *cfg,
                   atomic_bool *running, Metrics *metrics) {
    memset(dt, 0, sizeof(DeadlockTracker));
    pthread_mutex_init(&dt->lock, NULL);
    dt->thread_count = cfg->thread_count;
    dt->buffer_count = cfg->buffer_count;
    dt->check_interval_ms = 200;
    dt->stall_threshold_ms = 300;
    dt->running = running;
    dt->metrics = metrics;

    for (int b = 0; b < cfg->buffer_count; b++) {
        snprintf(dt->buffer_names[b], MAX_NAME_LEN, "%s", cfg->buffers[b].name);
        dt->mutex_owner[b] = -1;
    }

    for (int i = 0; i < cfg->thread_count; i++) {
        ThreadState *ts = &dt->threads[i];
        snprintf(ts->id, MAX_NAME_LEN, "%s", cfg->threads[i].id);
        ts->role = cfg->threads[i].role;
        ts->in_buf_idx = config_find_buffer(cfg, cfg->threads[i].input_buffer);
        ts->out_buf_idx = config_find_buffer(cfg, cfg->threads[i].output_buffer);
        ts->wait_type = WAIT_NONE;
        ts->wait_buf_idx = -1;
        ts->wait_start_ns = 0;
        ts->held_mutex_mask = 0;
    }
}

void deadlock_destroy(DeadlockTracker *dt) {
    pthread_mutex_destroy(&dt->lock);
}

void deadlock_set_wait(DeadlockTracker *dt, int thread_idx,
                       WaitResourceType type, int buf_idx) {
    if (dt == NULL || thread_idx < 0 || thread_idx >= dt->thread_count) {
        return;
    }
    pthread_mutex_lock(&dt->lock);
    dt->threads[thread_idx].wait_type = type;
    dt->threads[thread_idx].wait_buf_idx = buf_idx;
    dt->threads[thread_idx].wait_start_ns = time_now_ns();
    pthread_mutex_unlock(&dt->lock);
}

void deadlock_clear_wait(DeadlockTracker *dt, int thread_idx) {
    if (dt == NULL || thread_idx < 0 || thread_idx >= dt->thread_count) {
        return;
    }
    pthread_mutex_lock(&dt->lock);
    dt->threads[thread_idx].wait_type = WAIT_NONE;
    dt->threads[thread_idx].wait_buf_idx = -1;
    dt->threads[thread_idx].wait_start_ns = 0;
    pthread_mutex_unlock(&dt->lock);
}

void deadlock_set_mutex_owner(DeadlockTracker *dt, int thread_idx, int buf_idx) {
    if (dt == NULL || thread_idx < 0 || thread_idx >= dt->thread_count ||
        buf_idx < 0 || buf_idx >= dt->buffer_count) {
        return;
    }
    pthread_mutex_lock(&dt->lock);
    dt->mutex_owner[buf_idx] = thread_idx;
    dt->threads[thread_idx].held_mutex_mask |= (1u << buf_idx);
    pthread_mutex_unlock(&dt->lock);
}

void deadlock_clear_mutex_owner(DeadlockTracker *dt, int thread_idx, int buf_idx) {
    if (dt == NULL || thread_idx < 0 || thread_idx >= dt->thread_count ||
        buf_idx < 0 || buf_idx >= dt->buffer_count) {
        return;
    }
    pthread_mutex_lock(&dt->lock);
    if (dt->mutex_owner[buf_idx] == thread_idx) {
        dt->mutex_owner[buf_idx] = -1;
    }
    dt->threads[thread_idx].held_mutex_mask &= ~(1u << buf_idx);
    pthread_mutex_unlock(&dt->lock);
}

static const char *wait_type_str(WaitResourceType t) {
    switch (t) {
        case WAIT_MUTEX:          return "MUTEX";
        case WAIT_BUF_EMPTY_SLOT: return "BOS_YUVA(DOLU)";
        case WAIT_BUF_FULL_SLOT:  return "VERI(BOS)";
        default:                  return "YOK";
    }
}

/* DFS sırasında döngüyü bulup cycle_nodes[] içine yazar */
typedef struct {
    int n;
    bool adj[MAX_THREADS][MAX_THREADS];
    int color[MAX_THREADS];
    int stack[MAX_THREADS];
    int stack_top;
    int cycle[MAX_THREADS];
    int cycle_len;
    bool found;
} DfsState;

static void dfs_visit(DfsState *ds, int u) {
    if (ds->found) {
        return;
    }
    ds->color[u] = COLOR_GRAY;
    ds->stack[ds->stack_top++] = u;

    for (int v = 0; v < ds->n && !ds->found; v++) {
        if (!ds->adj[u][v]) {
            continue;
        }
        if (ds->color[v] == COLOR_GRAY) {
            /* Döngü bulundu: stack içinde v'nin konumundan tepeye kadar al */
            int start = -1;
            for (int k = 0; k < ds->stack_top; k++) {
                if (ds->stack[k] == v) {
                    start = k;
                    break;
                }
            }
            if (start >= 0) {
                ds->cycle_len = 0;
                for (int k = start; k < ds->stack_top; k++) {
                    ds->cycle[ds->cycle_len++] = ds->stack[k];
                }
                ds->found = true;
            }
        } else if (ds->color[v] == COLOR_WHITE) {
            dfs_visit(ds, v);
        }
    }

    ds->stack_top--;
    ds->color[u] = COLOR_BLACK;
}

static bool find_cycle(int n, bool adj[MAX_THREADS][MAX_THREADS],
                       int out_cycle[MAX_THREADS], int *out_len) {
    DfsState ds;
    memset(&ds, 0, sizeof(ds));
    ds.n = n;
    memcpy(ds.adj, adj, sizeof(ds.adj));

    for (int i = 0; i < n && !ds.found; i++) {
        if (ds.color[i] == COLOR_WHITE) {
            dfs_visit(&ds, i);
        }
    }

    if (ds.found) {
        memcpy(out_cycle, ds.cycle, (size_t)ds.cycle_len * sizeof(int));
        *out_len = ds.cycle_len;
    }
    return ds.found;
}

/* Yeni tespit edilen kilitlenmeyi sayar; döngüyü, bloke iş parçacıklarını ve
 * kaynak çekişmesini loglar */
static void record_and_log_deadlock(DeadlockTracker *dt, const char *kind,
                                    const char *chain,
                                    const ThreadState snap[MAX_THREADS],
                                    uint64_t now_ns) {
    metrics_record_deadlock(dt->metrics, now_ns);

    logger_log(LOG_DEADLOCK, "DEDEK",
               "KILITLENME TESPIT EDILDI (%s)! Dongu: %s", kind, chain);

    /* Kaynak çekişmesi ve bloke olmuş iş parçacıklarını özetle */
    int waiting_per_buf[MAX_BUFFERS] = {0};
    char blocked_list[384];
    size_t bpos = 0;
    blocked_list[0] = '\0';
    int blocked_count = 0;

    for (int i = 0; i < dt->thread_count; i++) {
        if (snap[i].wait_type != WAIT_NONE && snap[i].wait_buf_idx >= 0) {
            waiting_per_buf[snap[i].wait_buf_idx]++;
            double wms = (now_ns > snap[i].wait_start_ns)
                             ? ns_to_ms(now_ns - snap[i].wait_start_ns)
                             : 0.0;
            if (wms >= 50.0) {
                blocked_count++;
                int w = snprintf(blocked_list + bpos, sizeof(blocked_list) - bpos,
                                 "%s(%s:%.0fms) ",
                                 snap[i].id, dt->buffer_names[snap[i].wait_buf_idx], wms);
                if (w > 0 && bpos + (size_t)w < sizeof(blocked_list)) {
                    bpos += (size_t)w;
                }
            }
        }
    }

    if (blocked_count > 0) {
        logger_log(LOG_DEADLOCK, "DEDEK",
                   "Bloke olmus is parcaciklari (%d): %s", blocked_count, blocked_list);
    }

    char cont_buf[192];
    size_t cpos = 0;
    cont_buf[0] = '\0';
    for (int b = 0; b < dt->buffer_count; b++) {
        if (waiting_per_buf[b] > 0) {
            int w = snprintf(cont_buf + cpos, sizeof(cont_buf) - cpos,
                             "%s=%d ", dt->buffer_names[b], waiting_per_buf[b]);
            if (w > 0 && cpos + (size_t)w < sizeof(cont_buf)) {
                cpos += (size_t)w;
            }
        }
    }
    if (cpos > 0) {
        logger_log(LOG_DEADLOCK, "DEDEK", "Kaynak cekismesi (bekleyen sayisi): %s", cont_buf);
    }
}

static void report_deadlock(DeadlockTracker *dt, const char *kind,
                            const ThreadState snap[MAX_THREADS],
                            const int cycle[MAX_THREADS], int cycle_len,
                            uint64_t now_ns) {
    char chain[512];
    size_t pos = 0;
    chain[0] = '\0';

    for (int i = 0; i < cycle_len; i++) {
        int idx = cycle[i];
        const char *bname = (snap[idx].wait_buf_idx >= 0)
                                ? dt->buffer_names[snap[idx].wait_buf_idx]
                                : "?";
        int written = snprintf(chain + pos, sizeof(chain) - pos,
                               "%s --[%s:%s]--> ",
                               snap[idx].id, wait_type_str(snap[idx].wait_type), bname);
        if (written > 0 && pos + (size_t)written < sizeof(chain)) {
            pos += (size_t)written;
        }
    }
    if (cycle_len > 0) {
        snprintf(chain + pos, sizeof(chain) - pos, "%s", snap[cycle[0]].id);
    }

    /* Devam eden bir kilitlenme her kontrolde yeniden görülür; yalnızca bir kez
     * sayılmalıdır. Döngü en az bir kontrol boyunca kaybolup geri gelirse
     * yeni bir kilitlenme olarak kabul edilir. */
    char sig[640];
    snprintf(sig, sizeof(sig), "%s|%s", kind, chain);
    uint64_t gap_ms = 2u * (uint64_t)dt->check_interval_ms;
    for (int i = 0; i < dt->recent_cycle_count; i++) {
        CycleHistoryEntry *entry = &dt->recent_cycles[i];
        if (strcmp(entry->sig, sig) == 0) {
            bool ongoing = ns_to_ms(now_ns - entry->last_seen_ns) <= (double)gap_ms;
            entry->last_seen_ns = now_ns;
            if (ongoing) {
                return;
            }
            record_and_log_deadlock(dt, kind, chain, snap, now_ns);
            return;
        }
    }
    CycleHistoryEntry *slot = &dt->recent_cycles[dt->recent_cycle_next];
    snprintf(slot->sig, sizeof(slot->sig), "%s", sig);
    slot->last_seen_ns = now_ns;
    dt->recent_cycle_next = (dt->recent_cycle_next + 1) % MAX_RECENT_CYCLES;
    if (dt->recent_cycle_count < MAX_RECENT_CYCLES) {
        dt->recent_cycle_count++;
    }

    record_and_log_deadlock(dt, kind, chain, snap, now_ns);
}

static void analyze_once(DeadlockTracker *dt) {
    ThreadState snap[MAX_THREADS];
    int owner_snap[MAX_BUFFERS];
    int n = dt->thread_count;

    pthread_mutex_lock(&dt->lock);
    memcpy(snap, dt->threads, (size_t)n * sizeof(ThreadState));
    memcpy(owner_snap, dt->mutex_owner, (size_t)dt->buffer_count * sizeof(int));
    dt->checks_performed++;
    pthread_mutex_unlock(&dt->lock);

    uint64_t now_ns = time_now_ns();
    bool adj[MAX_THREADS][MAX_THREADS];
    int cycle[MAX_THREADS];
    int cycle_len = 0;

    /* 1. Seviye: Kesin MUTEX Bekleme Grafiği (Deney 3 gibi gerçek kilitlenme) */
    memset(adj, 0, sizeof(adj));
    for (int u = 0; u < n; u++) {
        if (snap[u].wait_type == WAIT_MUTEX && snap[u].wait_buf_idx >= 0) {
            int owner = owner_snap[snap[u].wait_buf_idx];
            if (owner >= 0 && owner != u) {
                adj[u][owner] = true;
            }
        }
    }
    if (find_cycle(n, adj, cycle, &cycle_len)) {
        report_deadlock(dt, "MUTEX DONGUSEL BEKLEME", snap, cycle, cycle_len, now_ns);
        return;
    }

    /* 2. Seviye: Tampon-Akış Döngüsel Bekleme (Deney 5: A->B ve B->A bağımlılığı)
     * Yanlış pozitifleri önlemek için yalnızca ilgili tamponda aktif (takılmamış)
     * üretici/tüketici kalmadığında bekleme kenarı eklenir. */
    memset(adj, 0, sizeof(adj));
    double thr_ms = (double)dt->stall_threshold_ms;
    for (int u = 0; u < n; u++) {
        if (snap[u].wait_type == WAIT_NONE || snap[u].wait_buf_idx < 0) {
            continue;
        }
        double wait_ms = (now_ns > snap[u].wait_start_ns)
                             ? ns_to_ms(now_ns - snap[u].wait_start_ns)
                             : 0.0;
        if (wait_ms < thr_ms) {
            continue;
        }

        int b = snap[u].wait_buf_idx;
        if (snap[u].wait_type == WAIT_BUF_EMPTY_SLOT) {
            /* Tampon b dolu -> b'yi boşaltabilecek takılmamış tüketici varsa deadlock değildir */
            bool has_active_consumer = false;
            for (int v = 0; v < n; v++) {
                if (v == u || snap[v].in_buf_idx != b) {
                    continue;
                }
                double vw = (snap[v].wait_type != WAIT_NONE && now_ns > snap[v].wait_start_ns)
                                ? ns_to_ms(now_ns - snap[v].wait_start_ns)
                                : 0.0;
                if (snap[v].wait_type == WAIT_NONE || vw < thr_ms) {
                    has_active_consumer = true;
                    break;
                }
            }
            if (has_active_consumer) {
                continue;
            }
            for (int v = 0; v < n; v++) {
                if (v == u) {
                    continue;
                }
                if (snap[v].in_buf_idx == b && snap[v].wait_type != WAIT_NONE) {
                    double vw = (now_ns > snap[v].wait_start_ns)
                                    ? ns_to_ms(now_ns - snap[v].wait_start_ns)
                                    : 0.0;
                    if (vw >= thr_ms) {
                        adj[u][v] = true;
                    }
                }
            }
        } else if (snap[u].wait_type == WAIT_BUF_FULL_SLOT) {
            /* Tampon b boş -> b'yi besleyebilecek takılmamış üretici/dönüştürücü varsa
             * bu bir kilitlenme değil, yavaş üretici kaynaklı beklemedir (starvation). */
            bool has_active_producer = false;
            for (int v = 0; v < n; v++) {
                if (v == u || snap[v].out_buf_idx != b) {
                    continue;
                }
                double vw = (snap[v].wait_type != WAIT_NONE && now_ns > snap[v].wait_start_ns)
                                ? ns_to_ms(now_ns - snap[v].wait_start_ns)
                                : 0.0;
                if (snap[v].wait_type == WAIT_NONE || vw < thr_ms) {
                    has_active_producer = true;
                    break;
                }
            }
            if (has_active_producer) {
                continue;
            }
            for (int v = 0; v < n; v++) {
                if (v == u) {
                    continue;
                }
                if (snap[v].out_buf_idx == b && snap[v].wait_type != WAIT_NONE) {
                    double vw = (now_ns > snap[v].wait_start_ns)
                                    ? ns_to_ms(now_ns - snap[v].wait_start_ns)
                                    : 0.0;
                    if (vw >= thr_ms) {
                        adj[u][v] = true;
                    }
                }
            }
        }
    }
    if (find_cycle(n, adj, cycle, &cycle_len)) {
        report_deadlock(dt, "TAMPON AKIS DONGUSEL BEKLEME", snap, cycle, cycle_len, now_ns);
    }
}

void *deadlock_watchdog_thread(void *arg) {
    DeadlockTracker *dt = (DeadlockTracker *)arg;
    logger_log(LOG_INFO, "DEDEK",
               "Kilitlenme izleme is parcacigi baslatildi (periyot: %d ms, esik: %d ms)",
               dt->check_interval_ms, dt->stall_threshold_ms);

    while (atomic_load(dt->running)) {
        sleep_ms(dt->check_interval_ms);
        if (!atomic_load(dt->running)) {
            break;
        }
        analyze_once(dt);
    }
    return NULL;
}
