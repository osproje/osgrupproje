/* sahte_moduller.c — main.c'yi uçtan uca denemek için config, logger,
 * producer, consumer, deadlock ve metrics modüllerinin basit sahte hâlleri.
 * main.c'nin akışını (başlatma, durdurma, yarıda hata) bu modüllerden
 * bağımsız olarak sınamaya yarar.
 *
 * Ortam değişkenleri:
 *   SAHTE_SURE=n     çalışma süresi (sn), varsayılan 2
 *   SAHTE_DL_HATA=1  dl_start başarısız olur (yarıda hata yolunu dener)
 *   SAHTE_CREATE_HATA=n  n'inci pthread_create EAGAIN ile başarısız olur
 *                    (Makefile bu dosyayı -Wl,--wrap=pthread_create ile bağlar)
 *
 * Yapılandırma dosyanın içeriğinden bağımsız olarak sabittir:
 *   A[5] B[5]; P1>A, P2>A; A>C1; A>C2>B; B>C3; hepsi 5 ms. */
#include "../src/common/ortak.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------- pthread_create hata enjeksiyonu ---------- */
int __real_pthread_create(pthread_t *t, const pthread_attr_t *a,
                          void *(*fn)(void *), void *arg);
int __wrap_pthread_create(pthread_t *t, const pthread_attr_t *a,
                          void *(*fn)(void *), void *arg);

/* SAHTE_CREATE_HATA=n ise n'inci çağrıda EAGAIN döner, diğerlerinde gerçek
 * pthread_create'i çağırır. Yalnızca main iş parçacığı çağırır.
 * Kilit: tutmaz. */
int __wrap_pthread_create(pthread_t *t, const pthread_attr_t *a,
                          void *(*fn)(void *), void *arg)
{
    static int calls;
    const char *n = getenv("SAHTE_CREATE_HATA");
    if (n && ++calls == atoi(n))
        return EAGAIN;
    return __real_pthread_create(t, a, fn, arg);
}

/* ---------- config.c yerine ---------- */

/* Bir tamponu sırasına göre doldurur. Kilit: tutmaz. */
static void add_buf(Config *cfg, const char *name, int cap)
{
    Buffer *b = &cfg->buffers[cfg->buffer_count];
    b->id = cfg->buffer_count++;
    snprintf(b->name, NAME_LEN, "%s", name);
    b->capacity = cap;
}

/* Bir iş parçacığını sırasına göre doldurur. Kilit: tutmaz. */
static void add_thr(Config *cfg, const char *name, bool prod, int in, int out)
{
    Worker *w = &cfg->threads[cfg->thread_count];
    w->id = cfg->thread_count++;
    snprintf(w->name, NAME_LEN, "%s", name);
    w->is_producer = prod;
    w->in_buf = in;
    w->out_buf = out;
    w->period_ms = 5;
    w->lock_order[0] = w->lock_order[1] = NO_BUFFER;
    atomic_init(&w->victim, false);
}

/* Sabit sahte yapılandırmayı kurar; path okunmaz. Kilit: tutmaz. */
bool config_load(const char *path, Config *cfg)
{
    (void)path;
    memset(cfg, 0, sizeof *cfg);
    const char *t = getenv("SAHTE_SURE");
    cfg->duration_s = t ? atoi(t) : 2;
    add_buf(cfg, "A", 5);
    add_buf(cfg, "B", 5);
    add_thr(cfg, "P1", true,  NO_BUFFER, 0);
    add_thr(cfg, "P2", true,  NO_BUFFER, 0);
    add_thr(cfg, "C1", false, 0, NO_BUFFER);
    add_thr(cfg, "C2", false, 0, 1);
    add_thr(cfg, "C3", false, 1, NO_BUFFER);
    return true;
}

/* ---------- logger.c yerine ---------- */
static FILE           *log_file;
static bool            log_echo;
static pthread_mutex_t log_mu = PTHREAD_MUTEX_INITIALIZER;
static long            log_lines;

/* Log dosyasını açar. Kilit: tutmaz. */
bool log_open(const char *path, bool echo)
{
    log_file = fopen(path, "w");
    if (log_file == NULL) { perror(path); return false; }
    log_echo = echo;
    return true;
}

/* Bir satır yazar. Kilit: log_mu. */
void log_event(const char *who, const char *fmt, ...)
{
    int rc = pthread_mutex_lock(&log_mu);
    if (rc != 0) { fprintf(stderr, "log kilidi: %s\n", strerror(rc)); abort(); }
    if (log_file) {
        va_list ap;
        fprintf(log_file, "[%s] ", who);
        va_start(ap, fmt); vfprintf(log_file, fmt, ap); va_end(ap);
        fputc('\n', log_file);
        log_lines++;
    }
    if (log_echo) {
        va_list ap;
        printf("[%s] ", who);
        va_start(ap, fmt); vprintf(fmt, ap); va_end(ap);
        putchar('\n');
    }
    rc = pthread_mutex_unlock(&log_mu);
    if (rc != 0) { fprintf(stderr, "log kilidi: %s\n", strerror(rc)); abort(); }
}

/* Log dosyasını kapatır. Kilit: tutmaz; join'den sonra çağrılır. */
void log_close(void)
{
    if (log_file) {
        printf("sahte log: %ld satır yazıldı\n", log_lines);
        fclose(log_file);
        log_file = NULL;
    }
}

/* ---------- producer.c / consumer.c yerine ---------- */

/* Üretici: g_stop'a kadar out_buf'a sayı koyar. Kilit: buffer_put içinde. */
void *producer_main(void *arg)
{
    Worker *w = arg;
    for (int i = 1; !atomic_load(&g_stop); i++) {
        if (buffer_put(w, &g_cfg.buffers[w->out_buf], i) != SYNC_OK) break;
        w->stats.produced++;
        sleep_ms(w->period_ms);
    }
    return NULL;
}

/* Tüketici: in_buf'tan alır, out_buf varsa oraya koyar. Kilit: buffer_* içinde. */
void *consumer_main(void *arg)
{
    Worker *w = arg;
    while (!atomic_load(&g_stop)) {
        int item;
        if (buffer_get(w, &g_cfg.buffers[w->in_buf], &item) != SYNC_OK) break;
        w->stats.consumed++;
        if (w->out_buf != NO_BUFFER) {
            if (buffer_put(w, &g_cfg.buffers[w->out_buf], item) != SYNC_OK) break;
            w->stats.produced++;
        }
        sleep_ms(w->period_ms);
    }
    return NULL;
}

/* ---------- deadlock.c yerine ---------- */
bool dl_start(void)
{
    const char *h = getenv("SAHTE_DL_HATA");
    return !(h && h[0] == '1');
}
void dl_stop(void) {}
void dl_wait_begin(int tid, WaitKind kind, int buf) { (void)tid; (void)kind; (void)buf; }
void dl_wait_end(int tid) { (void)tid; }
void dl_acquired(int tid, int buf) { (void)tid; (void)buf; }
void dl_released(int tid, int buf) { (void)tid; (void)buf; }
long dl_count(void) { return 0; }

/* ---------- metrics.c yerine ---------- */
void metrics_start(void) {}

/* İş parçacığı başına üretilen/tüketilen sayıları yazar. Kilit: tutmaz. */
void metrics_report(const Config *cfg, const char *csv_path)
{
    printf("sahte metrik (csv: %s):\n", csv_path);
    for (int i = 0; i < cfg->thread_count; i++) {
        const Worker *w = &cfg->threads[i];
        printf("  %-3s üretti=%ld tüketti=%ld\n", w->name,
               w->stats.produced, w->stats.consumed);
    }
}
