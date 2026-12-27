/**
 * @file utils.h
 * @brief Ortak yardımcı fonksiyonlar: zaman ölçümü, milisaniye uyku,
 *        iş parçacığı güvenli loglama ve metin işleme araçları.
 */

#ifndef UTILS_H
#define UTILS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

/**
 * @brief Loglama seviyeleri / olay türleri.
 */
typedef enum {
    LOG_INFO = 0,     /**< Genel bilgilendirme mesajları */
    LOG_PRODUCE,      /**< Üreticinin öğe üretme olayı */
    LOG_CONSUME,      /**< Tüketicinin öğe tüketme olayı */
    LOG_LOCK,         /**< Mutex/semafor alma-bırakma olayı */
    LOG_WAIT,         /**< Tampon dolu/boş nedeniyle bekleme olayı */
    LOG_DEADLOCK,     /**< Kilitlenme (deadlock) tespit olayı */
    LOG_WARN,         /**< Uyarı mesajları */
    LOG_ERROR         /**< Hata mesajları */
} LogLevel;

/* -------------------------------------------------------------------------
 * Zamanlama Yardımcıları
 * ------------------------------------------------------------------------- */

/**
 * @brief Monotonik saatten güncel zamanı nanosaniye cinsinden döndürür.
 * @return Nanosaniye cinsinden zaman damgası.
 */
uint64_t time_now_ns(void);

/**
 * @brief Başlangıç zamanından bu yana geçen süreyi saniye olarak hesaplar.
 */
double time_elapsed_sec(uint64_t start_ns);

/**
 * @brief Nanosaniyeyi milisaniyeye çevirir.
 */
double ns_to_ms(uint64_t ns);

/**
 * @brief İş parçacığını belirtilen milisaniye kadar uyutur (nanosleep kullanır).
 *        Sinyal kesintilerine (EINTR) karşı kalan süreyi tekrar uyur.
 */
void sleep_ms(int ms);

/**
 * @brief sem_timedwait için CLOCK_REALTIME tabanlı mutlak zaman aşımı üretir.
 * @param ts        Çıktı timespec yapısı.
 * @param timeout_ms Şu andan itibaren kaç ms sonra zaman aşımı olacağı.
 */
void make_abs_timeout_ms(struct timespec *ts, int timeout_ms);

/* -------------------------------------------------------------------------
 * İş Parçacığı Güvenli Loglayıcı
 * ------------------------------------------------------------------------- */

/**
 * @brief Global loglayıcıyı başlatır.
 * @param log_file_path Logların yazılacağı dosya yolu (NULL ise dosyaya yazılmaz).
 * @param quiet_stdout  true ise yüksek frekanslı olaylar terminale basılmaz;
 *                      yalnızca INFO, DEADLOCK, WARN ve ERROR terminale yazılır.
 * @param start_ns      Zaman damgalarının referans başlangıç zamanı.
 * @return Başarıda 0, dosya açılamazsa -1.
 */
int logger_init(const char *log_file_path, bool quiet_stdout, uint64_t start_ns);

/**
 * @brief Açık log dosyasını kapatır ve logger mutex'ini yok eder.
 */
void logger_close(void);

/**
 * @brief İş parçacığı güvenli formatlı log satırı üretir.
 */
void logger_log(LogLevel level, const char *thread_name, const char *fmt, ...);

/* -------------------------------------------------------------------------
 * Metin ve Bellek Yardımcıları
 * ------------------------------------------------------------------------- */

/**
 * @brief Satır içi "//" yorumunu temizler (yorum başladığı yerden keser).
 */
void strip_inline_comment(char *s);

/**
 * @brief String başındaki ve sonundaki boşluk karakterlerini (\r, \n, \t, boşluk) siler.
 * @return Kırpılmış string'in başlangıç adresi.
 */
char *str_trim(char *s);

#endif /* UTILS_H */
