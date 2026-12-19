/* metrics.c — Performans ölçümü ve rapor (terminal tablosu + CSV).
 * Sahibi: Kişi 3. join'den sonra, tek iş parçacığından (main) çağrılır;
 * hiçbir kilit tutmaz ve tutmaz da gerektirmez. */
#include "common/ortak.h"
#include <stdio.h>
#include <time.h>
#include <sys/resource.h>

/* metrics_start'ta kaydedilen başlangıç zamanı (now_ns). Yalnızca main
 * iş parçacığı tarafından yazılıp okunduğu için kilitsizdir. */
static long long g_start_ns;

/* Ölçüm başlangıç zamanını kaydeder. Kilit: tutmaz. */
void metrics_start(void)
{
    g_start_ns = now_ns();
}

/* cfg'deki istatistiklerden ekrana bir rapor tablosu yazar ve csv_path
 * dosyasına bir özet satır ekler (dosya yoksa/boşsa önce başlık yazılır).
 * Kilit: tutmaz; bütün iş parçacıkları join edildikten sonra çağrılır,
 * bu yüzden Worker/Buffer alanlarını kilitsiz okumak güvenlidir. */
void metrics_report(const Config *cfg, const char *csv_path)
{
    long long end_ns = now_ns();
    double elapsed_s = (double)(end_ns - g_start_ns) / 1e9;
    if (elapsed_s <= 0.0) {
        elapsed_s = (double)cfg->duration_s; /* süre ölçülemediyse yedek */
    }

    long total_produced = 0, total_consumed = 0;
    long producer_produced = 0;          /* yalnızca üretici (P) iş parçacıkları */
    long total_lock_waits = 0, total_cond_waits = 0;
    long long total_lock_wait_ns = 0, total_cond_wait_ns = 0;
    long total_victims = 0;

    for (int i = 0; i < cfg->thread_count; i++) {
        const ThreadStats *s = &cfg->threads[i].stats;
        total_produced      += s->produced;
        if (cfg->threads[i].is_producer)
            producer_produced += s->produced;
        total_consumed      += s->consumed;
        total_lock_waits    += s->lock_waits;
        total_cond_waits    += s->cond_waits;
        total_lock_wait_ns  += s->lock_wait_ns;
        total_cond_wait_ns  += s->cond_wait_ns;
        total_victims       += s->victim_count;
    }

    long total_waits = total_lock_waits + total_cond_waits;
    double avg_wait_ms = total_waits > 0
        ? ((double)(total_lock_wait_ns + total_cond_wait_ns) / 1e6) / (double)total_waits
        : 0.0;
    double avg_lock_wait_ms = total_lock_waits > 0
        ? ((double)total_lock_wait_ns / 1e6) / (double)total_lock_waits
        : 0.0;
    double avg_cond_wait_ms = total_cond_waits > 0
        ? ((double)total_cond_wait_ns / 1e6) / (double)total_cond_waits
        : 0.0;

    /* Tüketim verimi: bütün tüketimler / süre. Öğeler tamponlar arasında
     * dolaşıyorsa (deney 5) her aktarım ayrı sayılır.
     * Üretici verimi: yalnızca üretici (P) iş parçacıklarının ürettiği / süre;
     * sisteme saniyede giren yeni öğe sayısıdır. */
    double throughput = elapsed_s > 0.0 ? (double)total_consumed / elapsed_s : 0.0;
    double producer_throughput = elapsed_s > 0.0 ? (double)producer_produced / elapsed_s : 0.0;

    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    double cpu_user_s = (double)ru.ru_utime.tv_sec + (double)ru.ru_utime.tv_usec / 1e6;
    double cpu_sys_s  = (double)ru.ru_stime.tv_sec + (double)ru.ru_stime.tv_usec / 1e6;

    long dl = dl_count();
    double dl_per_min = elapsed_s > 0.0 ? (double)dl / (elapsed_s / 60.0) : 0.0;

    /* ---------- Ekrana tablo ---------- */
    printf("\n==================== PERFORMANS RAPORU ====================\n");
    printf("Süre                     : %.2f sn (yapılandırma: %d sn)\n", elapsed_s, cfg->duration_s);
    printf("Toplam üretilen          : %ld\n", total_produced);
    printf("Toplam tüketilen         : %ld\n", total_consumed);
    printf("Üretici verimi           : %.2f öğe/sn\n", producer_throughput);
    printf("Tüketim verimi           : %.2f öğe/sn\n", throughput);
    printf("Ortalama bekleme (tüm)   : %.3f ms\n", avg_wait_ms);
    printf("  - kilit bekleme ort.   : %.3f ms (%ld bekleme)\n", avg_lock_wait_ms, total_lock_waits);
    printf("  - koşul bekleme ort.   : %.3f ms (%ld bekleme)\n", avg_cond_wait_ms, total_cond_waits);
    printf("CPU kullanımı            : %.3f sn kullanıcı, %.3f sn sistem\n", cpu_user_s, cpu_sys_s);
    printf("Kilitlenme sayısı        : %ld (%.2f / dakika)\n", dl, dl_per_min);
    printf("Kurban seçilme sayısı    : %ld\n", total_victims);

    /* Başlıklar Türkçe karakter (çok baytlı UTF-8) içerdiği için %-8s ile
     * değil, veri satırlarının sütun genişliklerine elle hizalanmış sabit
     * metin olarak yazılır (printf genişliği bayt sayar, harf saymaz). */
    printf("\n-- İş parçacığı başına bloke süre --\n");
    printf("İsim       Üretilen  Tüketilen      Kilit(ms)      Koşul(ms)\n");
    for (int i = 0; i < cfg->thread_count; i++) {
        const Worker *w = &cfg->threads[i];
        printf("%-8s %10ld %10ld %14.3f %14.3f\n",
               w->name, w->stats.produced, w->stats.consumed,
               (double)w->stats.lock_wait_ns / 1e6, (double)w->stats.cond_wait_ns / 1e6);
    }

    printf("\n-- Tampon başına çekişme --\n");
    printf("İsim         Ekleme    Çıkarma   Kapasite      Çekişme\n");
    for (int i = 0; i < cfg->buffer_count; i++) {
        const Buffer *b = &cfg->buffers[i];
        printf("%-8s %10ld %10ld %10d %12ld\n",
               b->name, b->total_put, b->total_get, b->capacity,
               (long)atomic_load(&b->contended));
    }
    printf("=============================================================\n\n");

    /* ---------- CSV (ekleme kipinde; dosya yeni/boşsa önce başlık) ----------
     * Sütun adları, tablo programlarında sorunsuz açılsın diye bilerek ASCII
     * yazılır (Türkçe karaktersiz). */
    if (csv_path == NULL) return;

    bool need_header = true;
    FILE *check = fopen(csv_path, "r");
    if (check != NULL) {
        fseek(check, 0, SEEK_END);
        need_header = (ftell(check) == 0);
        fclose(check);
    }

    FILE *f = fopen(csv_path, "a");
    if (f == NULL) {
        fprintf(stderr, "UYARI: CSV dosyasi acilamadi: %s\n", csv_path);
        return;
    }

    if (need_header) {
        fprintf(f,
                "zaman_damgasi,sure_s,tampon_sayisi,is_parcacigi_sayisi,"
                "toplam_uretilen,toplam_tuketilen,uretici_verimi_oge_sn,tuketim_verimi_oge_sn,"
                "ort_bekleme_ms,ort_kilit_bekleme_ms,ort_kosul_bekleme_ms,"
                "cpu_kullanici_s,cpu_sistem_s,kilitlenme_sayisi,kilitlenme_dk_sikligi,"
                "kurban_sayisi\n");
    }

    time_t now = time(NULL);
    char ts[32];
    struct tm tm_buf;
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", localtime_r(&now, &tm_buf));

    fprintf(f, "%s,%.2f,%d,%d,%ld,%ld,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%ld,%.3f,%ld\n",
            ts, elapsed_s, cfg->buffer_count, cfg->thread_count,
            total_produced, total_consumed, producer_throughput, throughput,
            avg_wait_ms, avg_lock_wait_ms, avg_cond_wait_ms,
            cpu_user_s, cpu_sys_s, dl, dl_per_min, total_victims);

    fclose(f);
}
