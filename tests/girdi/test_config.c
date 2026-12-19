/* test_config.c — config.c için birim testleri (Kişi 2).
 * Yalnızca config.c ile bağlanır. Repo kökünden çalıştırılır:
 *   tests/girdi/calistir.sh
 * Geçerli dosyalarda alanlar, hatalı dosyalarda false dönüşü ve hata
 * mesajındaki satır numarası denetlenir. */
#include "../../src/common/ortak.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define CFG_DIR "tests/girdi/configs/"

static Config cfg;          /* büyük yapı; yığına koymamak için statik */
static int failures = 0;

#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stdout, "  BAŞARISIZ: %s (satır %d)\n", #cond, __LINE__); \
            failures++;                                                     \
        }                                                                   \
    } while (0)

/* config_load'u çağırır; stderr'e yazdıklarını out'a toplar. */
static bool load_capture(const char *path, char *out, size_t out_size)
{
    FILE *tmp = tmpfile();
    int saved;
    size_t n;
    bool ok;

    if (tmp == NULL) {
        perror("tmpfile");
        return false;
    }
    fflush(stderr);
    saved = dup(STDERR_FILENO);
    dup2(fileno(tmp), STDERR_FILENO);

    ok = config_load(path, &cfg);

    fflush(stderr);
    dup2(saved, STDERR_FILENO);
    close(saved);

    rewind(tmp);
    n = fread(out, 1, out_size - 1, tmp);
    out[n] = '\0';
    fclose(tmp);
    return ok;
}

static int buf_index(const char *name)
{
    for (int i = 0; i < cfg.buffer_count; i++)
        if (strcmp(cfg.buffers[i].name, name) == 0)
            return i;
    return -1;
}

static const Worker *thread_by_name(const char *name)
{
    for (int i = 0; i < cfg.thread_count; i++)
        if (strcmp(cfg.threads[i].name, name) == 0)
            return &cfg.threads[i];
    return NULL;
}

/* PDF Bölüm 2.a'daki örnek dosya. */
static void test_ornek(void)
{
    char err[4096];
    const Worker *w;
    int a, b;

    puts("ornek.txt (PDF'teki örnek)");
    CHECK(load_capture(CFG_DIR "ornek.txt", err, sizeof err));
    CHECK(err[0] == '\0');      /* uyarı bile olmamalı */
    CHECK(cfg.duration_s == 20);
    CHECK(cfg.buffer_count == 2);
    CHECK(cfg.thread_count == 6);
    a = buf_index("A");
    b = buf_index("B");
    CHECK(a == 0 && b == 1);
    CHECK(cfg.buffers[0].capacity == 22 && cfg.buffers[0].id == 0);
    CHECK(cfg.buffers[1].capacity == 12 && cfg.buffers[1].id == 1);

    /* İş parçacıkları ilk geçiş sırasıyla numaralanır. */
    CHECK(strcmp(cfg.threads[0].name, "P1") == 0 && cfg.threads[0].id == 0);
    CHECK(strcmp(cfg.threads[5].name, "C3") == 0 && cfg.threads[5].id == 5);

    w = thread_by_name("P1");
    CHECK(w && w->is_producer && w->out_buf == a && w->in_buf == NO_BUFFER &&
          w->period_ms == 2);
    w = thread_by_name("P3");
    CHECK(w && w->is_producer && w->out_buf == b && w->period_ms == 2);
    w = thread_by_name("C1");
    CHECK(w && !w->is_producer && w->in_buf == a && w->out_buf == NO_BUFFER &&
          w->period_ms == 2);
    w = thread_by_name("C2");
    CHECK(w && w->in_buf == b && w->period_ms == 3);
    w = thread_by_name("C3");
    CHECK(w && w->in_buf == b && w->out_buf == a && w->period_ms == 2);
    CHECK(w && w->lock_order[0] == NO_BUFFER && w->lock_order[1] == NO_BUFFER);
    CHECK(w && !atomic_load(&w->victim));
}

/* Kilit sırası satırları ve serbest satır sırası. */
static void test_kilit_sirali(void)
{
    char err[4096];
    const Worker *w;
    int a, b;

    puts("kilit_sirali.txt (P1#A,B satırları, tamponlar en sonda)");
    CHECK(load_capture(CFG_DIR "kilit_sirali.txt", err, sizeof err));
    CHECK(err[0] == '\0');
    CHECK(cfg.duration_s == 60);
    CHECK(cfg.thread_count == 4);
    a = buf_index("A");
    b = buf_index("B");
    w = thread_by_name("P1");
    CHECK(w && w->lock_order[0] == a && w->lock_order[1] == b);
    w = thread_by_name("P2");
    CHECK(w && w->lock_order[0] == b && w->lock_order[1] == a && w->out_buf == b);
    w = thread_by_name("C2");
    CHECK(w && w->in_buf == b && w->out_buf == a &&
          w->lock_order[0] == b && w->lock_order[1] == a);
}

/* Hatalı dosyalar: false dönmeli, mesaj beklenen satırı göstermeli
 * (line 0: satır numarasız, dosya geneli hata). */
static void test_hatali(const char *file, int line)
{
    char path[256], err[4096], want[300];

    snprintf(path, sizeof path, CFG_DIR "%s", file);
    printf("%s\n", file);
    CHECK(!load_capture(path, err, sizeof err));
    if (line > 0)
        snprintf(want, sizeof want, "%s:%d: yapılandırma hatası", path, line);
    else
        snprintf(want, sizeof want, "%s: yapılandırma hatası", path);
    CHECK(strstr(err, want) != NULL);
    printf("    -> %s", err[0] ? err : "(mesaj yok)\n");
}

int main(void)
{
    char err[4096];

    test_ornek();
    test_kilit_sirali();

    test_hatali("hatali_tanimsiz_tampon.txt", 4);
    test_hatali("hatali_sure_yok.txt", 5);
    test_hatali("hatali_negatif_boyut.txt", 2);
    test_hatali("hatali_sifir_boyut.txt", 2);
    test_hatali("hatali_cift_tampon.txt", 3);
    test_hatali("hatali_cift_baglanti.txt", 6);
    test_hatali("hatali_az_thread.txt", 0);
    test_hatali("hatali_bozuk_satir.txt", 4);
    test_hatali("hatali_t_yok.txt", 0);
    test_hatali("hatali_sifir_periyot.txt", 7);
    test_hatali("hatali_kilit_sirasi.txt", 7);
    test_hatali("hatali_ters_yon.txt", 5);

    puts("olmayan dosya");
    CHECK(!load_capture(CFG_DIR "boyle_bir_dosya_yok.txt", err, sizeof err));
    CHECK(strstr(err, "açılamadı") != NULL);

    if (failures == 0)
        puts("test_config: TÜM TESTLER GEÇTİ");
    else
        printf("test_config: %d denetim başarısız\n", failures);
    return failures == 0 ? 0 : 1;
}
