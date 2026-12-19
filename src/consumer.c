/* consumer.c — Tüketici (ve isteğe bağlı yeniden üretici) iş parçacığı.
 * Sahibi: Kişi 2.
 *
 * Normal kip: in_buf tamponundan buffer_get ile bir öğe alır (tampon
 * boşsa bekler), hesaplamayı benzetmek için period_ms uyur. out_buf
 * tanımlıysa ("B>C3>A") işlenmiş değeri (öğe + 1) buffer_put ile o
 * tampona ekler.
 * İki kilitli kip ("C1#A,B" satırı, deney 3): iki kilidi sırayla alır;
 * giriş tamponu boş değilse ve çıkış tamponu (varsa) dolu değilse öğeyi
 * buffer_try_get_locked ile alır, çıkışa buffer_try_put_locked ile ekler,
 * iki kilidi bırakır, sonra period_ms uyur. Bu kipte buffer_get /
 * sync_wait KULLANILMAZ (kilit zaten bizde).
 */
#include "common/ortak.h"
#include "iki_kilit.h"

/* Tüketilen değerin "işlenmiş" hâli: her aktarımda bir artar. Döngüsel
 * yapılandırmalarda (deney 5) bir öğenin kaç kez dolaştığı okunabilir. */
static int isle(int item)
{
    return item + 1;
}

/* Normal kipte işlenmiş öğeyi çıkış tamponuna ekler; doluysa buffer_put
 * içinde bekler, kurban seçilirse yeniden dener. Süre dolarsa false döner
 * (öğe aktarılamamış olur).
 * Kilit: tampon kilidini yalnızca buffer_put içinde tutar. */
static bool aktar_normal(Worker *w, Buffer *out, int item)
{
    for (;;) {
        SyncResult r = buffer_put(w, out, item);

        if (r == SYNC_OK) {
            w->stats.produced++;
            log_event(w->name, "üretti %d -> %s", item, out->name);
            return true;
        }
        if (r == SYNC_STOP)
            return false;
        w->stats.victim_count++;
        log_event(w->name, "kilitlenme kurbanı seçildi; %d öğesini %s'ye yeniden deneyecek",
                  item, out->name);
    }
}

/* Normal kipte bir tur: al, hesapla (uyu), gerekirse aktar.
 * false dönerse iş parçacığı bitmelidir.
 * Kilit: tampon kilitlerini yalnızca buffer_get / buffer_put içinde tutar;
 * uyurken hiçbir kilit tutmaz. */
static bool tuket_normal(Worker *w, Buffer *in, Buffer *out)
{
    int item;
    SyncResult r = buffer_get(w, in, &item);

    if (r == SYNC_STOP)
        return false;
    if (r == SYNC_VICTIM) {                 /* öğe alınmadı, kilit bizde değil */
        w->stats.victim_count++;
        log_event(w->name, "kilitlenme kurbanı seçildi; %s'den yeniden alacak",
                  in->name);
        return true;
    }

    w->stats.consumed++;
    log_event(w->name, "tüketti %d <- %s", item, in->name);

    sleep_ms(w->period_ms);                 /* hesaplama benzetimi */

    if (out != NULL && !aktar_normal(w, out, isle(item))) {
        log_event(w->name, "süre doldu; %d öğesi %s'ye aktarılamadı",
                  isle(item), out->name);
        return false;
    }
    return true;
}

/* İki kilitli kipte bir tur. İşlem yapılamazsa (giriş boş ya da çıkış
 * dolu) kilitler hemen bırakılır; çağıran yine period_ms uyuyacağı için
 * boşuna dönülmez. false dönerse iş parçacığı bitmelidir.
 * Kilit: lock_order'daki iki tampon kilidini kısa süre birlikte tutar. */
static bool tuket_iki_kilit(Worker *w, Buffer *in, Buffer *out, unsigned *seed)
{
    int item;

    if (iki_kilit_al(w, seed) == SYNC_STOP)
        return false;

    /* Önce ikisini de denetle: öğeyi alıp çıkışa koyamamak veri kaybı olur. */
    if (!buffer_is_empty(in) && (out == NULL || !buffer_is_full(out)) &&
        buffer_try_get_locked(in, &item)) {
        w->stats.consumed++;
        log_event(w->name, "tüketti %d <- %s (iki kilit tutarken)", item, in->name);
        if (out != NULL) {
            if (buffer_try_put_locked(out, isle(item))) {
                w->stats.produced++;
                log_event(w->name, "üretti %d -> %s (iki kilit tutarken)",
                          isle(item), out->name);
            } else {
                /* Yukarıdaki denetim yüzünden buraya gelinmemeli. */
                log_event(w->name, "HATA: %d öğesi %s'ye eklenemedi", isle(item),
                          out->name);
            }
        }
    }
    iki_kilit_birak(w);
    return true;
}

/* Tüketici döngüsü; arg bir Worker*'dır. g_stop true olunca ya da bir
 * tampon işlemi SYNC_STOP dönünce biter.
 * Kilit: tampon kilitlerini yalnızca buffer_* / sync_* (iki_kilit_*)
 * üzerinden alır; döngü başında hiçbir kilit tutmaz. */
void *consumer_main(void *worker)
{
    Worker *w = worker;
    Buffer *in, *out;
    unsigned seed;
    bool iki_kilit;

    if (w == NULL || w->in_buf == NO_BUFFER)
        return NULL;
    in  = &g_cfg.buffers[w->in_buf];
    out = (w->out_buf != NO_BUFFER) ? &g_cfg.buffers[w->out_buf] : NULL;
    seed = 0x85EBCA6Bu ^ (unsigned)(w->id * 7919 + 1);
    iki_kilit = iki_kilit_kipi(w);

    log_event(w->name, "tüketici başladı: kaynak %s%s%s, süre %d ms%s",
              in->name, out ? ", hedef " : "", out ? out->name : "",
              w->period_ms, iki_kilit ? ", iki kilitli kip" : "");

    while (!atomic_load(&g_stop)) {
        if (iki_kilit) {
            if (!tuket_iki_kilit(w, in, out, &seed))
                break;
            sleep_ms(w->period_ms);         /* hesaplama benzetimi */
        } else if (!tuket_normal(w, in, out)) {
            break;
        }
    }

    log_event(w->name, "tüketici bitti: %ld öğe tüketti, %ld öğe üretti, "
              "%ld kez kurban seçildi", w->stats.consumed, w->stats.produced,
              w->stats.victim_count);
    return NULL;
}
