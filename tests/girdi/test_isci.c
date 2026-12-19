/* test_isci.c — producer.c / consumer.c / iki_kilit.c için uçtan uca test
 * Gerçek çekirdek (sync.c, buffer.c, utils.c, main.c) yerine
 * sahte_cekirdek.c ile bağlanır.
 *
 * Her senaryoda yapılandırma config_load ile okunur, iş parçacıkları
 * gerçekten başlatılır, kısa bir süre sonra g_stop ile durdurulur ve:
 *   - hepsi 3 saniye içinde bitiyor mu (takılma yok),
 *   - her tamponda eklenen == alınan + kalan mı,
 *   - iş parçacıklarının sayaçları tamponların sayaçlarıyla birebir tutuyor mu
 *     (hiç öğe kaybolmuyor ya da iki kez sayılmıyor),
 *   - her tampona gerçekten veri akmış mı
 * denetlenir. */
#include "../../src/common/ortak.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

extern atomic_long g_sahte_kurban;

static int failures = 0;

#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stdout, "  BAŞARISIZ: %s (satır %d)\n", #cond, __LINE__); \
            failures++;                                                     \
        }                                                                   \
    } while (0)

/* cfg dosyasını run_ms boyunca çalıştırır ve denetimleri yapar. */
static void senaryo(const char *ad, const char *cfg_path, const char *log_path,
                    int run_ms)
{
    long put_by_threads[MAX_BUFFERS] = { 0 };
    long get_by_threads[MAX_BUFFERS] = { 0 };
    long victims = 0;
    struct timespec ts;

    printf("--- %s (%s, %d ms)\n", ad, cfg_path, run_ms);
    atomic_store(&g_stop, false);
    atomic_store(&g_sahte_kurban, 0);

    CHECK(config_load(cfg_path, &g_cfg));
    CHECK(log_open(log_path, false));
    for (int i = 0; i < g_cfg.buffer_count; i++)
        CHECK(buffer_init(&g_cfg.buffers[i]));

    for (int i = 0; i < g_cfg.thread_count; i++) {
        Worker *w = &g_cfg.threads[i];
        CHECK(pthread_create(&w->handle, NULL,
                             w->is_producer ? producer_main : consumer_main, w) == 0);
    }

    ts.tv_sec = run_ms / 1000;
    ts.tv_nsec = (long)(run_ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
    atomic_store(&g_stop, true);

    for (int i = 0; i < g_cfg.thread_count; i++) {
        Worker *w = &g_cfg.threads[i];
        struct timespec dl;
        int rc;

        clock_gettime(CLOCK_REALTIME, &dl);
        dl.tv_sec += 3;
        rc = pthread_timedjoin_np(w->handle, NULL, &dl);
        if (rc != 0) {
            printf("  BAŞARISIZ: %s 3 sn içinde bitmedi (takıldı)\n", w->name);
            failures++;
            fflush(stdout);
            _exit(1);       /* takılan iş parçacığıyla devam edilemez */
        }
        if (w->out_buf != NO_BUFFER)
            put_by_threads[w->out_buf] += w->stats.produced;
        if (w->in_buf != NO_BUFFER)
            get_by_threads[w->in_buf] += w->stats.consumed;
        victims += w->stats.victim_count;
    }
    log_close();

    for (int i = 0; i < g_cfg.buffer_count; i++) {
        Buffer *b = &g_cfg.buffers[i];

        printf("  tampon %s: eklenen %ld, alınan %ld, kalan %d/%d, çekişme %ld\n",
               b->name, b->total_put, b->total_get, b->count, b->capacity,
               (long)atomic_load(&b->contended));
        CHECK(b->total_put == b->total_get + b->count);
        CHECK(b->count >= 0 && b->count <= b->capacity);
        CHECK(put_by_threads[i] == b->total_put);
        CHECK(get_by_threads[i] == b->total_get);
        CHECK(b->total_put > 0);
        buffer_destroy(b);
    }
    printf("  kurban seçilme: iş parçacıklarının saydığı %ld, sahte tespitin seçtiği %ld\n",
           victims, (long)atomic_load(&g_sahte_kurban));
    CHECK(victims == atomic_load(&g_sahte_kurban));
}

int main(void)
{
    senaryo("PDF örneği (normal kip, C3 yeniden üretir)",
            "tests/girdi/configs/ornek.txt", "build/test_girdi/cikti/isci_ornek.log", 1000);
    senaryo("zıt sıralı iki kilit (deney 3 benzeri)",
            "tests/girdi/configs/kilit_sirali.txt", "build/test_girdi/cikti/isci_kilit.log", 2000);
    senaryo("döngüsel bağımlılık (deney 5 benzeri)",
            "tests/girdi/configs/dongusel.txt", "build/test_girdi/cikti/isci_dongu.log", 1500);

    if (failures == 0)
        puts("test_isci: TÜM TESTLER GEÇTİ");
    else
        printf("test_isci: %d denetim başarısız\n", failures);
    return failures == 0 ? 0 : 1;
}
