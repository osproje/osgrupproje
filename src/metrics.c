/* metrics.c — Performans ölçümü ve rapor (terminal + CSV).
 * Sahibi: Kişi 3. İskelet Kişi 1 tarafından oluşturuldu; gövdeler boş. */
#include "common/ortak.h"

/* Ölçüm başlangıç zamanını kaydeder. Kilit: tutmaz. TODO (Kişi 3). */
void metrics_start(void)
{
}

/* cfg'deki istatistiklerden raporu yazar; csv_path'e CSV ekler.
 * Kilit: tutmaz; bütün iş parçacıkları join edildikten sonra çağrılır.
 * TODO (Kişi 3). */
void metrics_report(const Config *cfg, const char *csv_path)
{
    (void)cfg;
    (void)csv_path;
}
