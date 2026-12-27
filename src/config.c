/**
 * @file config.c
 * @brief Yapılandırma dosyası ayrıştırıcısı ve doğrulama kuralları.
 */

#include "config.h"
#include "common/utils.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_error(char *err_buf, size_t err_size, const char *msg, int line_no) {
    if (err_buf == NULL || err_size == 0) {
        return;
    }
    if (line_no > 0) {
        snprintf(err_buf, err_size, "Satir %d: %s", line_no, msg);
    } else {
        snprintf(err_buf, err_size, "%s", msg);
    }
}

static int find_or_create_thread(SimConfig *cfg, const char *id) {
    for (int i = 0; i < cfg->thread_count; i++) {
        if (strcmp(cfg->threads[i].id, id) == 0) {
            return i;
        }
    }
    if (cfg->thread_count >= MAX_THREADS) {
        return -1;
    }
    int idx = cfg->thread_count++;
    memset(&cfg->threads[idx], 0, sizeof(ThreadConfig));
    snprintf(cfg->threads[idx].id, MAX_NAME_LEN, "%s", id);
    return idx;
}

int config_find_buffer(const SimConfig *cfg, const char *name) {
    if (cfg == NULL || name == NULL || name[0] == '\0') {
        return -1;
    }
    for (int i = 0; i < cfg->buffer_count; i++) {
        if (strcmp(cfg->buffers[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static int parse_buffer_line(SimConfig *cfg, const char *line, char *err_buf, size_t err_size, int line_no) {
    const char *lb = strchr(line, '[');
    const char *rb = strchr(line, ']');
    if (lb == NULL || rb == NULL || rb <= lb + 1) {
        set_error(err_buf, err_size, "Gecersiz tampon tanimi (beklenen: A[22])", line_no);
        return -1;
    }
    char trailing[64];
    snprintf(trailing, sizeof(trailing), "%s", rb + 1);
    if (str_trim(trailing)[0] != '\0') {
        set_error(err_buf, err_size, "Tampon tanimindan sonra gecersiz karakter var", line_no);
        return -1;
    }
    if (cfg->buffer_count >= MAX_BUFFERS) {
        set_error(err_buf, err_size, "Maksimum tampon sayisi asildi", line_no);
        return -1;
    }

    char name_buf[MAX_NAME_LEN];
    size_t name_len = (size_t)(lb - line);
    if (name_len == 0 || name_len >= MAX_NAME_LEN) {
        set_error(err_buf, err_size, "Gecersiz tampon adi", line_no);
        return -1;
    }
    memcpy(name_buf, line, name_len);
    name_buf[name_len] = '\0';
    char *name = str_trim(name_buf);

    if (config_find_buffer(cfg, name) >= 0) {
        set_error(err_buf, err_size, "Ayni tampon birden fazla kez tanimlanmis", line_no);
        return -1;
    }

    char cap_buf[32];
    size_t cap_len = (size_t)(rb - lb - 1);
    if (cap_len >= sizeof(cap_buf)) {
        set_error(err_buf, err_size, "Tampon boyutu cok uzun", line_no);
        return -1;
    }
    memcpy(cap_buf, lb + 1, cap_len);
    cap_buf[cap_len] = '\0';
    char *cap_str = str_trim(cap_buf);
    char *endptr = NULL;
    errno = 0;
    long cap = strtol(cap_str, &endptr, 10);
    if (errno == ERANGE || endptr == cap_str || *endptr != '\0' || cap <= 0 || cap > INT_MAX) {
        set_error(err_buf, err_size, "Tampon boyutu pozitif gecerli bir tamsayi olmali", line_no);
        return -1;
    }

    BufferConfig *bc = &cfg->buffers[cfg->buffer_count++];
    snprintf(bc->name, MAX_NAME_LEN, "%s", name);
    bc->capacity = (int)cap;
    return 0;
}

static int parse_colon_line(SimConfig *cfg, char *line, char *err_buf, size_t err_size, int line_no) {
    char *colon = strchr(line, ':');
    *colon = '\0';
    char *left = str_trim(line);
    char *right = str_trim(colon + 1);

    char *endptr = NULL;
    errno = 0;
    long val = strtol(right, &endptr, 10);
    if (errno == ERANGE || endptr == right || *endptr != '\0' || val <= 0 || val > INT_MAX) {
        set_error(err_buf, err_size, "Sure degeri pozitif gecerli bir tamsayi olmali", line_no);
        return -1;
    }

    /* Toplam çalışma süresi (ör. t:20) */
    if (strcmp(left, "t") == 0 || strcmp(left, "T") == 0) {
        if (val > INT_MAX / 10) {
            set_error(err_buf, err_size, "Calisma suresi cok buyuk", line_no);
            return -1;
        }
        if (cfg->duration_sec > 0) {
            set_error(err_buf, err_size, "Calisma suresi (t) birden fazla kez tanimlanmis", line_no);
            return -1;
        }
        cfg->duration_sec = (int)val;
        return 0;
    }

    /* İş parçacığı zamanlaması (ör. P1:2 veya C3:2) */
    if (left[0] == '\0' || strlen(left) >= MAX_NAME_LEN) {
        set_error(err_buf, err_size, "Gecersiz is parcacigi kimligi", line_no);
        return -1;
    }
    int idx = find_or_create_thread(cfg, left);
    if (idx < 0) {
        set_error(err_buf, err_size, "Maksimum is parcacigi sayisi asildi", line_no);
        return -1;
    }
    if (cfg->threads[idx].has_interval) {
        set_error(err_buf, err_size, "Ayni is parcacigi icin birden fazla sure tanimlanmis", line_no);
        return -1;
    }
    cfg->threads[idx].interval_ms = (int)val;
    cfg->threads[idx].has_interval = true;
    return 0;
}

static int parse_flow_line(SimConfig *cfg, char *line, char *err_buf, size_t err_size, int line_no) {
    char *first = strchr(line, '>');
    char *second = (first != NULL) ? strchr(first + 1, '>') : NULL;

    if (second != NULL) {
        /* Dönüştürücü tüketici: IN>CID>OUT (ör. B>C3>A) */
        if (strchr(second + 1, '>') != NULL) {
            set_error(err_buf, err_size, "Cok fazla '>' operatoru", line_no);
            return -1;
        }
        *first = '\0';
        *second = '\0';
        char *in_buf = str_trim(line);
        char *tid = str_trim(first + 1);
        char *out_buf = str_trim(second + 1);

        if (in_buf[0] == '\0' || tid[0] == '\0' || out_buf[0] == '\0') {
            set_error(err_buf, err_size, "Gecersiz donusturucu tanimi (beklenen: B>C3>A)", line_no);
            return -1;
        }
        int idx = find_or_create_thread(cfg, tid);
        if (idx < 0) {
            set_error(err_buf, err_size, "Maksimum is parcacigi sayisi asildi", line_no);
            return -1;
        }
        ThreadConfig *tc = &cfg->threads[idx];
        if (tc->has_role) {
            set_error(err_buf, err_size, "Ayni is parcacigi icin birden fazla baglanti tanimlanmis", line_no);
            return -1;
        }
        tc->role = THREAD_TRANSFORMER;
        snprintf(tc->input_buffer, MAX_NAME_LEN, "%s", in_buf);
        snprintf(tc->output_buffer, MAX_NAME_LEN, "%s", out_buf);
        tc->has_role = true;
        return 0;
    }

    /* Tek '>' durumu: Üretici (P1>A) veya Tüketici (A>C1) */
    *first = '\0';
    char *left = str_trim(line);
    char *right = str_trim(first + 1);
    if (left[0] == '\0' || right[0] == '\0') {
        set_error(err_buf, err_size, "Gecersiz baglanti tanimi", line_no);
        return -1;
    }

    int left_is_buf = (config_find_buffer(cfg, left) >= 0);
    int right_is_buf = (config_find_buffer(cfg, right) >= 0);

    if (left_is_buf && !right_is_buf) {
        /* A>C1 : Tüketici */
        int idx = find_or_create_thread(cfg, right);
        if (idx < 0) {
            set_error(err_buf, err_size, "Maksimum is parcacigi sayisi asildi", line_no);
            return -1;
        }
        ThreadConfig *tc = &cfg->threads[idx];
        if (tc->has_role) {
            set_error(err_buf, err_size, "Ayni is parcacigi icin birden fazla baglanti tanimlanmis", line_no);
            return -1;
        }
        tc->role = THREAD_CONSUMER;
        snprintf(tc->input_buffer, MAX_NAME_LEN, "%s", left);
        tc->output_buffer[0] = '\0';
        tc->has_role = true;
        return 0;
    }
    if (!left_is_buf && right_is_buf) {
        /* P1>A : Üretici */
        int idx = find_or_create_thread(cfg, left);
        if (idx < 0) {
            set_error(err_buf, err_size, "Maksimum is parcacigi sayisi asildi", line_no);
            return -1;
        }
        ThreadConfig *tc = &cfg->threads[idx];
        if (tc->has_role) {
            set_error(err_buf, err_size, "Ayni is parcacigi icin birden fazla baglanti tanimlanmis", line_no);
            return -1;
        }
        tc->role = THREAD_PRODUCER;
        tc->input_buffer[0] = '\0';
        snprintf(tc->output_buffer, MAX_NAME_LEN, "%s", right);
        tc->has_role = true;
        return 0;
    }

    set_error(err_buf, err_size, "Baglanti taniminda tampon adi tanimsiz veya belirsiz", line_no);
    return -1;
}

int config_load(const char *path, SimConfig *cfg, char *err_buf, size_t err_size) {
    memset(cfg, 0, sizeof(SimConfig));

    FILE *fp = fopen(path, "r");
    if (fp == NULL) {
        set_error(err_buf, err_size, "Yapilandirma dosyasi acilamadi", 0);
        return -1;
    }

    char raw_line[512];
    int line_no = 0;

    /* 1. Geçiş: Sıra bağımsız ayrıştırma için önce tampon tanımlarını (A[22]) yükle */
    while (fgets(raw_line, sizeof(raw_line), fp) != NULL) {
        line_no++;
        size_t len = strlen(raw_line);
        if (len == sizeof(raw_line) - 1 && raw_line[len - 1] != '\n') {
            set_error(err_buf, err_size, "Yapilandirma satiri cok uzun", line_no);
            fclose(fp);
            return -1;
        }
        strip_inline_comment(raw_line);
        char *line = str_trim(raw_line);
        if (line[0] == '\0') {
            continue;
        }
        if (strchr(line, '[') != NULL) {
            if (parse_buffer_line(cfg, line, err_buf, err_size, line_no) != 0) {
                fclose(fp);
                return -1;
            }
        }
    }

    /* 2. Geçiş: Bağlantı (>), süre (:) ve diğer satırları ayrıştır */
    rewind(fp);
    line_no = 0;
    while (fgets(raw_line, sizeof(raw_line), fp) != NULL) {
        line_no++;
        strip_inline_comment(raw_line);
        char *line = str_trim(raw_line);
        if (line[0] == '\0' || strchr(line, '[') != NULL) {
            continue;
        }

        int rc = 0;
        if (strchr(line, '>') != NULL) {
            rc = parse_flow_line(cfg, line, err_buf, err_size, line_no);
        } else if (strchr(line, ':') != NULL) {
            rc = parse_colon_line(cfg, line, err_buf, err_size, line_no);
        } else {
            set_error(err_buf, err_size, "Taninmayan yapilandirma satiri", line_no);
            rc = -1;
        }

        if (rc != 0) {
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);

    /* Genel doğrulama kontrolleri */
    if (cfg->buffer_count == 0) {
        set_error(err_buf, err_size, "En az bir tampon tanimlanmali", 0);
        return -1;
    }
    if (cfg->duration_sec <= 0) {
        set_error(err_buf, err_size, "Calisma suresi (t:sn) tanimlanmali ve pozitif olmali", 0);
        return -1;
    }
    if (cfg->thread_count < 3) {
        set_error(err_buf, err_size, "Yapilandirmada en az 3 is parcacigi bulunmali", 0);
        return -1;
    }

    for (int i = 0; i < cfg->thread_count; i++) {
        ThreadConfig *tc = &cfg->threads[i];
        char msg[128];
        if (!tc->has_role) {
            snprintf(msg, sizeof(msg), "'%s' icin uretim/tuketim baglantisi tanimsiz", tc->id);
            set_error(err_buf, err_size, msg, 0);
            return -1;
        }
        if (!tc->has_interval) {
            snprintf(msg, sizeof(msg), "'%s' icin zamanlama suresi (ms) tanimsiz", tc->id);
            set_error(err_buf, err_size, msg, 0);
            return -1;
        }
        if (tc->role != THREAD_PRODUCER && config_find_buffer(cfg, tc->input_buffer) < 0) {
            snprintf(msg, sizeof(msg), "'%s' bilinmeyen giris tamponu kullaniyor: %s", tc->id, tc->input_buffer);
            set_error(err_buf, err_size, msg, 0);
            return -1;
        }
        if (tc->role != THREAD_CONSUMER && config_find_buffer(cfg, tc->output_buffer) < 0) {
            snprintf(msg, sizeof(msg), "'%s' bilinmeyen cikis tamponu kullaniyor: %s", tc->id, tc->output_buffer);
            set_error(err_buf, err_size, msg, 0);
            return -1;
        }
    }

    return 0;
}

void config_print(const SimConfig *cfg) {
    printf("================ YAPILANDIRMA OZETI ================\n");
    printf("Calisma Suresi: %d sn\n", cfg->duration_sec);
    printf("Tamponlar (%d): ", cfg->buffer_count);
    for (int i = 0; i < cfg->buffer_count; i++) {
        printf("%s[%d]%s", cfg->buffers[i].name, cfg->buffers[i].capacity,
               (i + 1 < cfg->buffer_count) ? ", " : "\n");
    }
    printf("Is Parcaciklari (%d):\n", cfg->thread_count);
    for (int i = 0; i < cfg->thread_count; i++) {
        const ThreadConfig *tc = &cfg->threads[i];
        if (tc->role == THREAD_PRODUCER) {
            printf("  - %-6s | URETICI      | -> %-3s | %d ms\n",
                   tc->id, tc->output_buffer, tc->interval_ms);
        } else if (tc->role == THREAD_CONSUMER) {
            printf("  - %-6s | TUKETICI     | %s ->   | %d ms\n",
                   tc->id, tc->input_buffer, tc->interval_ms);
        } else {
            printf("  - %-6s | DONUSTURUCU  | %s -> %s | %d ms\n",
                   tc->id, tc->input_buffer, tc->output_buffer, tc->interval_ms);
        }
    }
    printf("====================================================\n");
}
