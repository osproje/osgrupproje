/* tests/test_deadlock.c — deadlock.c için elle kurulmuş senaryolarla test.
 * Gerçek Worker/Buffer iş parçacıkları başlatılmaz;
 * dl_wait_begin / dl_acquired / dl_released doğrudan çağrılarak durum
 * elle kurulur, sonra dl_test_scan_once() ile tek bir tarama tetiklenir.
 *
 * "make test" ile çalıştırılır; elle derlemek için (repo kökünden):
 *   gcc -std=c11 -D_GNU_SOURCE -Wall -Wextra -pthread -Isrc \
 *       -o build/test_deadlock tests/test_deadlock.c \
 *       src/deadlock.c src/logger.c src/common/utils.c
 *   ./build/test_deadlock
 */
#include "../src/common/ortak.h"
#include "../src/deadlock_test.h"
#include <stdio.h>
#include <string.h>

/* main.c bu teste bağlanmaz; extern g_cfg/g_stop'u burada tanımlıyoruz
 * ki deadlock.c bağlansın. */
Config      g_cfg;
atomic_bool g_stop = false;

static int failures = 0;

static void check(const char *ad, bool kosul)
{
    if (kosul) {
        printf("  [OK]   %s\n", ad);
    } else {
        printf("  [FAIL] %s\n", ad);
        failures++;
    }
}

static void reset_cfg(void)
{
    memset(&g_cfg, 0, sizeof(g_cfg));
    for (int i = 0; i < MAX_THREADS; i++) {
        g_cfg.threads[i].in_buf = NO_BUFFER;
        g_cfg.threads[i].out_buf = NO_BUFFER;
        atomic_store(&g_cfg.threads[i].victim, false);
    }
}

/* Senaryo 1: iki iş parçacığı kilitleri ters sırada alır -> 2'li döngü.
 * P1 (A sahibi) B'yi bekliyor; C2 (B sahibi) A'yı bekliyor. Alarm ÇIKMALI. */
static void senaryo_2li_dongu(void)
{
    printf("Senaryo 1: 2'li kilit döngüsü\n");
    reset_cfg();
    g_cfg.buffer_count = 2;
    strcpy(g_cfg.buffers[0].name, "A");
    strcpy(g_cfg.buffers[1].name, "B");
    g_cfg.thread_count = 2;
    strcpy(g_cfg.threads[0].name, "P1");
    strcpy(g_cfg.threads[1].name, "C2");

    dl_start();
    dl_stop(); /* gerçek izleyici iş parçacığını hemen durdur: durumu sıfırlar,
                * taramayı yalnızca aşağıdaki dl_test_scan_once() yapar
                * (yoksa izleyici iş parçacığı da aynı anda tarayıp çift
                * sayıma/veri yarışına yol açardı). */
    dl_acquired(0, 0); /* P1 -> A */
    dl_acquired(1, 1); /* C2 -> B */
    dl_wait_begin(0, WAIT_LOCK, 1); /* P1, B'yi bekliyor */
    dl_wait_begin(1, WAIT_LOCK, 0); /* C2, A'yi bekliyor */

    long before = dl_count();
    dl_test_scan_once();
    long after = dl_count();

    check("kilitlenme tespit edildi (dl_count arttı)", after == before + 1);
    check("P1 ya da C2 kurban seçildi",
          atomic_load(&g_cfg.threads[0].victim) || atomic_load(&g_cfg.threads[1].victim));
    dl_stop();
}

/* Senaryo 2: üç iş parçacıklı döngü: T0->buf1(T1 sahibi), T1->buf2(T2
 * sahibi), T2->buf0(T0 sahibi). Alarm ÇIKMALI. */
static void senaryo_3lu_dongu(void)
{
    printf("Senaryo 2: 3'lü kilit döngüsü\n");
    reset_cfg();
    g_cfg.buffer_count = 3;
    strcpy(g_cfg.buffers[0].name, "A");
    strcpy(g_cfg.buffers[1].name, "B");
    strcpy(g_cfg.buffers[2].name, "C");
    g_cfg.thread_count = 3;
    strcpy(g_cfg.threads[0].name, "T0");
    strcpy(g_cfg.threads[1].name, "T1");
    strcpy(g_cfg.threads[2].name, "T2");

    dl_start();
    dl_stop(); /* gerçek izleyici iş parçacığını hemen durdur: durumu sıfırlar,
                * taramayı yalnızca aşağıdaki dl_test_scan_once() yapar
                * (yoksa izleyici iş parçacığı da aynı anda tarayıp çift
                * sayıma/veri yarışına yol açardı). */
    dl_acquired(0, 0);
    dl_acquired(1, 1);
    dl_acquired(2, 2);
    dl_wait_begin(0, WAIT_LOCK, 1);
    dl_wait_begin(1, WAIT_LOCK, 2);
    dl_wait_begin(2, WAIT_LOCK, 0);

    long before = dl_count();
    dl_test_scan_once();
    long after = dl_count();

    check("kilitlenme tespit edildi (dl_count arttı)", after == before + 1);
    bool bir_kurban = atomic_load(&g_cfg.threads[0].victim)
                    || atomic_load(&g_cfg.threads[1].victim)
                    || atomic_load(&g_cfg.threads[2].victim);
    check("döngüdeki üç iş parçacığından biri kurban seçildi", bir_kurban);
    dl_stop();
}

