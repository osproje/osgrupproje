/* consumer.c — Tüketici (ve isteğe bağlı yeniden üretici) iş parçacığı.
 * Sahibi: Kişi 2. İskelet Kişi 1 tarafından oluşturuldu; gövde boş. */
#include "common/ortak.h"

/* Tüketici döngüsü; arg bir Worker*'dır.
 * Kilit: tampon kilitlerini yalnızca buffer_* / sync_* üzerinden alır.
 * TODO (Kişi 2). */
void *consumer_main(void *worker)
{
    (void)worker;
    return NULL;
}
