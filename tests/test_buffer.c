/* test_buffer.c — Çekirdek (utils.c + sync.c + buffer.c) için birim testi.
 * Sahibi: Kişi 1.
 *
 * Yalnızca çekirdek dosyalarla bağlanır: main.c, logger.c ve deadlock.c
 * yerine aşağıdaki sahte (test) tanımlar kullanılır. Sahte dl_* fonksiyonları
 * sync.c'nin izleyiciye verdiği bildirimlerin dengeli olduğunu da denetler.
 *
 * Senaryolar:
 *   1) 4 üretici + 4 tüketici, 100000 öğe, küçük tampon (sürekli dolu/boş
 *      beklemesi). total_put == total_get + count, öğe toplamları eşit.
 *   2) Aynı düzen, süre bitmeden g_stop: herkes SYNC_STOP ile çıkmalı,
 *      değişmez yine tutmalı.
 *   3) Kilit başkasındayken bekleyen iş parçacığı kurban seçilir:
 *      SYNC_VICTIM dönmeli, kilidi almamış olmalı, bayrak sıfırlanmalı.
 *   4) Boş tamponda birçok sync_wait turu süren tek bir buffer_get
 *      cond_waits'i yalnızca 1 artırmalı; süre cond_wait_ns'e eklenmeli.
 *      Kilit başarıyla alınınca bayat victim bayrağı sıfırlanmalı. */
#include "../src/common/ortak.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------- main.c yerine ---------- */
Config      g_cfg;
atomic_bool g_stop = false;

/* ---------- logger.c yerine: hiçbir şey yazmaz ---------- */
bool log_open(const char *path, bool echo) { (void)path; (void)echo; return true; }
void log_event(const char *who, const char *fmt, ...) { (void)who; (void)fmt; }
void log_close(void) {}

/* ---------- deadlock.c yerine: bildirimleri sayar ---------- */
static atomic_int  held[MAX_THREADS];      /* iş parçacığının tuttuğu kilit sayısı */
static atomic_int  waiting[MAX_THREADS];   /* 0 ya da 1 olmalı */
static atomic_long dl_errors;              /* sözleşme ihlali sayısı */

bool dl_start(void) { return true; }
void dl_stop(void) {}
long dl_count(void) { return 0; }
void dl_wait_begin(int tid, WaitKind kind, int buf)
{
    (void)kind; (void)buf;
    if (atomic_fetch_add(&waiting[tid], 1) != 0) atomic_fetch_add(&dl_errors, 1);
}
void dl_wait_end(int tid)
{
    if (atomic_fetch_sub(&waiting[tid], 1) != 1) atomic_fetch_add(&dl_errors, 1);
}
void dl_acquired(int tid, int buf) { (void)buf; atomic_fetch_add(&held[tid], 1); }
void dl_released(int tid, int buf)
{
    (void)buf;
    if (atomic_fetch_sub(&held[tid], 1) <= 0) atomic_fetch_add(&dl_errors, 1);
}

/* ---------- Test düzeni ---------- */
#define N_PROD   4
#define N_CONS   4
#define N_ITEMS  100000
#define PER_THR  (N_ITEMS / N_PROD)
#define CAP      8

