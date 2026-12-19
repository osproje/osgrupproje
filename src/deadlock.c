/* deadlock.c — Kilitlenme (deadlock) izleyicisi: bekleme grafiği ve döngü tespiti.
 * Sahibi: Kişi 3. İskelet Kişi 1 tarafından oluşturuldu; gövdeler boş. */
#include "common/ortak.h"

/* İzleyici iş parçacığını başlatır. Kilit: tutmaz. TODO (Kişi 3). */
bool dl_start(void)
{
    return false;
}

/* İzleyici iş parçacığını durdurur ve join eder. Kilit: tutmaz. TODO (Kişi 3). */
void dl_stop(void)
{
}

/* tid'in buf üzerinde kind türünde beklemeye başladığını kaydeder.
 * Yalnızca sync.c çağırır. Kilit: izleyicinin iç kilidi. TODO (Kişi 3). */
void dl_wait_begin(int tid, WaitKind kind, int buf)
{
    (void)tid;
    (void)kind;
    (void)buf;
}

/* tid'in beklemesinin bittiğini kaydeder. Yalnızca sync.c çağırır.
 * Kilit: izleyicinin iç kilidi. TODO (Kişi 3). */
void dl_wait_end(int tid)
{
    (void)tid;
}

/* tid'in buf kilidini aldığını kaydeder. Yalnızca sync.c çağırır.
 * Kilit: izleyicinin iç kilidi. TODO (Kişi 3). */
void dl_acquired(int tid, int buf)
{
    (void)tid;
    (void)buf;
}

/* tid'in buf kilidini bıraktığını kaydeder. Yalnızca sync.c çağırır.
 * Kilit: izleyicinin iç kilidi. TODO (Kişi 3). */
void dl_released(int tid, int buf)
{
    (void)tid;
    (void)buf;
}

/* Tespit edilen kilitlenme sayısını döndürür. Kilit: tutmaz. TODO (Kişi 3). */
long dl_count(void)
{
    return 0;
}
