/* main.c — Programın giriş noktası.
 * Yapılandırmayı yükler, tamponları ve iş parçacıklarını başlatır, süre
 * dolunca (ya da Ctrl+C gelince) hepsini durdurur, raporlar ve temizler.
 * Sahibi: Kişi 1.
 *
 * Kullanım: ./proje <yapılandırma dosyası> [-q]
 *   -q : log terminale basılmaz, yalnızca dosyaya yazılır.
 * Çıktılar: logs/<ad>.log (olay günlüğü), logs/<ad>.csv (metrikler);
 *   <ad>, yapılandırma dosyasının uzantısız adıdır (configs/deney1.txt -> deney1).
 *
 * Sinyaller: SIGINT (Ctrl+C) ve SIGTERM, iş parçacıkları başlamadan önce
 * bütün iş parçacıklarında bloklanır (blok maskesi yeni iş parçacıklarına
 * miras geçer). Sinyali yalnızca main, sigtimedwait ile süre beklerken alır;
 * böylece sinyal işleyicisi (handler) ve onun yarış sorunları olmaz.
 * Kapanış başladıktan sonra main'de blok kaldırılır: ikinci Ctrl+C programı
 * zorla sonlandırır.
 *
 * Çıkış kodları: 0 başarılı, 1 çalışma hatası / tutarsızlık, 2 hatalı kullanım. */
#include "common/ortak.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define LOG_DIR  "logs"
#define PATH_LEN 256

Config      g_cfg;              /* ortak.h'deki extern tanımı */
atomic_bool g_stop = false;     /* süre dolunca ya da Ctrl+C gelince true yapılır */

/* Kullanım bilgisini stderr'e yazar. Kilit: tutmaz. */
static void usage(const char *prog)
{
    fprintf(stderr,
            "Kullanım: %s <yapılandırma dosyası> [-q]\n"
            "  -q  log terminale basılmaz, yalnızca %s/<ad>.log dosyasına yazılır\n"
            "Örnek: %s configs/deney1.txt -q\n",
            prog, LOG_DIR, prog);
}

/* Komut satırını ayrıştırır: tam olarak bir dosya yolu ve isteğe bağlı -q.
 * -q yolun önünde ya da arkasında olabilir. Hatalıysa mesaj yazıp false döner.
 * Kilit: tutmaz. */
static bool parse_args(int argc, char **argv, const char **path, bool *quiet)
{
    *path = NULL;
    *quiet = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-q") == 0) {
            *quiet = true;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "HATA: bilinmeyen seçenek: %s\n", argv[i]);
            return false;
        } else if (*path == NULL) {
            *path = argv[i];
        } else {
            fprintf(stderr, "HATA: birden fazla yapılandırma dosyası verildi: %s\n", argv[i]);
            return false;
        }
    }
    if (*path == NULL) {
        fprintf(stderr, "HATA: yapılandırma dosyası verilmedi\n");
        return false;
    }
    return true;
}

/* Yapılandırma dosyasının açılabildiğini önceden denetler; açılamazsa
 * nedenini (errno) yazar. Ayrıştırma hatalarını config_load kendisi bildirir.
 * Kilit: tutmaz. */
static bool check_readable(const char *path)
{
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        fprintf(stderr, "HATA: yapılandırma dosyası açılamadı: %s: %s\n",
                path, strerror(errno));
        return false;
    }
    fclose(f);
    return true;
}

/* "configs/deney1.txt" -> out = "<LOG_DIR>/deney1<ext>". Yol sığmazsa false.
 * Kilit: tutmaz. */
static bool make_out_path(char *out, size_t size, const char *cfg_path, const char *ext)
{
    const char *base = strrchr(cfg_path, '/');
    base = base ? base + 1 : cfg_path;
    size_t len = strcspn(base, ".");            /* uzantıyı at */
    if (len == 0)
        len = strlen(base);                     /* ".gizli" gibi adlar */
    int n = snprintf(out, size, "%s/%.*s%s", LOG_DIR, (int)len, base, ext);
    if (n < 0 || (size_t)n >= size) {
        fprintf(stderr, "HATA: çıktı dosyası yolu çok uzun\n");
        return false;
    }
    return true;
}

/* LOG_DIR klasörünü oluşturur; zaten varsa sorun değildir. Kilit: tutmaz. */
static bool ensure_log_dir(void)
{
    if (mkdir(LOG_DIR, 0755) != 0 && errno != EEXIST) {
        fprintf(stderr, "HATA: %s klasörü oluşturulamadı: %s\n", LOG_DIR, strerror(errno));
        return false;
    }
    return true;
}

/* config_load'un doldurduğu yapının, dizi taşmasına yol açacak hatalar
 * içermediğini denetler (sayılar, sıra kimlikleri, tampon indeksleri).
 * Anlamsal kontroller (en az 3 iş parçacığı vb.) config.c'nin işidir.
 * Kilit: tutmaz; iş parçacıkları başlamadan çağrılır. */