/* Senaryo 3: döngü yok. T0, T1'in sahip olduğu kilidi bekliyor ama T1
 * hiçbir şey beklemiyor (canlı) -> T0 de canlı sayılmalı. Alarm ÇIKMAMALI. */
static void senaryo_dongu_yok(void)
{
    printf("Senaryo 3: döngü yok\n");
    reset_cfg();
    g_cfg.buffer_count = 1;
    strcpy(g_cfg.buffers[0].name, "A");
    g_cfg.thread_count = 2;
    strcpy(g_cfg.threads[0].name, "T0");
    strcpy(g_cfg.threads[1].name, "T1");

    dl_start();
    dl_stop(); /* gerçek izleyici iş parçacığını hemen durdur: durumu sıfırlar,
                * taramayı yalnızca aşağıdaki dl_test_scan_once() yapar
                * (yoksa izleyici iş parçacığı da aynı anda tarayıp çift
                * sayıma/veri yarışına yol açardı). */
    dl_acquired(1, 0);              /* T1, A'nin sahibi */
    dl_wait_begin(0, WAIT_LOCK, 0); /* T0, A'yi bekliyor */
    /* T1 beklemiyor: WAIT_NONE (varsayılan) */

    long before = dl_count();
    dl_test_scan_once();
    long after = dl_count();

    check("kilitlenme tespit edilmedi (dl_count değişmedi)", after == before);
    check("hiçbir iş parçacığı kurban seçilmedi",
          !atomic_load(&g_cfg.threads[0].victim) && !atomic_load(&g_cfg.threads[1].victim));
    dl_stop();
}

/* Senaryo 4: Deney 5 tuzağı. A ve B arasında görünürde bir bağımlılık
 * döngüsü var (C1: A'yi tüketir B'yi üretir, C2: B'yi tüketir A'yi
 * üretir) ama P (yalnızca A üretir, bloke değil) ve C3 (yalnızca B'yi
 * okur, bloke değil) döngüyü kırar. Alarm ÇIKMAMALI. */
static void senaryo_deney5_tuzagi(void)
{
    printf("Senaryo 4: deney 5 benzeri tampon döngüsü (tuzak)\n");
    reset_cfg();
    g_cfg.buffer_count = 2;
    strcpy(g_cfg.buffers[0].name, "A");
    strcpy(g_cfg.buffers[1].name, "B");
    g_cfg.thread_count = 4;

    strcpy(g_cfg.threads[0].name, "P");
    g_cfg.threads[0].is_producer = true;
    g_cfg.threads[0].out_buf = 0; /* yalnızca A üretir, bloke değil */

    strcpy(g_cfg.threads[1].name, "C1");
    g_cfg.threads[1].in_buf = 0;  /* A'yı tüketir */
    g_cfg.threads[1].out_buf = 1; /* B'yi üretir */

    strcpy(g_cfg.threads[2].name, "C2");
    g_cfg.threads[2].in_buf = 1;  /* B'yi tüketir */
    g_cfg.threads[2].out_buf = 0; /* A'yı üretir */

    strcpy(g_cfg.threads[3].name, "C3");
    g_cfg.threads[3].in_buf = 1;  /* yalnızca B'yi okur, bloke değil */
    g_cfg.threads[3].out_buf = NO_BUFFER;

    dl_start();
    dl_stop(); /* gerçek izleyici iş parçacığını hemen durdur: durumu sıfırlar,
                * taramayı yalnızca aşağıdaki dl_test_scan_once() yapar
                * (yoksa izleyici iş parçacığı da aynı anda tarayıp çift
                * sayıma/veri yarışına yol açardı). */
    /* P ve C3 çalışıyor (WAIT_NONE, varsayılan). C1, A boş olduğu için
     * bekliyor; C2, B dolu olduğu için (kapasite doldu) bekliyor. */
    dl_wait_begin(1, WAIT_NOT_EMPTY, 0); /* C1, A'da veri bekliyor */
    dl_wait_begin(2, WAIT_NOT_FULL, 1);  /* C2, B'de yer bekliyor */

    long before = dl_count();
    dl_test_scan_once();
    long after = dl_count();

    check("kilitlenme tespit edilmedi (P ve C3 döngü dışında canlı)", after == before);
    check("hiçbir iş parçacığı kurban seçilmedi",
          !atomic_load(&g_cfg.threads[0].victim) && !atomic_load(&g_cfg.threads[1].victim)
          && !atomic_load(&g_cfg.threads[2].victim) && !atomic_load(&g_cfg.threads[3].victim));
    dl_stop();
}

/* Senaryo 5: kurban kilitlerini bırakıp aynı ikiliyle yeniden kilitleniyor
 * (deney 3'te sık görülen durum). Ölü küme (dead_mask) birebir aynı kalsa
 * bile bu YENİ bir kilitlenmedir (seq değişti); dl_count ikinci kez de
 * artmalı, yoksa izleyici programı süresiz takılı bırakır. */
