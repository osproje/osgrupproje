/* sahte_cekirdek.c — YALNIZCA TEST İÇİN Kişi 1 çekirdeğinin yerine geçer.
 * Kişi 1'in sync.c / buffer.c / utils.c / main.c dosyaları hazır olmadan
 * producer.c ve consumer.c'yi gerçek iş parçacıklarıyla denemeye yarar.
 * ortak.h sözleşmesine uyar; gerçek uygulamada KULLANILMAZ.
 *
 * Kilitlenme tespiti yerine basit bir taklit: sync_lock bir kilidi
 * KURBAN_NS'den uzun beklerse SYNC_VICTIM döner (gerçekte bunu deadlock.c
 * victim bayrağıyla yapar; o bayrak da burada denetlenir). */
#include "../../src/common/ortak.h"

#include <errno.h>
#include <stdlib.h>
#include <time.h>

#define KURBAN_NS (100LL * 1000000LL)   /* 100 ms */

Config      g_cfg;
atomic_bool g_stop = false;
atomic_long g_sahte_kurban = 0;         /* taklit tespitin seçtiği kurban sayısı */

long long now_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

void sleep_ms(int ms)
{
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };

    while (ms > 0 && nanosleep(&ts, &ts) != 0 && errno == EINTR)
        ;
}

/* clk saatine göre şimdiden ms sonrasını verir. */
static struct timespec sonra(clockid_t clk, int ms)
{
    struct timespec ts;

    clock_gettime(clk, &ts);
    ts.tv_nsec += (long)ms * 1000000L;
    ts.tv_sec += ts.tv_nsec / 1000000000L;
    ts.tv_nsec %= 1000000000L;
    return ts;
}

SyncResult sync_lock(Worker *w, Buffer *b)
{
    long long start;

    if (pthread_mutex_trylock(&b->mutex) == 0)
        return SYNC_OK;
    atomic_fetch_add(&b->contended, 1);
    start = now_ns();
    for (;;) {
        struct timespec ts;
        int rc;

        if (atomic_load(&g_stop))
            return SYNC_STOP;
        /* Kişi 1'in sync.c'si gibi: kurban sayacını sync_lock artırır. */
        if (atomic_exchange(&w->victim, false)) {
            w->stats.victim_count++;
            return SYNC_VICTIM;
        }
        if (now_ns() - start > KURBAN_NS) {
            atomic_fetch_add(&g_sahte_kurban, 1);
            w->stats.victim_count++;
            return SYNC_VICTIM;
        }
        ts = sonra(CLOCK_REALTIME, 20);
        rc = pthread_mutex_timedlock(&b->mutex, &ts);
        if (rc == 0)
            break;
        if (rc != ETIMEDOUT)
            abort();
    }
    w->stats.lock_waits++;
    w->stats.lock_wait_ns += now_ns() - start;
    return SYNC_OK;
}

void sync_unlock(Worker *w, Buffer *b)
{
    (void)w;
    pthread_mutex_unlock(&b->mutex);
}

SyncResult sync_wait(Worker *w, Buffer *b, WaitKind kind)
{
    pthread_cond_t *c = (kind == WAIT_NOT_FULL) ? &b->not_full : &b->not_empty;
    struct timespec ts = sonra(CLOCK_MONOTONIC, 50);
    long long start = now_ns();

    pthread_cond_timedwait(c, &b->mutex, &ts);
    w->stats.cond_waits++;
    w->stats.cond_wait_ns += now_ns() - start;
    return atomic_load(&g_stop) ? SYNC_STOP : SYNC_OK;
}

bool buffer_init(Buffer *b)
{
    pthread_condattr_t ca;

    b->data = malloc(sizeof(int) * (size_t)b->capacity);
    if (b->data == NULL)
        return false;
    b->count = b->head = b->tail = 0;
    b->total_put = b->total_get = 0;
    atomic_store(&b->contended, 0);
    if (pthread_mutex_init(&b->mutex, NULL) != 0 ||
        pthread_condattr_init(&ca) != 0 ||
        pthread_condattr_setclock(&ca, CLOCK_MONOTONIC) != 0 ||
        pthread_cond_init(&b->not_full, &ca) != 0 ||
        pthread_cond_init(&b->not_empty, &ca) != 0)
        return false;
    pthread_condattr_destroy(&ca);
    return true;
}

void buffer_destroy(Buffer *b)
{
    free(b->data);
    b->data = NULL;
    pthread_mutex_destroy(&b->mutex);
    pthread_cond_destroy(&b->not_full);
    pthread_cond_destroy(&b->not_empty);
}

bool buffer_is_full(const Buffer *b)  { return b->count == b->capacity; }
bool buffer_is_empty(const Buffer *b) { return b->count == 0; }

bool buffer_try_put_locked(Buffer *b, int item)
{
    if (buffer_is_full(b))
        return false;
    b->data[b->tail] = item;
    b->tail = (b->tail + 1) % b->capacity;
    b->count++;
    b->total_put++;
    pthread_cond_signal(&b->not_empty);
    return true;
}

bool buffer_try_get_locked(Buffer *b, int *item)
{
    if (buffer_is_empty(b))
        return false;
    *item = b->data[b->head];
    b->head = (b->head + 1) % b->capacity;
    b->count--;
    b->total_get++;
    pthread_cond_signal(&b->not_full);
    return true;
}

SyncResult buffer_put(Worker *w, Buffer *b, int item)
{
    SyncResult r = sync_lock(w, b);

    if (r != SYNC_OK)
        return r;
    while (buffer_is_full(b)) {
        if (sync_wait(w, b, WAIT_NOT_FULL) == SYNC_STOP) {
            sync_unlock(w, b);
            return SYNC_STOP;
        }
    }
    buffer_try_put_locked(b, item);
    sync_unlock(w, b);
    return SYNC_OK;
}

SyncResult buffer_get(Worker *w, Buffer *b, int *item)
{
    SyncResult r = sync_lock(w, b);

    if (r != SYNC_OK)
        return r;
    while (buffer_is_empty(b)) {
        if (sync_wait(w, b, WAIT_NOT_EMPTY) == SYNC_STOP) {
            sync_unlock(w, b);
            return SYNC_STOP;
        }
    }
    buffer_try_get_locked(b, item);
    sync_unlock(w, b);
    return SYNC_OK;
}
