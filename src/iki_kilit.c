/* iki_kilit.c — İki kilitli kip yardımcıları (deney 3).
 * Sahibi: Kişi 2. Açıklama için iki_kilit.h'ye bakın.
 * Kilitler yalnızca sync_lock / sync_unlock ile alınıp bırakılır. */
#include "iki_kilit.h"

#include <stdlib.h>

/* İş parçacığı iki kilitli kipte mi? Kilit: tutmaz. */
bool iki_kilit_kipi(const Worker *w)
{
    return w->lock_order[0] != NO_BUFFER && w->lock_order[1] != NO_BUFFER;
}

/* Kurban seçilen iş parçacığının sayacını artırır, loglar ve diğerlerine
 * fırsat vermek için 1-5 ms rastgele bekler (hep aynı anda yeniden denenip
 * tekrar kilitlenmeyi önler). Kilit: hiçbir kilit tutulmadan çağrılır. */
static void kurban_bekle(Worker *w, unsigned *seed, const Buffer *beklenen)
{
    w->stats.victim_count++;
    log_event(w->name, "kilitlenme kurbanı seçildi (%s kilidini bekliyordu); "
              "kilitlerini bıraktı, yeniden deneyecek", beklenen->name);
    sleep_ms(1 + (int)(rand_r(seed) % 5));
}

/* İki kilidi sırayla alır; ayrıntı iki_kilit.h'de.
 * Kilit: başarıda lock_order[0] ve lock_order[1] tampon kilitlerini TUTAR. */
SyncResult iki_kilit_al(Worker *w, unsigned *seed)
{
    Buffer *first  = &g_cfg.buffers[w->lock_order[0]];
    Buffer *second = &g_cfg.buffers[w->lock_order[1]];

    while (!atomic_load(&g_stop)) {
        SyncResult r = sync_lock(w, first);

        if (r == SYNC_STOP)
            return SYNC_STOP;
        if (r == SYNC_VICTIM) {             /* elimizde kilit yok */
            kurban_bekle(w, seed, first);
            continue;
        }

        /* Birinci kilit bizde. Kilit tutarken bilerek bekliyoruz: deney 3'te
         * zıt sıralı iş parçacığının araya girip ikinci kilidi alması için. */
        sleep_ms((int)(rand_r(seed) % 3));

        r = sync_lock(w, second);
        if (r == SYNC_OK)
            return SYNC_OK;

        sync_unlock(w, first);              /* ikinci alınamadı: birinciyi bırak */
        if (r == SYNC_STOP)
            return SYNC_STOP;
        kurban_bekle(w, seed, second);
    }
    return SYNC_STOP;
}

/* İki kilidi ters sırayla bırakır. Kilit: iki kilidi de tutarak çağrılır,
 * döndüğünde hiçbirini tutmaz. */
void iki_kilit_birak(Worker *w)
{
    sync_unlock(w, &g_cfg.buffers[w->lock_order[1]]);
    sync_unlock(w, &g_cfg.buffers[w->lock_order[0]]);
}
