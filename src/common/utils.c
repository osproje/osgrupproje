/* utils.c — Ortak yardımcı fonksiyonlar (zaman ölçümü, uyuma). */
#include "ortak.h"

#include <errno.h>
#include <stdio.h>
#include <time.h>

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

/* Çağıran iş parçacığını ms milisaniye uyutur (nanosleep). Bir sinyal
 * uykuyu bölerse (EINTR) kalan süre kadar yeniden uyur. ms <= 0 ise hemen döner.
 * sleep() yalnızca tam saniye uyuttuğu, yapılandırmadaki süreler ise
 * milisaniye olduğu için onun yerine nanosleep kullanılır.
 * Kilit: hiçbir kilit almaz. Tampon kilidi tutarken çağrılmamalıdır; tek
 * istisna, kilitlenmeyi bilerek oluşturan iki kilitli kiptir (deney 3). */
void sleep_ms(int ms)
{
    if (ms <= 0)
        return;

    struct timespec ts = {
        .tv_sec  = ms / 1000,
        .tv_nsec = (long)(ms % 1000) * 1000000L,
    };
    while (nanosleep(&ts, &ts) != 0) {
        if (errno != EINTR) {
            perror("nanosleep");
            return;
        }
    }
}