static int failures;
#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "  BAŞARISIZ: %s (satır %d)\n", #cond, __LINE__); failures++; } \
    else printf("  tamam: %s\n", #cond); } while (0)

typedef struct {
    Worker   *w;
    long      limit;      /* üretilecek/tüketilecek öğe; <0 ise g_stop'a kadar */
    long long sum;        /* koyulan/alınan öğelerin toplamı */
    long      n;          /* başarıyla koyulan/alınan öğe sayısı */
    SyncResult last;      /* son dönüş değeri */
} Job;

/* Üretici: limit kadar (ya da durana kadar) öğe koyar.
 * Kilit: tutmaz; kilitler buffer_put içinde alınıp bırakılır. */
static void *prod(void *arg)
{
    Job *j = arg;
    Buffer *b = &g_cfg.buffers[0];
    for (long i = 0; j->limit < 0 || i < j->limit; i++) {
        int item = j->w->id * 1000000 + (int)(i % 1000000) + 1;
        j->last = buffer_put(j->w, b, item);
        if (j->last != SYNC_OK) break;
        j->sum += item;
        j->n++;
    }
    return NULL;
}

/* Tüketici: limit kadar (ya da durana kadar) öğe alır.
 * Kilit: tutmaz; kilitler buffer_get içinde alınıp bırakılır. */
static void *cons(void *arg)
{
    Job *j = arg;
    Buffer *b = &g_cfg.buffers[0];
    for (long i = 0; j->limit < 0 || i < j->limit; i++) {
        int item;
        j->last = buffer_get(j->w, b, &item);
        if (j->last != SYNC_OK) break;
        j->sum += item;
        j->n++;
    }
    return NULL;
}

/* g_cfg'yi tek tamponlu (A) ve n iş parçacıklı olarak sıfırdan kurar.
 * Kilit: tutmaz; iş parçacıkları başlamadan çağrılır. */
static void setup(int n)
{
    memset(&g_cfg, 0, sizeof g_cfg);
    atomic_store(&g_stop, false);
    for (int i = 0; i < MAX_THREADS; i++) {
        atomic_store(&held[i], 0);
        atomic_store(&waiting[i], 0);
    }
    atomic_store(&dl_errors, 0);

    g_cfg.buffer_count = 1;
    Buffer *b = &g_cfg.buffers[0];
    b->id = 0;
    strcpy(b->name, "A");
    b->capacity = CAP;
    if (!buffer_init(b)) { fprintf(stderr, "buffer_init başarısız\n"); exit(1); }

    g_cfg.thread_count = n;
    for (int i = 0; i < n; i++) {
        Worker *w = &g_cfg.threads[i];
        w->id = i;
        snprintf(w->name, NAME_LEN, "T%d", i);
        atomic_init(&w->victim, false);
    }
}

/* İş parçacığı oluşturur; hata olursa testi durdurur. Kilit: tutmaz. */
static void start(pthread_t *t, void *(*fn)(void *), void *arg)
{
    int rc = pthread_create(t, NULL, fn, arg);
    if (rc != 0) { fprintf(stderr, "pthread_create: %s\n", strerror(rc)); exit(1); }
}

/* İş parçacığını bekler; hata olursa testi durdurur. Kilit: tutmaz. */
static void join(pthread_t t)
{
    int rc = pthread_join(t, NULL);
    if (rc != 0) { fprintf(stderr, "pthread_join: %s\n", strerror(rc)); exit(1); }
}

/* Senaryo 1 ve 2: limit<0 ise stop_ms sonra g_stop ile durdurulur.
 * Kilit: tutmaz; tampon alanları join'den sonra okunur. */
static void run_pc(const char *title, long limit, int stop_ms)
{
    printf("\n%s\n", title);
    setup(N_PROD + N_CONS);

    Job jobs[N_PROD + N_CONS];
    pthread_t th[N_PROD + N_CONS];
    memset(jobs, 0, sizeof jobs);

    long long t0 = now_ns();
    for (int i = 0; i < N_PROD + N_CONS; i++) {
        jobs[i].w = &g_cfg.threads[i];
        jobs[i].limit = limit;
        start(&th[i], i < N_PROD ? prod : cons, &jobs[i]);
    }
    if (stop_ms > 0) {
        sleep_ms(stop_ms);
        atomic_store(&g_stop, true);
    }
    for (int i = 0; i < N_PROD + N_CONS; i++)
        join(th[i]);
    double ms = (double)(now_ns() - t0) / 1e6;

    Buffer *b = &g_cfg.buffers[0];
    long long put_sum = 0, get_sum = 0, left_sum = 0;
    long put_n = 0, get_n = 0, lock_waits = 0, cond_waits = 0;
    for (int i = 0; i < N_PROD + N_CONS; i++) {
        if (i < N_PROD) { put_sum += jobs[i].sum; put_n += jobs[i].n; }
        else            { get_sum += jobs[i].sum; get_n += jobs[i].n; }
        lock_waits += g_cfg.threads[i].stats.lock_waits;
        cond_waits += g_cfg.threads[i].stats.cond_waits;
    }
    for (int k = 0, idx = b->head; k < b->count; k++, idx = (idx + 1) % b->capacity)
        left_sum += b->data[idx];

    printf("  süre %.1f ms | total_put=%ld total_get=%ld count=%d | "
           "contended=%ld lock_waits=%ld cond_waits=%ld\n",
           ms, b->total_put, b->total_get, b->count,
           atomic_load(&b->contended), lock_waits, cond_waits);

    CHECK(b->total_put == b->total_get + b->count);
    CHECK(b->total_put == put_n && b->total_get == get_n);
    /* her put/get çağrısı en fazla 1 bekleme sayar (STOP ile bitenler dahil) */
    CHECK(cond_waits <= put_n + get_n + N_PROD + N_CONS);
    CHECK(put_sum == get_sum + left_sum);
    if (limit > 0) {
        CHECK(b->total_put == N_ITEMS && b->total_get == N_ITEMS && b->count == 0);
    } else {
        int all_stopped = 1;
        for (int i = 0; i < N_PROD + N_CONS; i++)
            if (jobs[i].last != SYNC_STOP) all_stopped = 0;
        CHECK(all_stopped);
    }
    int balanced = 1;
    for (int i = 0; i < N_PROD + N_CONS; i++)
        if (atomic_load(&held[i]) != 0 || atomic_load(&waiting[i]) != 0) balanced = 0;
    CHECK(balanced && atomic_load(&dl_errors) == 0);

    buffer_destroy(b);
}

/* Senaryo 3 için: kilidi beklerken kurban seçilecek iş parçacığı.
 * Kilit: tutmaz; sync_lock'un sonucunu kaydeder, aldıysa bırakır. */
static SyncResult victim_result;
static void *victim_thread(void *arg)
{
    Worker *w = arg;
    victim_result = sync_lock(w, &g_cfg.buffers[0]);
    if (victim_result == SYNC_OK) sync_unlock(w, &g_cfg.buffers[0]);
    return NULL;
}

/* Senaryo 3: T0 kilidi tutar, T1 bekler, T1 kurban seçilir.
 * Kilit: T0 adına A kilidini tutar ve sonda bırakır. */
static void run_victim(void)
{
    printf("\n3) Kurban seçimi: kilit beklerken SYNC_VICTIM\n");
    setup(2);
    Buffer *b = &g_cfg.buffers[0];
    Worker *w0 = &g_cfg.threads[0], *w1 = &g_cfg.threads[1];

    CHECK(sync_lock(w0, b) == SYNC_OK);
    pthread_t t;
    start(&t, victim_thread, w1);
    sleep_ms(60);                        /* T1 timedlock turlarında beklesin */
    atomic_store(&w1->victim, true);
    join(t);

    CHECK(victim_result == SYNC_VICTIM);
    CHECK(atomic_load(&w1->victim) == false);
    CHECK(atomic_load(&held[1]) == 0 && atomic_load(&waiting[1]) == 0);
    CHECK(w1->stats.victim_count == 1 && w1->stats.lock_waits == 1);
    CHECK(atomic_load(&b->contended) == 1);
    sync_unlock(w0, b);
    CHECK(atomic_load(&held[0]) == 0 && atomic_load(&dl_errors) == 0);
    buffer_destroy(b);
}

/* Senaryo 4 için: boş A'dan tek öğe alan tüketici.
 * Kilit: tutmaz; kilitler buffer_get içinde alınıp bırakılır. */
static int got_item;
static SyncResult got_result;
static void *single_get(void *arg)
{
    got_result = buffer_get(arg, &g_cfg.buffers[0], &got_item);
    return NULL;
}

/* Senaryo 4: bekleme sayımı ve bayat victim bayrağı.
 * Kilit: T0 adına buffer_put ve sync_lock/sync_unlock ile alıp bırakır. */
static void run_wait_count(void)
{
    printf("\n4) Bekleme sayımı ve bayat victim bayrağı\n");
    setup(2);
    Buffer *b = &g_cfg.buffers[0];
    Worker *w0 = &g_cfg.threads[0], *w1 = &g_cfg.threads[1];

    pthread_t t;
    start(&t, single_get, w1);
    sleep_ms(220);                       /* ~4 tane 50 ms'lik sync_wait turu */
    CHECK(buffer_put(w0, b, 42) == SYNC_OK);
    join(t);

    printf("  T1: cond_waits=%ld cond_wait_ns=%.1f ms\n",
           w1->stats.cond_waits, (double)w1->stats.cond_wait_ns / 1e6);
    CHECK(got_result == SYNC_OK && got_item == 42);
    CHECK(w1->stats.cond_waits == 1);
    CHECK(w1->stats.cond_wait_ns >= 150LL * 1000000LL);
    CHECK(w0->stats.cond_waits == 0);

    atomic_store(&w0->victim, true);     /* bayat bayrak: kimse beklemiyor */
    CHECK(sync_lock(w0, b) == SYNC_OK);
    CHECK(atomic_load(&w0->victim) == false);
    sync_unlock(w0, b);
    CHECK(atomic_load(&dl_errors) == 0);
    buffer_destroy(b);
}

int main(void)
{
    run_pc("1) 4 üretici + 4 tüketici, 100000 öğe, A[8]", PER_THR, 0);
    run_pc("2) Aynı düzen, 300 ms sonra g_stop", -1, 300);
    run_victim();
    run_wait_count();
    printf("\n%s (%d başarısız)\n", failures ? "TEST BAŞARISIZ" : "TÜM TESTLER GEÇTİ", failures);
    return failures ? 1 : 0;
}
