/* tests/test_metrics.c — metrics.c için elle kurulmuş Config ile test.
 * Sahibi: İlhan Yiğit Şenel. Bu dalda src/common/utils.c hâlâ iskelet
 * (now_ns 0 döner) olduğundan elapsed_s <= 0 çıkar; metrics_report'un bu
 * durumdaki yedek yoluna (elapsed_s <= 0 ise cfg->duration_s kullan) göre
 * doğrulama yapar. main dalındaki gerçek utils.c ile birleşince gerçek
 * süre ölçülür, test yine geçer.
 *
 * Paylaşılan Makefile'a dokunmaz; şu şekilde derlenip çalıştırılır:
 *   gcc -std=c11 -D_GNU_SOURCE -Wall -Wextra -pthread -Isrc \
 *       -o build_test/test_metrics tests/test_metrics.c \
 *       src/metrics.c src/deadlock.c src/logger.c src/common/utils.c
 *   ./build_test/test_metrics /tmp/test_metrics.csv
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
    const char *csv_path = (argc > 1) ? argv[1] : "/tmp/test_metrics.csv";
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

    printf("metrics_report cagriliyor...\n");
    metrics_start();
    metrics_report(&g_cfg, csv_path);

    FILE *f = fopen(csv_path, "r");
    check("CSV dosyasi olusturuldu", f != NULL);
    if (f != NULL) {
        char header[1024];
        char row[1024];
        bool has_header = (fgets(header, sizeof(header), f) != NULL);
        bool has_row = (fgets(row, sizeof(row), f) != NULL);
        check("CSV basligi yazildi", has_header && strstr(header, "verim_oge_sn") != NULL);
        check("CSV veri satiri yazildi", has_row);
        if (has_row) {
            check("veri satirinda toplam_uretilen=100 var", strstr(row, ",100,") != NULL);
        }
        fclose(f);
    }

    /* İkinci çağrı: başlık tekrar yazılmamalı (dosya artık boş değil). */
    metrics_report(&g_cfg, csv_path);
    f = fopen(csv_path, "r");
    int line_count = 0;
    char buf[1024];
    while (fgets(buf, sizeof(buf), f) != NULL) line_count++;
    fclose(f);
    check("ikinci cagridan sonra tek baslik + iki veri satiri (3 satir)", line_count == 3);

    remove(csv_path);

    if (failures == 0) {
        printf("\nTUM TESTLER GECTI\n");
        return 0;
    }
    printf("\n%d TEST BASARISIZ\n", failures);
    return 1;
}
