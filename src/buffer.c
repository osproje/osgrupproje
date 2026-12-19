/* buffer.c — Sınırlı (bounded) dairesel tampon: ekleme, çıkarma, dolu/boş.
 * Sahibi: Kişi 1. Şimdilik iskelet: gövdeler boş. */
#include "common/ortak.h"

/* Tampon belleğini, mutex'i ve koşul değişkenlerini hazırlar
 * (name ve capacity dolu gelir). Kilit: tutmaz; iş parçacıkları başlamadan
 * çağrılır. TODO (Kişi 1). */
bool buffer_init(Buffer *b)
{
    (void)b;
    return false;
}

/* buffer_init'in ayırdıklarını serbest bırakır.
 * Kilit: tutmaz; bütün iş parçacıkları join edildikten sonra çağrılır.
 * TODO (Kişi 1). */
void buffer_destroy(Buffer *b)
{
    (void)b;
}

/* Tampon dolu mu? Kilit: b->mutex çağıranın elindedir. TODO (Kişi 1). */
bool buffer_is_full(const Buffer *b)
{
    (void)b;
    return false;
}

/* Tampon boş mu? Kilit: b->mutex çağıranın elindedir. TODO (Kişi 1). */
bool buffer_is_empty(const Buffer *b)
{
    (void)b;
    return false;
}

/* item'ı tampona ekler; doluysa not_full üzerinde bekler.
 * Kilit: girişte tutulmaz; içeride sync_lock/sync_unlock ile alınıp
 * bırakılır. TODO (Kişi 1). */
SyncResult buffer_put(Worker *w, Buffer *b, int item)
{
    (void)w;
    (void)b;
    (void)item;
    return SYNC_STOP;
}

/* Tampondan bir öğe çıkarıp *item'a yazar; boşsa not_empty üzerinde bekler.
 * Kilit: girişte tutulmaz; içeride sync_lock/sync_unlock ile alınıp
 * bırakılır. TODO (Kişi 1). */
SyncResult buffer_get(Worker *w, Buffer *b, int *item)
{
    (void)w;
    (void)b;
    (void)item;
    return SYNC_STOP;
}

/* Yer varsa item'ı ekler ve true döner; doluysa beklemeden false döner.
 * Kilit: b->mutex çağıranın elindedir. TODO (Kişi 1). */
bool buffer_try_put_locked(Buffer *b, int item)
{
    (void)b;
    (void)item;
    return false;
}

/* Öğe varsa *item'a yazar ve true döner; boşsa beklemeden false döner.
 * Kilit: b->mutex çağıranın elindedir. TODO (Kişi 1). */
bool buffer_try_get_locked(Buffer *b, int *item)
{
    (void)b;
    (void)item;
    return false;
}