static bool validate_config(const Config *cfg)
{
    if (cfg->duration_s <= 0) {
        fprintf(stderr, "HATA: çalışma süresi (t) pozitif olmalı: %d\n", cfg->duration_s);
        return false;
    }
    if (cfg->buffer_count < 1 || cfg->buffer_count > MAX_BUFFERS) {
        fprintf(stderr, "HATA: tampon sayısı 1..%d olmalı: %d\n", MAX_BUFFERS, cfg->buffer_count);
        return false;
    }
    if (cfg->thread_count < 1 || cfg->thread_count > MAX_THREADS) {
        fprintf(stderr, "HATA: iş parçacığı sayısı 1..%d olmalı: %d\n", MAX_THREADS, cfg->thread_count);
        return false;
    }
    for (int i = 0; i < cfg->buffer_count; i++) {
        if (cfg->buffers[i].id != i) {
            fprintf(stderr, "HATA: %s tamponunun id'si %d, sırası %d olmalı\n",
                    cfg->buffers[i].name, cfg->buffers[i].id, i);
            return false;
        }
    }
    for (int i = 0; i < cfg->thread_count; i++) {
        const Worker *w = &cfg->threads[i];
        if (w->id != i) {
            fprintf(stderr, "HATA: %s iş parçacığının id'si %d, sırası %d olmalı\n",
                    w->name, w->id, i);
            return false;
        }
        int bufs[4] = { w->in_buf, w->out_buf, w->lock_order[0], w->lock_order[1] };
        for (int k = 0; k < 4; k++) {
            if (bufs[k] != NO_BUFFER && (bufs[k] < 0 || bufs[k] >= cfg->buffer_count)) {
                fprintf(stderr, "HATA: %s geçersiz tampon indeksi kullanıyor: %d\n",
                        w->name, bufs[k]);
                return false;
            }
        }
    }
    return true;
}

/* Her iş parçacığı için pthread_create çağırır (üreticiye producer_main,
 * tüketiciye consumer_main). Başlatılabilen iş parçacığı sayısını döndürür;
 * thread_count'tan küçükse biri başlatılamamıştır (mesaj yazılır).
 * Kilit: tutmaz. */
static int start_workers(Config *cfg)
{
    for (int i = 0; i < cfg->thread_count; i++) {
        Worker *w = &cfg->threads[i];
        memset(&w->stats, 0, sizeof w->stats);          /* çalışma zamanı alanları */
        atomic_store(&w->victim, false);
        int rc = pthread_create(&w->handle, NULL,
                                w->is_producer ? producer_main : consumer_main, w);
        if (rc != 0) {
            fprintf(stderr, "HATA: %s iş parçacığı başlatılamadı: %s\n", w->name, strerror(rc));
            return i;
        }
    }
    return cfg->thread_count;
}

/* İlk n iş parçacığını join eder. g_stop önceden true yapılmış olmalıdır.
 * Join hatası programlama hatasıdır: yazılır, false döner, diğerleri yine beklenir.
 * Kilit: tutmaz. */
static bool join_workers(Config *cfg, int n)
{
    bool ok = true;
    for (int i = 0; i < n; i++) {
        int rc = pthread_join(cfg->threads[i].handle, NULL);
        if (rc != 0) {
            fprintf(stderr, "HATA: %s beklenemedi (pthread_join): %s\n",
                    cfg->threads[i].name, strerror(rc));
            ok = false;
        }
    }
    return ok;
}

/* seconds saniye boyunca ya da sigs kümesindeki bir sinyal gelene kadar bekler.
 * Dönüş: süre dolduysa 0, sinyal geldiyse sinyal numarası, beklenmeyen
 * hatada -1. Kilit: tutmaz. */
static int wait_duration(int seconds, const sigset_t *sigs)
{
    long long end = now_ns() + (long long)seconds * 1000000000LL;
    for (;;) {
        long long left = end - now_ns();
        if (left <= 0)
            return 0;
        struct timespec ts = {
            .tv_sec  = (time_t)(left / 1000000000LL),
            .tv_nsec = (long)(left % 1000000000LL),
        };
        int sig = sigtimedwait(sigs, NULL, &ts);
        if (sig > 0)
            return sig;
        if (errno != EAGAIN && errno != EINTR) {        /* EAGAIN: süre doldu */
            perror("sigtimedwait");
            return -1;
        }
    }
}

/* Her tamponda total_put == total_get + count değişmezini denetler ve
 * sonucu yazar. Kilit: tutmaz; bütün iş parçacıkları join edildikten sonra
 * çağrılır (tampon alanları artık yalnızca main tarafından okunur). */
static bool check_buffers(const Config *cfg)
{
    bool ok = true;
    printf("\nTampon tutarlılığı (total_put == total_get + count):\n");
    for (int i = 0; i < cfg->buffer_count; i++) {
        const Buffer *b = &cfg->buffers[i];
        bool good = b->total_put == b->total_get + b->count;
        printf("  %-3s put=%ld get=%ld kalan=%d  %s\n",
               b->name, b->total_put, b->total_get, b->count, good ? "TAMAM" : "HATA");
        log_event("main", "%s tutarlılık: put=%ld get=%ld kalan=%d %s",
                  b->name, b->total_put, b->total_get, b->count, good ? "TAMAM" : "HATA");
        ok = ok && good;
    }
    return ok;
}

