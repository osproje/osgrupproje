#ifndef ORTAK_H
#define ORTAK_H
/* ORTAK SÖZLEŞME: üç modül yalnızca buradaki tipler ve fonksiyonlarla konuşur.
 * Değişiklik gerekiyorsa önce gruba yazılır, sonra tek kişi değiştirir. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>

#define MAX_THREADS 64
#define MAX_BUFFERS 26          /* A..Z */
#define NAME_LEN    16
#define NO_BUFFER   (-1)

/* ---------- Ortak tipler ---------- */
typedef enum { SYNC_OK, SYNC_STOP, SYNC_VICTIM } SyncResult;
/* SYNC_STOP: süre doldu. SYNC_VICTIM: kilitlenmeyi çözmek için seçildi; elindeki kilitleri bırakıp baştan dener. */

typedef enum { WAIT_NONE, WAIT_LOCK, WAIT_NOT_FULL, WAIT_NOT_EMPTY } WaitKind;

typedef struct {                /* bir tampon */
    int  id;                    /* config.buffers içindeki sıra; kilit kimliği de budur */
    char name[NAME_LEN];        /* "A" */
    int  capacity, count, head, tail;
    int *data;
    long total_put, total_get;  /* kilit altında artar */
    atomic_long contended;      /* kilit ilk denemede alınamadı */
    pthread_mutex_t mutex;
    pthread_cond_t  not_full, not_empty;
} Buffer;

typedef struct {                /* yalnızca sahibi olan iş parçacığı yazar */
    long produced, consumed;
    long lock_waits, cond_waits;        /* kaç kez beklendi */
    long long lock_wait_ns, cond_wait_ns;
    long victim_count;
} ThreadStats;

typedef struct {
    int  id;                    /* config.threads içindeki sıra */
    char name[NAME_LEN];        /* "P1", "C3" */
    bool is_producer;
    int  in_buf, out_buf;       /* tampon sırası ya da NO_BUFFER */
    int  period_ms;
    int  lock_order[2];         /* "P1#A,B" satırı; yoksa {NO_BUFFER, NO_BUFFER} */
    atomic_bool victim;         /* deadlock.c true yapar, sync.c okuyup sıfırlar */
    ThreadStats stats;
    pthread_t handle;
} Worker;

typedef struct {
    int    duration_s;
    int    buffer_count, thread_count;
    Buffer buffers[MAX_BUFFERS];
    Worker threads[MAX_THREADS];
} Config;

extern Config      g_cfg;       /* main.c içinde tanımlı */
extern atomic_bool g_stop;      /* süre dolunca main.c true yapar */

/* ---------- Çekirdek: utils.c, sync.c, buffer.c, main.c ---------- */
long long now_ns(void);
void sleep_ms(int ms);

SyncResult sync_lock(Worker *w, Buffer *b);      /* log + ölçüm + dl_* çağrılarını içerir */
void       sync_unlock(Worker *w, Buffer *b);
SyncResult sync_wait(Worker *w, Buffer *b, WaitKind kind);

bool buffer_init(Buffer *b);                     /* name ve capacity dolu gelir */
void buffer_destroy(Buffer *b);
bool buffer_is_full(const Buffer *b);            /* kilit tutulurken çağrılır */
bool buffer_is_empty(const Buffer *b);
SyncResult buffer_put(Worker *w, Buffer *b, int item);    /* doluysa bekler */
SyncResult buffer_get(Worker *w, Buffer *b, int *item);   /* boşsa bekler */
bool buffer_try_put_locked(Buffer *b, int item); /* kilit zaten sizde; beklemez */
bool buffer_try_get_locked(Buffer *b, int *item);

/* ---------- Girdi ve iş parçacıkları: config.c, logger.c, producer.c, consumer.c ---------- */
bool config_load(const char *path, Config *cfg); /* hatalı satırın numarasını yazar, false döner */

bool log_open(const char *path, bool echo);      /* echo: terminale de yaz */
void log_event(const char *who, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
void log_close(void);

void *producer_main(void *worker);               /* arg: Worker* */
void *consumer_main(void *worker);

/* ---------- Kilitlenme izleyicisi ve metrikler: deadlock.c, metrics.c ---------- */
bool dl_start(void);                             /* izleyici iş parçacığını başlatır */
void dl_stop(void);
void dl_wait_begin(int tid, WaitKind kind, int buf);  /* bu dördünü yalnızca sync.c çağırır */
void dl_wait_end(int tid);
void dl_acquired(int tid, int buf);
void dl_released(int tid, int buf);
long dl_count(void);                             /* tespit edilen kilitlenme sayısı */

void metrics_start(void);
void metrics_report(const Config *cfg, const char *csv_path); /* join'den sonra çağrılır */
#endif
