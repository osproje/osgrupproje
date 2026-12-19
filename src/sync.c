/* sync.c — Tampon kilitlerini alan/bırakan tek modül.
 * Kilit alma/bırakma, koşul beklemesi, süre ölçümü, loglama ve kilitlenme
 * izleyicisine (dl_*) bildirim yalnızca burada yapılır.
 * Sahibi: Kişi 1.
 *
 * İzleyiciye bildirim sözleşmesi:
 *   - dl_acquired, kilit gerçekten alındıktan SONRA çağrılır.
 *   - dl_released, kilit gerçekten bırakılmadan ÖNCE çağrılır.
 *   Böylece izleyicinin gördüğü "X kilidi T'de" bilgisi hiçbir an yanlış
 *   bir sahibi göstermez (en kötü ihtimalle kısa süre "sahipsiz" görünür).
 *
 * Saatler: pthread_mutex_timedlock yalnızca CLOCK_REALTIME kabul eder;
 * koşul değişkenleri ise buffer_init içinde CLOCK_MONOTONIC ile kurulur. */
#include "common/ortak.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define LOCK_SLICE_MS 20   /* kilit beklemesinde g_stop/victim kontrol aralığı */
#define COND_SLICE_MS 50   /* koşul beklemesinde g_stop kontrol aralığı */

/* Beklenmeyen bir pthread hatasında mesaj yazıp programı durdurur. Bu tür
 * hatalar (EINVAL, EPERM, EDEADLK...) programlama hatasıdır; devam etmek
 * tampon tutarlılığını bozar. Kilit: durumu fark etmez, geri dönmez. */
_Noreturn static void pthread_fatal(const char *where, int rc)
{
    fprintf(stderr, "HATA: %s: %s\n", where, strerror(rc));
    abort();
}

/* clk saatine göre şu andan ms milisaniye sonrasını mutlak zaman olarak
 * döndürür (timedlock/timedwait için). Kilit: tutmaz. */
static struct timespec deadline_after(clockid_t clk, int ms)
{
    struct timespec t;
    if (clock_gettime(clk, &t) != 0) {
        perror("clock_gettime");
        abort();
    }
    t.tv_sec  += ms / 1000;
    t.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (t.tv_nsec >= 1000000000L) {
        t.tv_sec  += 1;
        t.tv_nsec -= 1000000000L;
    }
    return t;
}

/* w iş parçacığı adına b->mutex'i alır.
 * Önce trylock denenir. Kilit meşgulse b->contended artırılır, izleyiciye
 * WAIT_LOCK beklemesi bildirilir ve LOCK_SLICE_MS'lik timedlock turlarına
 * girilir. Her turdan önce g_stop (süre doldu) ve w->victim (kilitlenmeyi
 * çözmek için kurban seçildi) kontrol edilir. Bekleme süresi w->stats'a yazılır.
 * Dönüş: SYNC_OK  -> b->mutex çağıranın elindedir; victim bayrağı sıfırlandı
 *                    (izleyici bayrağı tam kilit alınırken koymuş olabilir;
 *                    bayat bayrak sonraki ilgisiz beklemeyi bozmasın).
 *        SYNC_STOP / SYNC_VICTIM -> kilit ALINMADI; victim bayrağı sıfırlandı.
 * Kilit: girişte b->mutex tutulmaz (başka tampon kilitleri tutulabilir). */
SyncResult sync_lock(Worker *w, Buffer *b)
{
    int rc = pthread_mutex_trylock(&b->mutex);
    if (rc == 0) {
        atomic_store(&w->victim, false);
        dl_acquired(w->id, b->id);
        log_event(w->name, "%s kilidini aldı", b->name);
        return SYNC_OK;
    }
    if (rc != EBUSY)
        pthread_fatal("pthread_mutex_trylock", rc);

    /* Yavaş yol: kilit başkasında. */
    atomic_fetch_add(&b->contended, 1);
    dl_wait_begin(w->id, WAIT_LOCK, b->id);
    long long t0 = now_ns();

    SyncResult res;
    for (;;) {
        if (atomic_load(&g_stop)) {
            res = SYNC_STOP;
            break;
        }
        if (atomic_exchange(&w->victim, false)) {   /* oku ve sıfırla */
            res = SYNC_VICTIM;
            break;
        }
        struct timespec dl = deadline_after(CLOCK_REALTIME, LOCK_SLICE_MS);
        rc = pthread_mutex_timedlock(&b->mutex, &dl);
        if (rc == 0) {
            res = SYNC_OK;
            break;
        }
        if (rc != ETIMEDOUT)
            pthread_fatal("pthread_mutex_timedlock", rc);
    }

    dl_wait_end(w->id);
    w->stats.lock_waits++;
    w->stats.lock_wait_ns += now_ns() - t0;

    if (res == SYNC_OK) {
        atomic_store(&w->victim, false);
        dl_acquired(w->id, b->id);
        log_event(w->name, "%s kilidini aldı", b->name);
    } else if (res == SYNC_VICTIM) {
        w->stats.victim_count++;
        log_event(w->name, "%s kilidini beklerken kurban seçildi, almadan dönüyor",
                  b->name);
    }
    return res;
}