static void senaryo_ayni_ikili_tekrar_kilitlenir(void)
{
    printf("Senaryo 5: aynı ikili kurtarmadan sonra tekrar kilitleniyor\n");
    reset_cfg();
    g_cfg.buffer_count = 2;
    strcpy(g_cfg.buffers[0].name, "A");
    strcpy(g_cfg.buffers[1].name, "B");
    g_cfg.thread_count = 2;
    strcpy(g_cfg.threads[0].name, "P1");
    strcpy(g_cfg.threads[1].name, "C2");

    dl_start();
    dl_stop();

    dl_acquired(0, 0);
    dl_acquired(1, 1);
    dl_wait_begin(0, WAIT_LOCK, 1);
    dl_wait_begin(1, WAIT_LOCK, 0);

    long once = dl_count();
    dl_test_scan_once();
    long twice = dl_count();
    check("ilk kilitlenme tespit edildi", twice == once + 1);

    /* Kurban (sync.c'de olacağı gibi) kilitlerini bırakıp beklemeyi
     * bitirir, sonra aynı iki kilidi yine ters sırada alıp tekrar
     * birbirini bekler. dl_wait_end/dl_wait_begin seq'i artırır. */
    dl_wait_end(0);
    dl_wait_end(1);
    dl_released(0, 0);
    dl_released(1, 1);

    dl_acquired(0, 0);
    dl_acquired(1, 1);
    dl_wait_begin(0, WAIT_LOCK, 1);
    dl_wait_begin(1, WAIT_LOCK, 0);

    long before2 = dl_count();
    dl_test_scan_once();
    long after2 = dl_count();
    check("aynı ikili tekrar kilitlenince de yeni kilitlenme sayıldı (eski hata: sayılmıyordu)",
          after2 == before2 + 1);
}

/* Senaryo 6 için iki bağımsız döngüyü kurar: T0-T1 (A,B) ve T2-T3 (C,D). */
static void iki_dongu_kur(void)
{
    for (int i = 0; i < 4; i++)
        dl_acquired(i, i);
    dl_wait_begin(0, WAIT_LOCK, 1);
    dl_wait_begin(1, WAIT_LOCK, 0);
    dl_wait_begin(2, WAIT_LOCK, 3);
    dl_wait_begin(3, WAIT_LOCK, 2);
}

/* a ve b'den tam olarak biri kurbansa onun kimliğini, yoksa -1 döndürür;
 * iki bayrağı da sıfırlar (sync_lock'un yapacağı gibi). */
static int tek_kurban(int a, int b)
{
    bool va = atomic_exchange(&g_cfg.threads[a].victim, false);
    bool vb = atomic_exchange(&g_cfg.threads[b].victim, false);
    if (va == vb)
        return -1;
    return va ? a : b;
}

/* Senaryo 6: aynı anda iki bağımsız döngü. Her ikisi de aynı taramada
 * çözülmeli; yalnızca ilki çözülürse ve o sürekli yeniden kilitlenirse
 * ikincisi sonsuza dek kilitli kalır. Kurban her döngüde sırayla değişmeli. */
static void senaryo_iki_bagimsiz_dongu(void)
{
    printf("Senaryo 6: iki bağımsız kilit döngüsü\n");
    reset_cfg();
    g_cfg.buffer_count = 4;
    g_cfg.thread_count = 4;
    for (int i = 0; i < 4; i++) {
        snprintf(g_cfg.buffers[i].name, NAME_LEN, "%c", 'A' + i);
        snprintf(g_cfg.threads[i].name, NAME_LEN, "T%d", i);
    }

    dl_start();
    dl_stop();

    iki_dongu_kur();
    long before = dl_count();
    dl_test_scan_once();
    int k1 = tek_kurban(0, 1), k2 = tek_kurban(2, 3);
    check("iki döngü iki kilitlenme sayıldı", dl_count() == before + 2);
    check("her döngüden tam bir kurban seçildi", k1 >= 0 && k2 >= 0);

    for (int i = 0; i < 4; i++) {
        dl_wait_end(i);
        dl_released(i, i);
    }
    iki_dongu_kur();
    before = dl_count();
    dl_test_scan_once();
    int y1 = tek_kurban(0, 1), y2 = tek_kurban(2, 3);
    check("yeniden kilitlenince ikisi de yine sayıldı", dl_count() == before + 2);
    check("ikinci turda her döngüde diğer iş parçacığı kurban oldu",
          y1 >= 0 && y2 >= 0 && y1 != k1 && y2 != k2);
}

int main(void)
{
    senaryo_2li_dongu();
    senaryo_3lu_dongu();
    senaryo_dongu_yok();
    senaryo_deney5_tuzagi();
    senaryo_ayni_ikili_tekrar_kilitlenir();
    senaryo_iki_bagimsiz_dongu();

    if (failures == 0) {
        printf("\nTÜM TESTLER GEÇTİ\n");
        return 0;
    }
    printf("\n%d TEST BAŞARISIZ\n", failures);
    return 1;
}
