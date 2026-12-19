/* buffer.c — Sınırlı (bounded) dairesel tampon: ekleme, çıkarma, dolu/boş.
 * Kilitler yalnızca sync_lock / sync_unlock / sync_wait ile alınır.
 * Sahibi: Kişi 1. */
#include "common/ortak.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Beklenmeyen bir pthread hatasında mesaj yazıp programı durdurur.
 * Kilit: durumu fark etmez, geri dönmez. */
_Noreturn static void pthread_fatal(const char *where, int rc)
{
    fprintf(stderr, "HATA: %s: %s\n", where, strerror(rc));
    abort();
}

/* Tamponun veri dizisini, mutex'ini ve koşul değişkenlerini hazırlar.
 * name, capacity (ve id) çağıran tarafından doldurulmuş gelir.
 * Mutex ERRORCHECK türündedir: aynı iş parçacığının kilidi ikinci kez alması
 * ya da sahibi olmadığı kilidi bırakması sessiz kalmaz, hata döner.
 * Koşul değişkenleri CLOCK_MONOTONIC ile kurulur (sync_wait buna göre bekler).
 * Hata olursa o ana kadar kurulanları geri alır ve false döner.
 * Kilit: tutmaz; iş parçacıkları başlamadan çağrılır. */
bool buffer_init(Buffer *b)
{
    if (b->capacity <= 0) {
        fprintf(stderr, "HATA: %s tamponunun kapasitesi geçersiz: %d\n",
                b->name, b->capacity);
        return false;
    }

    b->count = b->head = b->tail = 0;
    b->total_put = b->total_get = 0;
    atomic_init(&b->contended, 0);

    b->data = malloc((size_t)b->capacity * sizeof *b->data);
    if (b->data == NULL) {
        perror("malloc");
        return false;
    }

    int rc;
    pthread_mutexattr_t ma;
    if ((rc = pthread_mutexattr_init(&ma)) != 0) {
        fprintf(stderr, "HATA: pthread_mutexattr_init: %s\n", strerror(rc));
        goto err_data;
    }
    if ((rc = pthread_mutexattr_settype(&ma, PTHREAD_MUTEX_ERRORCHECK)) != 0) {
        fprintf(stderr, "HATA: pthread_mutexattr_settype: %s\n", strerror(rc));
        pthread_mutexattr_destroy(&ma);
        goto err_data;
    }
    rc = pthread_mutex_init(&b->mutex, &ma);
    pthread_mutexattr_destroy(&ma);
    if (rc != 0) {
        fprintf(stderr, "HATA: pthread_mutex_init: %s\n", strerror(rc));
        goto err_data;
    }

    pthread_condattr_t ca;
    if ((rc = pthread_condattr_init(&ca)) != 0) {
        fprintf(stderr, "HATA: pthread_condattr_init: %s\n", strerror(rc));
        goto err_mutex;
    }
    if ((rc = pthread_condattr_setclock(&ca, CLOCK_MONOTONIC)) != 0) {
        fprintf(stderr, "HATA: pthread_condattr_setclock: %s\n", strerror(rc));
        pthread_condattr_destroy(&ca);
        goto err_mutex;
    }
    if ((rc = pthread_cond_init(&b->not_full, &ca)) != 0) {
        fprintf(stderr, "HATA: pthread_cond_init: %s\n", strerror(rc));
        pthread_condattr_destroy(&ca);
        goto err_mutex;
    }
    if ((rc = pthread_cond_init(&b->not_empty, &ca)) != 0) {
        fprintf(stderr, "HATA: pthread_cond_init: %s\n", strerror(rc));
        pthread_condattr_destroy(&ca);
        goto err_not_full;
    }
    pthread_condattr_destroy(&ca);
    return true;

err_not_full:
    if ((rc = pthread_cond_destroy(&b->not_full)) != 0)
        fprintf(stderr, "UYARI: %s not_full yok edilemedi: %s\n", b->name, strerror(rc));
err_mutex:
    if ((rc = pthread_mutex_destroy(&b->mutex)) != 0)
        fprintf(stderr, "UYARI: %s mutex yok edilemedi: %s\n", b->name, strerror(rc));
err_data:
    free(b->data);
    b->data = NULL;
    return false;
}

/* buffer_init'in kurduklarını yok eder ve veri dizisini serbest bırakır.
 * Kilit: tutmaz; bütün iş parçacıkları join edildikten sonra çağrılır. */
