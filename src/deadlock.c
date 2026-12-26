/* deadlock.c — Kilitlenme (deadlock) izleyicisi: bekleme grafiğini tutar,
 * 200 ms'de bir graf indirgeme yöntemiyle tarar, döngüleri bulur ve
 * mümkünse bir kurban seçerek kurtarmaya çalışır. */
#include "common/ortak.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------- İç durum ----------
 * Her iş parçacığı için hangi tür beklemede olduğu, hangi tamponu
 * beklediği ve bir "sayaç" (her wait_begin/wait_end'de artar). Sayaç,
 * 20 ms arayla yapılan ikinci taramada gerçekten ilerleme olup olmadığını
 * anlamak için kullanılır (yanlış alarmı önler).
 * Her tampon için de o an kilidi elinde tutan iş parçacığının kimliği.
 * Hepsi tek iç mutex (dl_mutex) altında korunur. */
typedef struct {
    WaitKind kind;
    int buf;
    unsigned long seq;
} WaitState;

static pthread_mutex_t dl_mutex = PTHREAD_MUTEX_INITIALIZER;
static WaitState wait_state[MAX_THREADS];
static int lock_owner[MAX_BUFFERS];

static pthread_t monitor_thread;
static atomic_bool monitor_running = false;

static atomic_long detected_count = 0;

/* dl_mutex'i alır. Hata (EINVAL, EDEADLK...) programlama hatasıdır:
 * mesaj yazılır ve program durdurulur. Kilit: dl_mutex'i ALIR. */
static void dl_lock(void)
{
    int rc = pthread_mutex_lock(&dl_mutex);
    if (rc != 0) {
        fprintf(stderr, "HATA: izleyici kilidi alınamadı: %s\n", strerror(rc));
        abort();
    }
}

/* dl_mutex'i bırakır; hata olursa mesaj yazıp programı durdurur.
 * Kilit: dl_mutex tutulurken çağrılır, dönüşte bırakılmıştır. */
static void dl_unlock(void)
{
    int rc = pthread_mutex_unlock(&dl_mutex);
    if (rc != 0) {
        fprintf(stderr, "HATA: izleyici kilidi bırakılamadı: %s\n", strerror(rc));
        abort();
    }
}

/* Son bildirilen kilitlenme kümesinin imzası (ölü iş parçacıklarının bit
 * kümesi) ve o raporda her iş parçacığının seq değeri. Aynı küme tekrar
 * görülse bile seq değişmişse (kurban kilitlerini bırakıp aynı ikiliyle
 * yeniden kilitlenmiş demektir) bu YENİ bir kilitlenmedir; yalnızca küme
 * ve seq'lerin ikisi de aynıysa "zaten raporlandı" sayılır. Küme boşalınca
 * imza sıfırlanır. */
static unsigned long long last_reported_signature;
static unsigned long      reported_seq[MAX_THREADS];

/* Kurtarma sırasında döngüdeki hep aynı iş parçacığının kurban seçilmemesi
 * için döner sayaç (bkz. report_lock_cycles_and_recover). */
static atomic_long victim_round = 0;

/* n elemanlı anlık görüntüden (snap_wait, snap_owner) "canlı" kümesini
 * hesaplar: beklemeyen herkes canlıdır; WAIT_LOCK'ta bekleyen, kilidin
 * sahibi yoksa ya da sahibi canlıysa canlıdır; WAIT_NOT_EMPTY/NOT_FULL'da
 * bekleyen, o tampona yazan/o tampondan okuyan en az bir canlı iş
 * parçacığı varsa canlıdır. Değişiklik kalmayana kadar tekrarlanır.
 * Kilit: tutmaz, yalnızca yerel diziler üzerinde çalışır. */
static void compute_alive(const WaitState *snap_wait, const int *snap_owner, int n, bool *alive)
{
    for (int i = 0; i < n; i++) {
        alive[i] = (snap_wait[i].kind == WAIT_NONE);
    }

    bool changed = true;
    while (changed) {
        changed = false;
        for (int i = 0; i < n; i++) {
            if (alive[i]) continue;

            WaitKind k = snap_wait[i].kind;
            int buf = snap_wait[i].buf;

            if (k == WAIT_LOCK) {
                int owner = (buf >= 0 && buf < MAX_BUFFERS) ? snap_owner[buf] : NO_BUFFER;
                if (owner == NO_BUFFER || owner == i || alive[owner]) {
                    alive[i] = true;
                    changed = true;
                }
            } else if (k == WAIT_NOT_EMPTY) {
                for (int j = 0; j < n; j++) {
                    if (g_cfg.threads[j].out_buf == buf && alive[j]) {
                        alive[i] = true;
                        changed = true;
                        break;
                    }
                }
            } else if (k == WAIT_NOT_FULL) {
                for (int j = 0; j < n; j++) {
                    if (g_cfg.threads[j].in_buf == buf && alive[j]) {
                        alive[i] = true;
                        changed = true;
                        break;
                    }
                }
            }
        }
    }
}

/* Ölü kümedeki iş parçacıkları içinde yalnızca kilit bekleyenler (WAIT_LOCK)
 * üzerinden sahiplik zincirlerini izleyerek bütün kilit döngülerini bulur.
 * Bir iş parçacığı aynı anda en fazla bir kilit beklediği için döngüler
 * ayrıktır; gezilen düğümler 'seen' içinde tutulur, böylece aynı döngü iki kez
 * raporlanmaz. Her döngüyü "P1 -> B (sahibi C2) -> A (sahibi P1)" biçiminde
 * günlüğe yazar ve her birinden bir kurban seçer (victim = true). Yalnızca
 * ilk döngü çözülseydi, o sürekli yeniden kilitlendiğinde diğerleri hiç
 * çözülmezdi. Döngü yoksa (kilitlenme yalnızca tampon beklemelerinden
 * oluşuyorsa) kurtarma yapılamadığını bildirir.
 * Dönüş: bulunan döngü sayısı.
 * Kilit: tutmaz (yalnızca anlık görüntü üzerinde çalışır); victim
 * bayrağını atomik olarak günceller. */
static int report_lock_cycles_and_recover(const WaitState *snap, const int *owner, int n, unsigned long long dead_mask)
{
    int cycles = 0;
    unsigned long long seen = 0;    /* önceki zincirlerde gezilenler */

    /* Döngülerde hep aynı iş parçacığı kaybetmesin diye kurban sırayla
     * seçilir. Sayaç tarama başına bir kez artar: döngü başına artsaydı iki
     * döngü varken her birinde hep aynı sıradaki kurban olurdu. */
    long round = atomic_load(&victim_round);

    for (int i = 0; i < n; i++) {
        if (!(dead_mask & (1ULL << i))) continue;

        int path[MAX_THREADS];
        int path_buf[MAX_THREADS];
        unsigned long long on_path = 0;
        int len = 0;
        int cur = i;
        int cycle_start_idx = -1;

        while (snap[cur].kind == WAIT_LOCK && !(seen & (1ULL << cur))) {
            if (on_path & (1ULL << cur)) {
                for (int k = 0; k < len; k++) {
                    if (path[k] == cur) { cycle_start_idx = k; break; }
                }
                break;
            }

            on_path |= (1ULL << cur);
            int buf = snap[cur].buf;
            path[len] = cur;
            path_buf[len] = buf;
            len++;

            int own = (buf >= 0 && buf < MAX_BUFFERS) ? owner[buf] : NO_BUFFER;
            if (own == NO_BUFFER) break; /* kilit sahipsiz, döngü yok */
            cur = own;
        }
        seen |= on_path;

        if (cycle_start_idx < 0) continue;
        cycles++;

        char line[512];
        int off = snprintf(line, sizeof(line), "%s", g_cfg.threads[path[cycle_start_idx]].name);
        for (int k = cycle_start_idx; k < len && off < (int)sizeof(line); k++) {
            int owner_tid = (k + 1 < len) ? path[k + 1] : path[cycle_start_idx];
            off += snprintf(line + off, sizeof(line) - (size_t)off, " -> %s (sahibi %s)",
                             g_cfg.buffers[path_buf[k]].name,
                             g_cfg.threads[owner_tid].name);
        }
        log_event("İZLEYİCİ", "Kilit döngüsü tespit edildi: %s", line);

        int cycle_len = len - cycle_start_idx;
        int victim_tid = path[cycle_start_idx + (int)(round % cycle_len)];
        atomic_store(&g_cfg.threads[victim_tid].victim, true);
        log_event("İZLEYİCİ", "%s kurban seçildi: kilitlerini bırakıp yeniden deneyecek",
                   g_cfg.threads[victim_tid].name);
    }

    if (cycles > 0) {
        atomic_fetch_add(&victim_round, 1);
    } else {
        log_event("İZLEYİCİ",
                   "Kilitlenme tampon beklemelerinden oluşuyor (kilit döngüsü yok), "
                   "kurtarma yapılamıyor; bir kez raporlandı");
    }
    return cycles;
}

/* Ölü kümedeki iş parçacıklarının adlarını ve her tampon için (2 ya da
 * daha fazla iş parçacığı aynı kilidi bekliyorsa) kaynak çekişmesini
 * günlüğe yazar. Kilit: tutmaz. */
static void report_blocked_and_contention(const WaitState *snap, int n, unsigned long long dead_mask)
{
    char line[512];
    int off = 0;
    for (int i = 0; i < n; i++) {
        if (!(dead_mask & (1ULL << i))) continue;
        off += snprintf(line + off, sizeof(line) - (size_t)off, "%s%s",
                         (off == 0 ? "" : ", "), g_cfg.threads[i].name);
        if (off >= (int)sizeof(line)) break;
    }
    log_event("İZLEYİCİ", "Bloke iş parçacıkları: %s", line);

    for (int b = 0; b < g_cfg.buffer_count; b++) {
        int waiters = 0;
        for (int i = 0; i < n; i++) {
            if (snap[i].kind == WAIT_LOCK && snap[i].buf == b) waiters++;
        }
        if (waiters >= 2) {
            log_event("İZLEYİCİ", "Kaynak çekişmesi: %s kilidi için %d iş parçacığı bekliyor",
                       g_cfg.buffers[b].name, waiters);
        }
    }
}

/* Tek bir tarama: anlık görüntü al, canlı kümesini hesapla; ölü küme
 * boşsa dön. Doluysa yanlış alarmı önlemek için 20 ms sonra yeniden tara;
 * iki taramada da aynı küme ölü ve sayaçları değişmemişse kilitlenme
 * kabul edilir ve raporlanır (aynı küme zaten raporlandıysa tekrar
 * sayılmaz). Kilit: dl_mutex'i yalnızca anlık görüntü alırken tutar. */
static void scan_tick(void)
{
    int n = g_cfg.thread_count;
    if (n <= 0 || n > MAX_THREADS) return;

    WaitState snap1[MAX_THREADS];
    int owner1[MAX_BUFFERS];

    dl_lock();
    memcpy(snap1, wait_state, sizeof(WaitState) * (size_t)n);
    memcpy(owner1, lock_owner, sizeof(lock_owner));
    dl_unlock();

    bool alive1[MAX_THREADS];
    compute_alive(snap1, owner1, n, alive1);

    unsigned long long dead1 = 0;
    for (int i = 0; i < n; i++) if (!alive1[i]) dead1 |= (1ULL << i);

    if (dead1 == 0) {
        last_reported_signature = 0;
        return;
    }

    sleep_ms(20);

    WaitState snap2[MAX_THREADS];
    int owner2[MAX_BUFFERS];

    dl_lock();
    memcpy(snap2, wait_state, sizeof(WaitState) * (size_t)n);
    memcpy(owner2, lock_owner, sizeof(lock_owner));
    dl_unlock();

    bool alive2[MAX_THREADS];
    compute_alive(snap2, owner2, n, alive2);

    unsigned long long dead2 = 0;
    for (int i = 0; i < n; i++) if (!alive2[i]) dead2 |= (1ULL << i);

    if (dead2 != dead1) return; /* küme değişti, henüz kararlı değil */

    for (int i = 0; i < n; i++) {
        if ((dead2 & (1ULL << i)) && snap1[i].seq != snap2[i].seq) {
            return; /* ilerleme var, yanlış alarm */
        }
    }

    if (dead2 == last_reported_signature) {
        /* Aynı iş parçacığı kümesi ölü görünüyor; ama kurban kilitlerini
         * bırakıp aynı ikiliyle yeniden kilitlenmiş olabilir (deney 3'te
         * sık görülür). seq'ler de aynıysa gerçekten süregelen, önceden
         * raporlanmış kilitlenmedir; herhangi biri değiştiyse YENİ bir
         * kilitlenme epizodudur ve tekrar raporlanıp kurban seçilmelidir. */
        bool same_episode = true;
        for (int i = 0; i < n; i++) {
            if ((dead2 & (1ULL << i)) && snap2[i].seq != reported_seq[i]) {
                same_episode = false;
                break;
            }
        }
        if (same_episode) return;
    }

    report_blocked_and_contention(snap2, n, dead2);
    int cycles = report_lock_cycles_and_recover(snap2, owner2, n, dead2);
    /* Birbirinden bağımsız her kilit döngüsü ayrı bir kilitlenmedir. */
    atomic_fetch_add(&detected_count, cycles > 0 ? cycles : 1);
    last_reported_signature = dead2;
    for (int i = 0; i < n; i++) reported_seq[i] = snap2[i].seq;
}

/* İzleyici iş parçacığının gövdesi: 200 ms'yi 20 ms'lik parçalara bölerek
 * uyur, böylece dl_stop çağrıldığında hızlı çıkar. */
static void *dl_monitor_main(void *arg)
{
    (void)arg;
    while (atomic_load(&monitor_running)) {
        for (int i = 0; i < 10 && atomic_load(&monitor_running); i++) {
            sleep_ms(20);
        }
        if (!atomic_load(&monitor_running)) break;
        scan_tick();
    }
    return NULL;
}

/* İzleyici iş parçacığını başlatır: iç durumu sıfırlar ve iş parçacığını
 * oluşturur. Kilit: dl_mutex altında durumu sıfırlar. */
bool dl_start(void)
{
    dl_lock();
    for (int i = 0; i < MAX_THREADS; i++) {
        wait_state[i].kind = WAIT_NONE;
        wait_state[i].buf = NO_BUFFER;
        wait_state[i].seq = 0;
    }
    for (int i = 0; i < MAX_BUFFERS; i++) {
        lock_owner[i] = NO_BUFFER;
    }
    dl_unlock();

    last_reported_signature = 0;
    for (int i = 0; i < MAX_THREADS; i++) reported_seq[i] = 0;
    atomic_store(&victim_round, 0);
    atomic_store(&detected_count, 0);
    atomic_store(&monitor_running, true);

    int rc = pthread_create(&monitor_thread, NULL, dl_monitor_main, NULL);
    if (rc != 0) {
        fprintf(stderr, "HATA: izleyici iş parçacığı başlatılamadı: %s\n", strerror(rc));
        atomic_store(&monitor_running, false);
        return false;
    }
    return true;
}

/* İzleyici iş parçacığını durdurur ve join eder. Kilit: tutmaz. */
void dl_stop(void)
{
    if (!atomic_load(&monitor_running)) return;
    atomic_store(&monitor_running, false);
    int rc = pthread_join(monitor_thread, NULL);
    if (rc != 0)
        fprintf(stderr, "HATA: izleyici iş parçacığı beklenemedi: %s\n", strerror(rc));
}

/* tid'in buf üzerinde kind türünde beklemeye başladığını kaydeder.
 * Yalnızca sync.c çağırır. Kilit: dl_mutex. */
void dl_wait_begin(int tid, WaitKind kind, int buf)
{
    if (tid < 0 || tid >= MAX_THREADS) return;
    dl_lock();
    wait_state[tid].kind = kind;
    wait_state[tid].buf = buf;
    wait_state[tid].seq++;
    dl_unlock();
}

/* tid'in beklemesinin bittiğini kaydeder. Yalnızca sync.c çağırır.
 * Kilit: dl_mutex. */
void dl_wait_end(int tid)
{
    if (tid < 0 || tid >= MAX_THREADS) return;
    dl_lock();
    wait_state[tid].kind = WAIT_NONE;
    wait_state[tid].buf = NO_BUFFER;
    wait_state[tid].seq++;
    dl_unlock();
}

/* tid'in buf kilidini aldığını kaydeder. Yalnızca sync.c çağırır.
 * Kilit: dl_mutex. */
void dl_acquired(int tid, int buf)
{
    if (buf < 0 || buf >= MAX_BUFFERS) return;
    dl_lock();
    lock_owner[buf] = tid;
    dl_unlock();
}

/* tid'in buf kilidini bıraktığını kaydeder. Yalnızca sync.c çağırır.
 * Kilit: dl_mutex. */
void dl_released(int tid, int buf)
{
    if (buf < 0 || buf >= MAX_BUFFERS) return;
    dl_lock();
    if (lock_owner[buf] == tid) {
        lock_owner[buf] = NO_BUFFER;
    }
    dl_unlock();
}

/* Tespit edilen kilitlenme sayısını döndürür. Kilit: tutmaz (atomik okuma). */
long dl_count(void)
{
    return atomic_load(&detected_count);
}

/* TEST KANCASI: ortak.h sözleşmesinin parçası değildir, yalnızca
 * tests/test_deadlock.c gerçek izleyici iş parçacığını başlatmadan tek
 * bir tarama çalıştırabilsin diye vardır (bkz. deadlock_test.h). */
void dl_test_scan_once(void)
{
    scan_tick();
}
