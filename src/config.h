/**
 * @file config.h
 * @brief Yapılandırma dosyası veri yapıları ve ayrıştırıcı arayüzü.
 *
 * Desteklenen satır biçimleri:
 *   A[22]      -> A tamponunun kapasitesi
 *   t:20       -> Çalışma süresi (saniye)
 *   P1>A       -> P1 üreticisi A tamponuna yazar
 *   A>C1       -> C1 tüketicisi A tamponundan okur
 *   B>C3>A     -> C3 dönüştürücü tüketicisi B'den okur ve A'ya yazar
 *   P1:2       -> P1 iş parçacığının üretim/tüketim aralığı (ms)
 */

#ifndef CONFIG_H
#define CONFIG_H

#include <stdbool.h>
#include <stddef.h>

#define MAX_BUFFERS  8
#define MAX_THREADS  64
#define MAX_NAME_LEN 16

/**
 * @brief Tek bir paylaşılan tamponun yapılandırması.
 */
typedef struct {
    char name[MAX_NAME_LEN]; /**< Tampon adı (ör. "A", "B") */
    int capacity;            /**< Maksimum öğe sayısı */
} BufferConfig;

/**
 * @brief İş parçacığı rolü.
 */
typedef enum {
    THREAD_PRODUCER = 0,     /**< Yalnızca veri üretir (P1>A) */
    THREAD_CONSUMER = 1,     /**< Yalnızca veri tüketir (A>C1) */
    THREAD_TRANSFORMER = 2   /**< Tüketip işleyerek başka tampona üretir (B>C3>A) */
} ThreadRole;

/**
 * @brief Tek bir iş parçacığının yapılandırması.
 */
typedef struct {
    char id[MAX_NAME_LEN];             /**< İş parçacığı kimliği (ör. "P1", "C3") */
    ThreadRole role;                   /**< Rol: üretici, tüketici, dönüştürücü */
    char input_buffer[MAX_NAME_LEN];   /**< Okunan tampon adı (üreticide boş) */
    char output_buffer[MAX_NAME_LEN];  /**< Yazılan tampon adı (sade tüketicide boş) */
    int interval_ms;                   /**< Zamanlama aralığı / bekleme süresi (ms) */
    bool has_role;                     /**< Bağlantı satırı okundu mu? */
    bool has_interval;                 /**< Süre satırı okundu mu? */
} ThreadConfig;

/**
 * @brief Tüm simülasyon yapılandırması.
 */
typedef struct {
    BufferConfig buffers[MAX_BUFFERS];
    int buffer_count;
    ThreadConfig threads[MAX_THREADS];
    int thread_count;
    int duration_sec; /**< Toplam çalışma süresi (saniye) */
} SimConfig;

/**
 * @brief Yapılandırma dosyasını okur, ayrıştırır ve doğrular.
 * @param path     Dosya yolu.
 * @param cfg      Doldurulacak SimConfig yapısı.
 * @param err_buf  Hata mesajı tamponu.
 * @param err_size Hata tamponu boyutu.
 * @return Başarıda 0, hatada -1.
 */
int config_load(const char *path, SimConfig *cfg, char *err_buf, size_t err_size);

/**
 * @brief Verilen isme sahip tamponun dizideki indeksini döndürür.
 * @return Bulunursa indeks (>=0), bulunamazsa -1.
 */
int config_find_buffer(const SimConfig *cfg, const char *name);

/**
 * @brief Yüklenen yapılandırmayı okunabilir biçimde özetler.
 */
void config_print(const SimConfig *cfg);

#endif /* CONFIG_H */
