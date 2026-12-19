/* main.c — Programın giriş noktası: yapılandırmayı yükler, tamponları ve
 * iş parçacıklarını başlatır, süre dolunca durdurur ve raporlar.
 * Sahibi: Kişi 1. Şimdilik iskelet: gövde boş. */
#include "common/ortak.h"

Config      g_cfg;              /* ortak.h'deki extern tanımı */
atomic_bool g_stop = false;     /* süre dolunca true yapılır */

/* Giriş noktası. Kilit: tutmaz. TODO (Kişi 1). */
int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return 0;
}
