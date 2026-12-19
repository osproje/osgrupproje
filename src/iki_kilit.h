/* iki_kilit.h — İki kilitli kip yardımcıları (deney 3).
 * Sahibi: Kişi 2. producer.c ve consumer.c ortak kullanır.
 *
 * Yapılandırmada "P1#A,B" satırı olan bir iş parçacığı her işleminde iki
 * tampon kilidini lock_order sırasıyla alır. Zıt sırada kilit alan iş
 * parçacıkları (biri A,B diğeri B,A) yapay olarak kilitlenme oluşturur;
 * kilitlenme tespiti (deadlock.c) birini kurban seçince sync_lock
 * SYNC_VICTIM döner ve bu modül elindeki kilidi bırakıp baştan dener. */
#ifndef IKI_KILIT_H
#define IKI_KILIT_H
#include "common/ortak.h"

/* İş parçacığı iki kilitli kipte mi (lock_order dolu mu)? */
bool iki_kilit_kipi(const Worker *w);

/* lock_order[0], sonra lock_order[1] kilidini alır. İki kilit arasında
 * 0-2 ms rastgele bekler; bu bekleme zıt sıralı iş parçacıklarının
 * birbirini kilitleme olasılığını artırır.
 * Dönüş: SYNC_OK   -> iki kilit de çağıranda; iki_kilit_birak ile bırakılmalı.
 *        SYNC_STOP -> süre doldu; çağıranda hiçbir kilit yok.
 * SYNC_VICTIM içeride ele alınır: elde ne varsa bırakılır, kısa ve rastgele
 * bir süre beklenip baştan denenir. stats.victim_count burada artırılmaz;
 * kurban sayacını sync_lock artırır.
 * seed: iş parçacığına özel rand_r tohumu. */
SyncResult iki_kilit_al(Worker *w, unsigned *seed);

/* İki kilidi alınış sırasının tersiyle bırakır. */
void iki_kilit_birak(Worker *w);

#endif
