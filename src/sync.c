/* sync.c — Tampon kilitlerini alan/bırakan tek modül; ölçüm, log ve
 * kilitlenme izleyicisine (dl_*) bildirim burada yapılır.
 * Sahibi: Kişi 1. Şimdilik iskelet: gövdeler boş. */
#include "common/ortak.h"

/* w iş parçacığı adına b->mutex'i alır; bekleme süresini ölçer, loglar
 * ve dl_wait_begin/dl_acquired ile izleyiciye bildirir.
 * Kilit: SYNC_OK dönünce b->mutex çağıranın elindedir; aksi hâlde değildir.
 * TODO (Kişi 1). */
SyncResult sync_lock(Worker *w, Buffer *b)
{
    (void)w;
    (void)b;
    return SYNC_STOP;
}

/* w iş parçacığı adına b->mutex'i bırakır, loglar ve dl_released çağırır.
 * Kilit: girişte b->mutex tutulur; çıkışta bırakılmıştır. TODO (Kişi 1). */
void sync_unlock(Worker *w, Buffer *b)
{
    (void)w;
    (void)b;
}

/* b'nin kind koşul değişkeninde (not_full / not_empty) bekler; süreyi ölçer.
 * Her zaman while döngüsü içinde çağrılır (sahte uyanma).
 * Kilit: girişte ve çıkışta b->mutex tutulur (bekleme sırasında bırakılır).
 * TODO (Kişi 1). */
SyncResult sync_wait(Worker *w, Buffer *b, WaitKind kind)
{
    (void)w;
    (void)b;
    (void)kind;
    return SYNC_STOP;
}
