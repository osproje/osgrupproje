/* utils.c — Ortak yardımcı fonksiyonlar (zaman ölçümü, uyuma). */
#include "ortak.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define SLEEP_SLICE_MS 50           /* uykuda g_stop kontrol aralığı */
#define NS_PER_MS      1000000LL

/* Monoton saatten (CLOCK_MONOTONIC) şu anki zamanı nanosaniye olarak döndürür.
 * Sistem saati ileri/geri alınsa da etkilenmez; süre ölçümü için kullanılır.
 * Kilit: hiçbir kilit tutmaz. */
long long now_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        perror("clock_gettime");
        return 0;
    }
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

/* Çağıran iş parçacığını ms milisaniye uyutur. Uyku en fazla SLEEP_SLICE_MS
 * uzunluğunda dilimlere bölünür; her dilimden sonra g_stop'a bakılır ve süre
 * dolmuşsa erken dönülür. Böylece uzun periyotlu bir iş parçacığı programın
 * kapanmasını periyodu kadar geciktirmez.
 * g_stop bilerek ilk dilimden önce denetlenmez: izleyici kısa uykularla
 * döndüğü için hemen dönülseydi kapanış sırasında boş döngüye girerdi.
 * Dilimler mutlak bitiş zamanına göre uyur, gecikmeler birikmez. Bir sinyal
 * uykuyu bölerse (EINTR) aynı ana kadar yeniden uyur. ms <= 0 ise hemen döner.
 * Kilit: hiçbir kilit almaz. Tampon kilidi tutarken çağrılmamalıdır; tek
 * istisna, kilitlenmeyi bilerek oluşturan iki kilitli kiptir (deney 3). */
void sleep_ms(int ms)
{
    if (ms <= 0)
        return;

    long long wake = now_ns();
    long long end  = wake + ms * NS_PER_MS;

    while (wake < end) {
        wake += SLEEP_SLICE_MS * NS_PER_MS;
        if (wake > end)
            wake = end;
        struct timespec ts = {
            .tv_sec  = (time_t)(wake / 1000000000LL),
            .tv_nsec = (long)(wake % 1000000000LL),
        };
        int rc;
        while ((rc = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL)) == EINTR)
            ;
        if (rc != 0) {
            fprintf(stderr, "HATA: clock_nanosleep: %s\n", strerror(rc));
            return;
        }
        if (atomic_load(&g_stop))
            return;
    }
}