/* w iş parçacığı adına b->mutex'i bırakır. İzleyiciye (dl_released) ve
 * loga, kilit bırakılmadan ÖNCE bildirilir; böylece log sırası doğru kalır.
 * Kilit: girişte b->mutex çağıranın elindedir; çıkışta bırakılmıştır. */
void sync_unlock(Worker *w, Buffer *b)
{
    dl_released(w->id, b->id);
    log_event(w->name, "%s kilidini bıraktı", b->name);
    int rc = pthread_mutex_unlock(&b->mutex);
    if (rc != 0)
        pthread_fatal("pthread_mutex_unlock", rc);
}

/* Beklenen koşul hâlâ sağlanmıyor mu? (WAIT_NOT_FULL için tampon dolu,
 * WAIT_NOT_EMPTY için tampon boş ise true.) Kilit: b->mutex çağıranın elindedir. */
static bool still_blocked(const Buffer *b, WaitKind kind)
{
    return kind == WAIT_NOT_FULL ? buffer_is_full(b) : buffer_is_empty(b);
}

/* b'nin kind koşulunda (WAIT_NOT_FULL -> not_full, WAIT_NOT_EMPTY -> not_empty)
 * bekler. Bekleme sırasında kilit bırakıldığı için izleyiciye önce
 * dl_released + dl_wait_begin, beklemenin sonunda dl_wait_end + dl_acquired
 * bildirilir. Beklenen süre w->stats.cond_wait_ns'e eklenir; bekleme SAYISI
 * (cond_waits) burada değil, buffer_put/buffer_get'te ilk beklemede bir kez
 * artırılır.
 *
 * Bekleme COND_SLICE_MS'lik dilimlerle yapılır ki g_stop fark edilsin.
 * Bir dilim zaman aşımıyla biterse koşul MUTLAKA yeniden kontrol edilir
 * (sinyal tam dilim sınırında gelmiş olabilir): koşul hâlâ sağlanmıyorsa
 * ve g_stop false ise izleyiciye hiçbir şey bildirilmeden beklemeye devam
 * edilir. Böylece izleyici, gerçekten süren bir tampon beklemesini tek ve
 * kesintisiz bir bekleme olarak görür (seq değişmez) ve tampon
 * beklemelerinden oluşan bir kilitlenmeyi tespit edebilir.
 * Sinyalle (ya da sahte uyanmayla) uyanınca hemen dönülür; çağıran koşulu
 * her zaman while döngüsünde yeniden kontrol etmelidir.
 * Dönüş: SYNC_OK ya da g_stop ise SYNC_STOP. Kurban bayrağına bakmaz.
 * Kilit: girişte ve HER dönüşte b->mutex çağıranın elindedir. */
SyncResult sync_wait(Worker *w, Buffer *b, WaitKind kind)
{
    if (atomic_load(&g_stop))
        return SYNC_STOP;

    pthread_cond_t *cv;
    if (kind == WAIT_NOT_FULL)
        cv = &b->not_full;
    else if (kind == WAIT_NOT_EMPTY)
        cv = &b->not_empty;
    else
        pthread_fatal("sync_wait: geçersiz bekleme türü", EINVAL);

    dl_released(w->id, b->id);
    dl_wait_begin(w->id, kind, b->id);
    long long t0 = now_ns();

    for (;;) {
        struct timespec dl = deadline_after(CLOCK_MONOTONIC, COND_SLICE_MS);
        int rc = pthread_cond_timedwait(cv, &b->mutex, &dl);
        if (rc == 0)
            break;                              /* sinyal ya da sahte uyanma */
        if (rc != ETIMEDOUT)
            pthread_fatal("pthread_cond_timedwait", rc);
        /* Zaman aşımı: kilit yeniden bizde, koşula bak. */
        if (atomic_load(&g_stop) || !still_blocked(b, kind))
            break;
    }

    /* Buraya gelindiğinde kilit yeniden bizde. */
    w->stats.cond_wait_ns += now_ns() - t0;
    dl_wait_end(w->id);
    dl_acquired(w->id, b->id);

    return atomic_load(&g_stop) ? SYNC_STOP : SYNC_OK;
}
