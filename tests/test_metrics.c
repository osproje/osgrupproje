/* tests/test_metrics.c — metrics.c için elle kurulmuş Config ile test.
 * Sahibi: Kişi 3. now_ns/sleep_ms henüz Kişi 1 tarafından yazılmadığı
 * (iskelet durumunda) için metrics_report'un bu durumdaki yedek yoluna
 * (elapsed_s <= 0 ise cfg->duration_s kullan) göre doğrulama yapar.
 *
 * "make test" ile çalıştırılır; elle derlemek için (repo kökünden):
 *   gcc -std=c11 -D_GNU_SOURCE -Wall -Wextra -pthread -Isrc \
 *       -o build/test_metrics tests/test_metrics.c \
 *       src/metrics.c src/deadlock.c src/logger.c src/common/utils.c
 *   ./build/test_metrics build/test_metrics.csv
 */
#include "../src/common/ortak.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

Config      g_cfg;
atomic_bool g_stop = false;

static int failures = 0;

static void check(const char *ad, bool kosul)
{
    if (kosul) {
        printf("  [OK]   %s\n", ad);
    } else {
        printf("  [FAIL] %s\n", ad);
        failures++;
    }
}

int main(int argc, char **argv)
{
    const char *csv_path = (argc > 1) ? argv[1] : "build/test_metrics.csv";
    remove(csv_path);

    memset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.duration_s = 10;
    g_cfg.buffer_count = 2;
    g_cfg.thread_count = 3;

    strcpy(g_cfg.buffers[0].name, "A");
    g_cfg.buffers[0].capacity = 5;
    g_cfg.buffers[0].total_put = 100;
    g_cfg.buffers[0].total_get = 95;
    atomic_store(&g_cfg.buffers[0].contended, 7);

    strcpy(g_cfg.buffers[1].name, "B");
    g_cfg.buffers[1].capacity = 5;
    g_cfg.buffers[1].total_put = 50;
    g_cfg.buffers[1].total_get = 48;
    atomic_store(&g_cfg.buffers[1].contended, 2);

    strcpy(g_cfg.threads[0].name, "P1");
    g_cfg.threads[0].is_producer = true;
    g_cfg.threads[0].stats.produced = 100;
    g_cfg.threads[0].stats.lock_waits = 10;
    g_cfg.threads[0].stats.lock_wait_ns = 10000000; /* 10 ms toplam */

    strcpy(g_cfg.threads[1].name, "C1");
    g_cfg.threads[1].stats.consumed = 95;
    g_cfg.threads[1].stats.cond_waits = 5;
    g_cfg.threads[1].stats.cond_wait_ns = 5000000; /* 5 ms toplam */

    strcpy(g_cfg.threads[2].name, "C2");
    g_cfg.threads[2].stats.consumed = 48;
    g_cfg.threads[2].stats.victim_count = 2;

    printf("metrics_report çağrılıyor...\n");
    metrics_start();
    metrics_report(&g_cfg, csv_path);

    FILE *f = fopen(csv_path, "r");
    check("CSV dosyası oluşturuldu", f != NULL);
    if (f != NULL) {
        char header[1024];
        char row[1024];
        bool has_header = (fgets(header, sizeof(header), f) != NULL);
        bool has_row = (fgets(row, sizeof(row), f) != NULL);
        check("CSV başlığı yazıldı", has_header
              && strstr(header, "uretici_verimi_oge_sn") != NULL
              && strstr(header, "tuketim_verimi_oge_sn") != NULL);
        check("CSV veri satırı yazıldı", has_row);
        if (has_row) {
            check("veri satırında toplam_uretilen=100 var", strstr(row, ",100,") != NULL);
            /* Başlıktaki sıraya göre üretici ve tüketim verimini oku: süre
             * aynı olduğundan oranları 100 (yalnızca P1) / 143 (C1+C2) olmalı. */
            double uretici = -1, tuketim = -1;
            char hcopy[1024], rcopy[1024];
            snprintf(hcopy, sizeof hcopy, "%s", header);
            snprintf(rcopy, sizeof rcopy, "%s", row);
            char *hs, *rs;
            char *h = strtok_r(hcopy, ",\n", &hs);
            char *r = strtok_r(rcopy, ",\n", &rs);
            while (h != NULL && r != NULL) {
                if (strcmp(h, "uretici_verimi_oge_sn") == 0) uretici = atof(r);
                if (strcmp(h, "tuketim_verimi_oge_sn") == 0) tuketim = atof(r);
                h = strtok_r(NULL, ",\n", &hs);
                r = strtok_r(NULL, ",\n", &rs);
            }
            double oran = tuketim > 0 ? uretici / tuketim : -1;
            check("üretici verimi / tüketim verimi = 100/143",
                  oran > 100.0 / 143.0 - 0.001 && oran < 100.0 / 143.0 + 0.001);
        }
        fclose(f);
    }

    /* İkinci çağrı: başlık tekrar yazılmamalı (dosya artık boş değil). */
    metrics_report(&g_cfg, csv_path);
    f = fopen(csv_path, "r");
    int line_count = 0;
    char buf[1024];
    if (f != NULL) {
        while (fgets(buf, sizeof(buf), f) != NULL) line_count++;
        fclose(f);
    } else {
        perror(csv_path);
    }
    check("ikinci çağrıdan sonra tek başlık + iki veri satırı (3 satır)", line_count == 3);

    remove(csv_path);

    if (failures == 0) {
        printf("\nTÜM TESTLER GEÇTİ\n");
        return 0;
    }
    printf("\n%d TEST BAŞARISIZ\n", failures);
    return 1;
}
