/* logger.c — Olay günlüğü (dosyaya ve isteğe bağlı olarak terminale).
 * Sahibi: Kişi 2.
 *
 * Satır biçimi:  [saniye.ms] KİM mesaj
 *   örn.         [3.042] P1 üretti 100017 -> A
 * Zaman, log_open çağrısından bu yana geçen süredir (monoton saat).
 *
 * Günlüğün KENDİ kilidi (s_lock) vardır; tampon kilitlerinden tamamen
 * bağımsızdır ve sync_lock KULLANMAZ. Bu yüzden kilitlenme tespitinin
 * grafiğinde görünmez ve tampon kilidi tutulurken de güvenle çağrılabilir.
 * Saniyede binlerce satır gelebileceği için dosya büyük bir tamponla
 * yazılır ve her satırda fflush yapılmaz; log_close hepsini diske boşaltır.
 */
#include "common/ortak.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#define LOG_MSG_MAX   512           /* tek bir mesajın en uzun hâli */
#define LOG_FILE_BUF  (1 << 20)     /* dosya için 1 MB yazma tamponu */

/* Günlük durumu: hepsi s_lock altında okunur ve yazılır. */
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static FILE *s_file      = NULL;    /* açık günlük dosyası (yoksa NULL) */
static char *s_file_buf  = NULL;    /* setvbuf için ayrılan tampon */
static bool  s_echo      = false;   /* terminale de yazılsın mı */
static bool  s_started   = false;   /* başlangıç zamanı alındı mı */
static long long s_start_ns = 0;    /* zaman damgalarının sıfır noktası */

/* Günlük kilidini bırakır. Bırakılamaması programlama hatasıdır: mesaj
 * yazılır ve program durdurulur. Kilit: s_lock tutulurken çağrılır,
 * dönüşte bırakılmıştır. */
static void unlock_or_die(void)
{
    int rc = pthread_mutex_unlock(&s_lock);
    if (rc != 0) {
        fprintf(stderr, "log: kilit bırakılamadı: %s\n", strerror(rc));
        abort();
    }
}

/* Monoton saatten nanosaniye döndürür. utils.c'ye bağımlı olmamak için
 * günlük kendi saatini okur. Kilit: tutmaz. */
static long long mono_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

/* path içindeki klasörleri (örn. "logs/deney1.log" için "logs") yoksa
 * oluşturur; "mkdir -p" gibi. Hata olursa fopen zaten bildirecektir.
 * Kilit: s_lock tutulurken çağrılır. */
static void make_parent_dirs(const char *path)
{
    char tmp[512];
    size_t len = strlen(path);

    if (len >= sizeof tmp)
        return;
    memcpy(tmp, path, len + 1);
    for (char *p = tmp + 1; *p != '\0'; p++) {
        if (*p != '/')
            continue;
        *p = '\0';
        if (mkdir(tmp, 0755) != 0 && errno != EEXIST)
            return;
        *p = '/';
    }
}

/* Açık dosyayı boşaltıp kapatır ve tamponunu serbest bırakır.
 * Kilit: s_lock tutulurken çağrılır. */
static void close_file_locked(void)
{
    if (s_file != NULL) {
        if (fclose(s_file) != 0)
            fprintf(stderr, "log: günlük dosyası kapatılamadı: %s\n",
                    strerror(errno));
        s_file = NULL;
    }
    free(s_file_buf);
    s_file_buf = NULL;
}

/* Günlüğü açar. path NULL ise yalnızca terminale yazılır. echo true ise
 * her satır stdout'a da yazılır. Zaman damgalarının sıfır noktası bu
 * çağrının anıdır. Daha önce açılmış bir dosya varsa önce o kapatılır.
 * Başarısızlıkta stderr'e yazar ve false döner.
 * Kilit: s_lock'u kısa süre alır; iş parçacıkları başlamadan çağrılır. */
bool log_open(const char *path, bool echo)
{
    bool ok = true;

    if (pthread_mutex_lock(&s_lock) != 0)
        return false;

    close_file_locked();
    s_echo = echo;
    s_start_ns = mono_ns();
    s_started = true;

    if (path != NULL) {
        FILE *f;

        make_parent_dirs(path);
        f = fopen(path, "w");
        if (f == NULL) {
            fprintf(stderr, "log: '%s' açılamadı: %s\n", path, strerror(errno));
            ok = false;
        } else {
            /* Büyük tampon: her satırda diske yazmamak için. Bellek
             * ayrılamazsa stdio'nun kendi tamponuyla devam edilir. */
            s_file_buf = malloc(LOG_FILE_BUF);
            if (s_file_buf != NULL)
                setvbuf(f, s_file_buf, _IOFBF, LOG_FILE_BUF);
            else
                fprintf(stderr, "log: yazma tamponu ayrılamadı, varsayılan kullanılıyor\n");
            s_file = f;
        }
    }

    unlock_or_die();
    return ok;
}

/* who adına printf biçimli bir satır yazar: "[s.ms] who mesaj".
 * Dosya açıksa dosyaya, echo açıksa stdout'a yazar. Günlük hiç açılmamışsa
 * ya da kapatılmışsa satır kaybolmasın diye stderr'e yazar.
 * Mesaj LOG_MSG_MAX'tan uzunsa sonu "..." ile kesilir.
 * Kilit: yalnızca günlüğün kendi kilidi s_lock (tampon kilidi ALMAZ);
 * her iş parçacığından aynı anda çağrılabilir. */
void log_event(const char *who, const char *fmt, ...)
{
    char msg[LOG_MSG_MAX];
    va_list ap;
    int n;
    long long elapsed;
    long sec, ms;

    /* Biçimlendirme kilit dışında yapılır; kilit yalnızca yazma için. */
    va_start(ap, fmt);
    n = vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    if ((size_t)n >= sizeof msg)
        memcpy(msg + sizeof msg - 4, "...", 4);
    if (who == NULL)
        who = "-";

    if (pthread_mutex_lock(&s_lock) != 0)
        return;

    /* Zaman kilit içinde alınır; böylece dosyadaki satırlar zamana göre
     * sıralı kalır. */
    if (!s_started) {
        s_start_ns = mono_ns();
        s_started = true;
    }
    elapsed = mono_ns() - s_start_ns;
    sec = (long)(elapsed / 1000000000LL);
    ms  = (long)((elapsed / 1000000LL) % 1000);

    if (s_file != NULL)
        fprintf(s_file, "[%ld.%03ld] %s %s\n", sec, ms, who, msg);
    if (s_echo)
        fprintf(stdout, "[%ld.%03ld] %s %s\n", sec, ms, who, msg);
    else if (s_file == NULL)
        fprintf(stderr, "[%ld.%03ld] %s %s\n", sec, ms, who, msg);

    unlock_or_die();
}

/* Günlüğü kapatır: dosya tamponunu diske boşaltır ve dosyayı kapatır.
 * Birden fazla kez çağrılması zararsızdır.
 * Kilit: s_lock'u kısa süre alır; join'den sonra çağrılır. */
void log_close(void)
{
    if (pthread_mutex_lock(&s_lock) != 0)
        return;
    close_file_locked();
    fflush(stdout);
    s_echo = false;
    unlock_or_die();
}
