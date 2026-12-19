/* test_logger.c — logger.c için çok iş parçacıklı test (Kişi 2).
 * 8 iş parçacığı aynı anda 20000'er satır yazar. Sonra dosya okunup:
 *   - satır sayısı tam 160000 mü,
 *   - her satır "[s.ms] Tn sıra" biçiminde ve bütün mü (karışma yok),
 *   - her iş parçacığının satırları kendi içinde sıralı mı,
 *   - zaman damgaları hiç geri gitmiyor mu
 * denetlenir. Klasörü olmayan bir yola açarak mkdir de denenir. */
#include "../../src/common/ortak.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N_THREADS 8
#define N_LINES   20000
#define LOG_PATH  "build/test_girdi/cikti/alt/klasor/test_logger.log"

static int failures = 0;

#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stdout, "  BAŞARISIZ: %s (satır %d)\n", #cond, __LINE__); \
            failures++;                                                     \
        }                                                                   \
    } while (0)

static void *writer(void *arg)
{
    int id = (int)(long)arg;
    char who[8];

    snprintf(who, sizeof who, "T%d", id);
    for (int i = 0; i < N_LINES; i++)
        log_event(who, "sıra %d", i);
    return NULL;
}

int main(void)
{
    pthread_t th[N_THREADS];
    int next[N_THREADS] = { 0 };
    long total = 0, bad = 0, unordered = 0, time_back = 0;
    long last_ms = -1;
    char line[1024], longmsg[2000];
    FILE *f;

    if (system("rm -rf build/test_girdi/cikti") != 0)
        puts("uyarı: eski test klasörü silinemedi");
    CHECK(log_open(LOG_PATH, false));

    for (long i = 0; i < N_THREADS; i++)
        CHECK(pthread_create(&th[i], NULL, writer, (void *)i) == 0);
    for (int i = 0; i < N_THREADS; i++)
        CHECK(pthread_join(th[i], NULL) == 0);

    /* Çok uzun mesaj kesilmeli, taşma olmamalı. */
    memset(longmsg, 'x', sizeof longmsg - 1);
    longmsg[sizeof longmsg - 1] = '\0';
    log_event("UZUN", "%s", longmsg);
    log_close();
    log_close();                    /* ikinci kapatma zararsız olmalı */

    f = fopen(LOG_PATH, "r");
    CHECK(f != NULL);
    if (f == NULL)
        return 1;

    while (fgets(line, sizeof line, f) != NULL) {
        long sec, ms;
        int tid, seq, used = 0;

        if (strncmp(line, "[", 1) == 0 && strstr(line, " UZUN ") != NULL) {
            CHECK(strstr(line, "...\n") != NULL);
            continue;
        }
        total++;
        if (sscanf(line, "[%ld.%3ld] T%d sıra %d\n%n", &sec, &ms, &tid, &seq, &used) != 4 ||
            used == 0 || tid < 0 || tid >= N_THREADS) {
            bad++;
            continue;
        }
        if (seq != next[tid])
            unordered++;
        next[tid] = seq + 1;
        if (sec * 1000 + ms < last_ms)
            time_back++;
        last_ms = sec * 1000 + ms;
    }
    fclose(f);

    printf("satır: %ld (beklenen %d), bozuk: %ld, sırasız: %ld, geri giden zaman: %ld\n",
           total, N_THREADS * N_LINES, bad, unordered, time_back);
    CHECK(total == (long)N_THREADS * N_LINES);
    CHECK(bad == 0);
    CHECK(unordered == 0);
    CHECK(time_back == 0);
    for (int i = 0; i < N_THREADS; i++)
        CHECK(next[i] == N_LINES);

    /* Açılamayan yol false döndürmeli. */
    CHECK(!log_open("/proc/olmayan/klasor/x.log", false));
    log_close();

    if (failures == 0)
        puts("test_logger: TÜM TESTLER GEÇTİ");
    else
        printf("test_logger: %d denetim başarısız\n", failures);
    return failures == 0 ? 0 : 1;
}
