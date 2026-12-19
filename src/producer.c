/* producer.c — Üretici iş parçacığı.
 * Sahibi: Kişi 2.
 *
 * Normal kip: her period_ms'de bir tamsayı üretir ve out_buf tamponuna
 * buffer_put ile ekler. Tampon doluysa buffer_put bekler.
 * İki kilitli kip ("P1#A,B" satırı, deney 3): her üretimde iki tampon
 * kilidini sırayla alır, öğeyi buffer_try_put_locked ile ekler, iki kilidi
 * de bırakır. Bu kipte buffer_put / sync_wait KULLANILMAZ: kilit zaten
 * bizdeyken onlar aynı kilidi yeniden almaya çalışıp kendini kilitler.
 *
 * Üretilen değer: (id + 1) * 100000 + sıra. Böylece logda bir öğenin hangi
 * üreticiden geldiği okunabilir (P1'in öğeleri 100000, 100001, ...).
 */
#include "common/ortak.h"
#include "iki_kilit.h"

/* Bir üretim denemesinin sonucu. */
typedef enum { URETIM_TAMAM, URETIM_DOLU, URETIM_DUR } UretimSonucu;

/* Normal kipte öğeyi tampona ekler; tampon doluysa yer açılana dek
 * buffer_put içinde beklenir. Kurban seçilirse aynı öğe yeniden denenir.
 * Kilit: tampon kilidini yalnızca buffer_put içinde, kısa süre tutar. */
static UretimSonucu uret_normal(Worker *w, Buffer *out, int item)
{
    for (;;) {
        SyncResult r = buffer_put(w, out, item);

        if (r == SYNC_OK) {
            w->stats.produced++;
            log_event(w->name, "üretti %d -> %s", item, out->name);
            return URETIM_TAMAM;
        }
        if (r == SYNC_STOP)
            return URETIM_DUR;
        /* SYNC_VICTIM: buffer_put öğeyi eklemedi ve kilit bizde değil. */
        w->stats.victim_count++;
        log_event(w->name, "kilitlenme kurbanı seçildi; %d öğesini yeniden deneyecek",
                  item);
    }
}

/* İki kilitli kipte öğeyi ekler. Tampon doluysa öğe eklenmez ve
 * URETIM_DOLU döner; çağıran bir periyot bekleyip aynı öğeyi yeniden dener
 * (kilit tutarken boşuna dönmemek için).
 * Kilit: lock_order'daki iki tampon kilidini kısa süre birlikte tutar. */
static UretimSonucu uret_iki_kilit(Worker *w, Buffer *out, int item,
                                   unsigned *seed)
{
    UretimSonucu sonuc = URETIM_DOLU;

    if (iki_kilit_al(w, seed) == SYNC_STOP)
        return URETIM_DUR;

    if (buffer_try_put_locked(out, item)) {
        w->stats.produced++;
        /* Kilit içinde loglandığı için sıra, tüketicinin loguyla tutarlıdır. */
        log_event(w->name, "üretti %d -> %s (iki kilit tutarken)", item, out->name);
        sonuc = URETIM_TAMAM;
    }
    iki_kilit_birak(w);
    return sonuc;
}

/* Üretici döngüsü; arg bir Worker*'dır. g_stop true olunca ya da bir
 * tampon işlemi SYNC_STOP dönünce biter.
 * Kilit: tampon kilitlerini yalnızca buffer_* / sync_* (iki_kilit_*)
 * üzerinden alır; döngü başında hiçbir kilit tutmaz. */
void *producer_main(void *worker)
{
    Worker *w = worker;
    Buffer *out;
    unsigned seed;
    long seq = 0;
    bool iki_kilit;

    if (w == NULL || w->out_buf == NO_BUFFER)
        return NULL;
    out = &g_cfg.buffers[w->out_buf];
    seed = 0x9E3779B9u ^ (unsigned)(w->id * 7919 + 1);
    iki_kilit = iki_kilit_kipi(w);

    log_event(w->name, "üretici başladı: hedef %s, periyot %d ms%s", out->name,
              w->period_ms, iki_kilit ? ", iki kilitli kip" : "");

    while (!atomic_load(&g_stop)) {
        int item;
        UretimSonucu r;

        sleep_ms(w->period_ms);             /* üretim aralığı */
        if (atomic_load(&g_stop))
            break;

        item = (w->id + 1) * 100000 + (int)(seq % 100000);
        r = iki_kilit ? uret_iki_kilit(w, out, item, &seed)
                      : uret_normal(w, out, item);
        if (r == URETIM_DUR)
            break;
        if (r == URETIM_TAMAM)
            seq++;
        /* URETIM_DOLU: aynı öğe bir sonraki turda yeniden denenir. */
    }

    log_event(w->name, "üretici bitti: %ld öğe üretti, %ld kez kurban seçildi",
              w->stats.produced, w->stats.victim_count);
    return NULL;
}