void buffer_destroy(Buffer *b)
{
    int rc;
    if ((rc = pthread_cond_destroy(&b->not_empty)) != 0)
        fprintf(stderr, "UYARI: %s not_empty yok edilemedi: %s\n", b->name, strerror(rc));
    if ((rc = pthread_cond_destroy(&b->not_full)) != 0)
        fprintf(stderr, "UYARI: %s not_full yok edilemedi: %s\n", b->name, strerror(rc));
    if ((rc = pthread_mutex_destroy(&b->mutex)) != 0)
        fprintf(stderr, "UYARI: %s mutex yok edilemedi: %s\n", b->name, strerror(rc));
    free(b->data);
    b->data = NULL;
}

/* Tampon dolu mu? Kilit: b->mutex çağıranın elindedir. */
bool buffer_is_full(const Buffer *b)
{
    return b->count == b->capacity;
}

/* Tampon boş mu? Kilit: b->mutex çağıranın elindedir. */
bool buffer_is_empty(const Buffer *b)
{
    return b->count == 0;
}

/* Yer varsa item'ı kuyruğun sonuna ekler, total_put'u artırır, not_empty'de
 * bekleyen bir tüketiciyi uyandırır ve true döner. Doluysa beklemeden
 * false döner. Kilit: b->mutex çağıranın elindedir. */
bool buffer_try_put_locked(Buffer *b, int item)
{
    if (buffer_is_full(b))
        return false;

    b->data[b->tail] = item;
    b->tail = (b->tail + 1) % b->capacity;
    b->count++;
    b->total_put++;

    int rc = pthread_cond_signal(&b->not_empty);
    if (rc != 0)
        pthread_fatal("pthread_cond_signal(not_empty)", rc);
    return true;
}

/* Öğe varsa kuyruğun başındakini *item'a yazar, total_get'i artırır,
 * not_full'da bekleyen bir üreticiyi uyandırır ve true döner. Boşsa
 * beklemeden false döner. Kilit: b->mutex çağıranın elindedir. */
bool buffer_try_get_locked(Buffer *b, int *item)
{
    if (buffer_is_empty(b))
        return false;

    *item = b->data[b->head];
    b->head = (b->head + 1) % b->capacity;
    b->count--;
    b->total_get++;

    int rc = pthread_cond_signal(&b->not_full);
    if (rc != 0)
        pthread_fatal("pthread_cond_signal(not_full)", rc);
    return true;
}

/* item'ı tampona ekler; tampon doluysa yer açılana kadar not_full'da bekler.
 * Beklediyse w->stats.cond_waits'i (kaç sync_wait turu sürerse sürsün) 1 artırır.
 * Dönüş: SYNC_OK -> eklendi. SYNC_STOP / SYNC_VICTIM -> eklenmedi.
 * Kilit: girişte ve çıkışta b->mutex tutulmaz; içeride sync_lock ile alınır,
 * her dönüş yolunda sync_unlock ile bırakılır. */
SyncResult buffer_put(Worker *w, Buffer *b, int item)
{
    SyncResult r = sync_lock(w, b);
    if (r != SYNC_OK)
        return r;                       /* kilit alınmadı, bırakılacak bir şey yok */

    bool counted = false;               /* bu çağrı en fazla 1 bekleme sayar */
    while (buffer_is_full(b)) {         /* sahte uyanmaya karşı while */
        if (!counted) {
            w->stats.cond_waits++;
            counted = true;
        }
        r = sync_wait(w, b, WAIT_NOT_FULL);
        if (r != SYNC_OK) {
            sync_unlock(w, b);
            return r;
        }
    }
    buffer_try_put_locked(b, item);     /* dolu değil: başarısız olamaz */
    sync_unlock(w, b);
    return SYNC_OK;
}

/* Tampondan bir öğe çıkarıp *item'a yazar; tampon boşsa öğe gelene kadar
 * not_empty'de bekler. Beklediyse w->stats.cond_waits'i 1 artırır.
 * Dönüş: SYNC_OK -> *item geçerli. SYNC_STOP / SYNC_VICTIM -> öğe alınmadı.
 * Kilit: girişte ve çıkışta b->mutex tutulmaz; içeride sync_lock ile alınır,
 * her dönüş yolunda sync_unlock ile bırakılır. */
SyncResult buffer_get(Worker *w, Buffer *b, int *item)
{
    SyncResult r = sync_lock(w, b);
    if (r != SYNC_OK)
        return r;

    bool counted = false;               /* bu çağrı en fazla 1 bekleme sayar */
    while (buffer_is_empty(b)) {        /* sahte uyanmaya karşı while */
        if (!counted) {
            w->stats.cond_waits++;
            counted = true;
        }
        r = sync_wait(w, b, WAIT_NOT_EMPTY);
        if (r != SYNC_OK) {
            sync_unlock(w, b);
            return r;
        }
    }
    buffer_try_get_locked(b, item);     /* boş değil: başarısız olamaz */
    sync_unlock(w, b);
    return SYNC_OK;
}
