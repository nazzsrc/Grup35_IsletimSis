# İşletim Sistemleri Dersi Projesi — Çoklu İş Parçacıklı Üretici-Tüketici ve Kilitlenme Analiz Sistemi

Sakarya Üniversitesi Bilgisayar Mühendisliği Bölümü **2026–2027 Güz Dönemi** İşletim Sistemleri dersi projesi kapsamında geliştirilen, **C (POSIX `pthread` + `semaphore`)** tabanlı eşzamanlı üretici-tüketici, sınırlı tampon, performans ölçüm ve kilitlenme (deadlock) tespit uygulamasıdır.

## Dizin Yapısı

```text
.
├── Makefile                    # Derleme ve deney hedefleri
├── README.md                   # Kullanım ve derleme kılavuzu
├── configs/                    # Örnek ve Deney 1–5 yapılandırma dosyaları
├── logs/                       # Log ve özet rapor çıktıları
├── docs/                       # Teknik rapor (REPORT.pdf)
├── ciktilar/                   # Deneylerin terminal çıktıları
└── src/
    ├── main.c                  # Giriş noktası ve orkestrasyon
    ├── config.h / config.c     # Yapılandırma ayrıştırıcısı ve doğrulama
    ├── buffer.h / buffer.c     # Mutex + Semafor korumalı sınırlı halka tampon
    ├── producer.h / producer.c # Üretici iş parçacığı
    ├── consumer.h / consumer.c # Tüketici ve dönüştürücü (X>C>Y) iş parçacığı
    ├── deadlock.h / deadlock.c # Wait-for Graph + DFS deadlock tespiti
    ├── metrics.h / metrics.c   # Verim, bekleme, bloke, çekişme ve CPU ölçümleri
    └── common/
        ├── utils.h / utils.c   # Zamanlama (nanosleep), loglayıcı, metin araçları
```

## Gereksinimler

* Linux veya **WSL (Ubuntu)** ortamı (POSIX `pthread`, `semaphore`, `clock_gettime`)
* `gcc` ve `make`

## Derleme

```bash
make            # Optimize edilmiş derleme (./sim)
make debug      # Debug sembolleri ile derleme
make tsan       # ThreadSanitizer ile yarış durumu (race condition) testi
make clean      # Derleme çıktılarını temizler
```

## Kullanım

```bash
./sim <yapilandirma_dosyasi> [secenekler]
```

### Seçenekler

| Bayrak | Açıklama |
| :--- | :--- |
| `--log <dosya>` | Tüm olay loglarını belirtilen dosyaya kaydeder |
| `--summary-file <dosya>` | Performans özet raporunu dosyaya da kaydeder |
| `--quiet` | 60 sn'lik deneylerde yüksek frekanslı logları terminale basmaz (I/O darboğazını önler) |
| `--deadlock-mode` | Deney 3 için zıt kilit sıralamasıyla (`A→B` vs `B→A`) yapay deadlock üretir |
| `-h`, `--help` | Yardım mesajını gösterir |

### Örnek ve Deney Çalıştırmaları

```bash
make run-example   # PDF sayfa 3 örneği (20 sn)
make run-exp1      # Deney 1: Düşük yük (60 sn)
make run-exp2      # Deney 2: Yüksek yük (60 sn)
make run-exp3      # Deney 3: Kilitlenme / --deadlock-mode (60 sn)
make run-exp4      # Deney 4: Darboğaz (60 sn)
make run-exp5      # Deney 5: Döngüsel bağımlılık (60 sn)
```

## Yapılandırma Dosyası Biçimi

* `A[22]` — `A` tamponunun kapasitesi
* `t:60` — Çalışma süresi (saniye)
* `P1>A` — `P1` üreticisi `A` tamponuna yazar
* `A>C1` — `C1` tüketicisi `A` tamponundan okur
* `B>C3>A` — `C3` dönüştürücü tüketicisi `B`'den okur, işler ve `A`'ya yazar
* `P1:10` / `C1:10` — Milisaniye cinsinden üretim/işleme aralığı
* `//` — Tam satır ve satır içi yorum satırı desteği

## Ek Test: Tampon Seviyesinde Kilitlenme

```bash
./sim configs/ek_tampon_deadlock.cfg
```

Bu senaryoda `--deadlock-mode` kullanılmaz; iki dönüştürücü birbirinin dolu tamponunu beklediği için kilitlenme kendiliğinden oluşur.