/* Programın akışı: argümanlar -> sinyal maskesi -> config_load -> log_open ->
 * buffer_init -> dl_start -> metrics_start -> iş parçacıkları -> bekleme ->
 * g_stop -> join -> dl_stop -> metrics_report -> tutarlılık -> log_close ->
 * buffer_destroy. Yarıda hata olursa o ana kadar kurulanlar ters sırayla
 * geri alınır; başlamış iş parçacıkları g_stop ile durdurulup beklenir.
 * Kilit: tampon kilidi tutmaz. */
int main(int argc, char **argv)
{
    const char *cfg_path;
    bool quiet;
    if (!parse_args(argc, argv, &cfg_path, &quiet)) {
        usage(argv[0]);
        return 2;
    }

    /* SIGINT/SIGTERM'i bu iş parçacığında ve sonra açılacak hepsinde blokla. */
    sigset_t sigs;
    sigemptyset(&sigs);
    sigaddset(&sigs, SIGINT);
    sigaddset(&sigs, SIGTERM);
    int rc = pthread_sigmask(SIG_BLOCK, &sigs, NULL);
    if (rc != 0) {
        fprintf(stderr, "HATA: pthread_sigmask: %s\n", strerror(rc));
        return 1;
    }

    char log_path[PATH_LEN], csv_path[PATH_LEN];
    if (!check_readable(cfg_path))
        return 1;
    if (!config_load(cfg_path, &g_cfg)) {
        fprintf(stderr, "HATA: yapılandırma yüklenemedi: %s\n", cfg_path);
        return 1;
    }
    if (!validate_config(&g_cfg))
        return 1;
    if (!make_out_path(log_path, sizeof log_path, cfg_path, ".log") ||
        !make_out_path(csv_path, sizeof csv_path, cfg_path, ".csv") ||
        !ensure_log_dir())
        return 1;
    if (!log_open(log_path, !quiet)) {
        fprintf(stderr, "HATA: log dosyası açılamadı: %s\n", log_path);
        return 1;
    }

    /* Bundan sonra hata olursa 'cleanup' kurulanları geri alır. */
    int  exit_code = 1;
    int  buffers_ready = 0;
    int  started = 0;
    bool dl_running = false;

    for (; buffers_ready < g_cfg.buffer_count; buffers_ready++) {
        if (!buffer_init(&g_cfg.buffers[buffers_ready])) {
            fprintf(stderr, "HATA: %s tamponu hazırlanamadı\n",
                    g_cfg.buffers[buffers_ready].name);
            goto cleanup;
        }
    }
    if (!dl_start()) {
        fprintf(stderr, "HATA: kilitlenme izleyicisi başlatılamadı\n");
        goto cleanup;
    }
    dl_running = true;

    metrics_start();
    log_event("main", "başladı: %d tampon, %d iş parçacığı, %d sn",
              g_cfg.buffer_count, g_cfg.thread_count, g_cfg.duration_s);
    printf("Çalışıyor: %s (%d sn, Ctrl+C ile erken bitirilebilir)  log: %s\n",
           cfg_path, g_cfg.duration_s, log_path);
    fflush(stdout);

    started = start_workers(&g_cfg);
    if (started < g_cfg.thread_count)
        goto cleanup;           /* başlamış olanları cleanup durdurup bekler; rapor yok */

    int sig = wait_duration(g_cfg.duration_s, &sigs);
    atomic_store(&g_stop, true);
    if (sig > 0) {
        const char *sig_name = (sig == SIGINT) ? "SIGINT (Ctrl+C)" : "SIGTERM";
        printf("\n%s alındı, iş parçacıkları durduruluyor "
               "(zorla çıkmak için tekrar Ctrl+C)...\n", sig_name);
        log_event("main", "%s alındı, durduruluyor", sig_name);
    } else {
        log_event("main", "süre doldu, durduruluyor");
    }
    fflush(stdout);

    /* Kapanış başladı: ikinci Ctrl+C artık main'e varsayılan davranışla
     * (sonlandırma) ulaşsın. */
    rc = pthread_sigmask(SIG_UNBLOCK, &sigs, NULL);
    if (rc != 0)
        fprintf(stderr, "UYARI: pthread_sigmask: %s\n", strerror(rc));

    bool joined = join_workers(&g_cfg, started);
    started = 0;
    dl_stop();
    dl_running = false;

    metrics_report(&g_cfg, csv_path);
    bool consistent = check_buffers(&g_cfg);
    exit_code = (joined && consistent && sig >= 0) ? 0 : 1;

cleanup:
    if (started > 0) {
        atomic_store(&g_stop, true);
        join_workers(&g_cfg, started);
    }
    if (dl_running)
        dl_stop();
    log_close();
    for (int i = 0; i < buffers_ready; i++)
        buffer_destroy(&g_cfg.buffers[i]);
    return exit_code;
}
