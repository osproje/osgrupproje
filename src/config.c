/* config.c — Yapılandırma dosyası ayrıştırıcısı.
 * Sahibi: Kişi 2.
 *
 * Desteklenen satırlar (boşluklar önemsizdir, "//" sonrası yorumdur):
 *   A[22]     A tamponu, kapasitesi 22
 *   t:20      çalışma süresi (saniye)
 *   P1>A      üretici P1, A tamponuna üretir
 *   A>C1      tüketici C1, A tamponundan tüketir
 *   B>C3>A    tüketici C3, B'den tüketir, işlediği değeri A'ya üretir
 *   P1:2      P1'in periyodu 2 ms
 *   P1#A,B    (grubun eki) P1 önce A, sonra B kilidini alır (deney 3)
 *
 * Adlandırma: tampon adı tek büyük harftir (A..Z). İş parçacığı adı P ya da
 * C ile başlar ve rakamlarla devam eder (P1, C12). P ile başlayan üretici,
 * C ile başlayan tüketicidir.
 *
 * Dosya iki kez okunur: 1. geçişte tamponlar ve süre, 2. geçişte iş
 * parçacığı satırları işlenir. Böylece satırların sırası serbesttir.
 * Hata bulununca "dosya:satır: yapılandırma hatası: ..." biçiminde
 * stderr'e yazılır ve config_load false döner.
 */
#include "common/ortak.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RAW_LINE_MAX   1024     /* ham satır için okuma tamponu */
#define CLEAN_LINE_MAX 256      /* boşlukları atılmış satır için sınır */
#define MAX_CAPACITY   1000000  /* bir tamponun en büyük boyutu */
#define MAX_PERIOD_MS  3600000  /* en uzun periyot: 1 saat */

/* Ayrıştırma sırasında tutulan yardımcı bilgiler. Satır numaraları hata
 * mesajlarında "ilk tanım: satır N" demek için saklanır; 0 "yok" demektir. */
typedef struct {
    const char *path;
    int t_line;                     /* t:N satırı */
    int buf_line[MAX_BUFFERS];      /* tamponun tanımlandığı satır */
    int first_line[MAX_THREADS];    /* iş parçacığının ilk geçtiği satır */
    int conn_line[MAX_THREADS];     /* bağlantı satırı (P1>A, A>C1, B>C3>A) */
    int period_line[MAX_THREADS];   /* periyot satırı (P1:2) */
    int lock_line[MAX_THREADS];     /* kilit sırası satırı (P1#A,B) */
} ParseState;

/* Satır numarasıyla birlikte mesaj yazar (line 0 ise numarasız).
 * Kilit: tutmaz; iş parçacıkları başlamadan çağrılır. */
static void cfg_msg(const ParseState *st, int line, const char *kind,
                    const char *fmt, ...) __attribute__((format(printf, 4, 5)));

static void cfg_msg(const ParseState *st, int line, const char *kind,
                    const char *fmt, ...)
{
    va_list ap;

    if (line > 0)
        fprintf(stderr, "%s:%d: %s: ", st->path, line, kind);
    else
        fprintf(stderr, "%s: %s: ", st->path, kind);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

#define CFG_ERR(st, line, ...)  cfg_msg((st), (line), "yapılandırma hatası", __VA_ARGS__)
#define CFG_WARN(st, line, ...) cfg_msg((st), (line), "uyarı", __VA_ARGS__)

/* Ham satırdan "//" sonrasını atar ve tüm boşlukları siler; sonucu out'a
 * yazar. Temiz satır out_size'a sığmazsa false döner. Kilit: tutmaz. */
static bool clean_line(const char *raw, char *out, size_t out_size)
{
    size_t n = 0;

    for (const char *p = raw; *p != '\0'; p++) {
        if (p[0] == '/' && p[1] == '/')
            break;
        if (isspace((unsigned char)*p))
            continue;
        if (n + 1 >= out_size)
            return false;
        out[n++] = *p;
    }
    out[n] = '\0';
    return true;
}

/* Dosyadan bir sonraki satırı okuyup temizler ve *lineno'yu artırır.
 * Dosya sonunda false döner. Okuma hatası ya da çok uzun satırda *err'i
 * true yapar, mesajı yazar ve false döner. Kilit: tutmaz. */
static bool next_line(FILE *f, char *out, size_t out_size, int *lineno,
                      const ParseState *st, bool *err)
{
    char raw[RAW_LINE_MAX];
    const char *start = raw;
    size_t len;

    if (fgets(raw, sizeof raw, f) == NULL) {
        if (ferror(f)) {
            CFG_ERR(st, *lineno + 1, "dosya okunamadı");
            *err = true;
        }
        return false;
    }
    (*lineno)++;

    len = strlen(raw);
    if (len == sizeof raw - 1 && raw[len - 1] != '\n' && !feof(f)) {
        CFG_ERR(st, *lineno, "satır çok uzun (en fazla %d karakter)",
                RAW_LINE_MAX - 2);
        *err = true;
        return false;
    }

    /* Windows'ta kaydedilmiş dosyalardaki UTF-8 BOM'u atla. */
    if (*lineno == 1 && (unsigned char)raw[0] == 0xEF &&
        (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF)
        start = raw + 3;

    if (!clean_line(start, out, out_size)) {
        CFG_ERR(st, *lineno, "satır çok uzun (boşluksuz en fazla %d karakter)",
                CLEAN_LINE_MAX - 1);
        *err = true;
        return false;
    }
    return true;
}

/* s "P1", "C12" gibi geçerli bir iş parçacığı adı mı? Kilit: tutmaz. */
static bool is_thread_name(const char *s)
{
    size_t n;

    if ((s[0] != 'P' && s[0] != 'C') || !isdigit((unsigned char)s[1]))
        return false;
    for (n = 1; s[n] != '\0'; n++)
        if (!isdigit((unsigned char)s[n]))
            return false;
    return n < NAME_LEN;
}

/* s geçerli bir tampon adı mı (tek büyük harf A..Z)? Kilit: tutmaz. */
static bool is_buffer_name(const char *s)
{
    return s[0] >= 'A' && s[0] <= 'Z' && s[1] == '\0';
}

/* s'nin tamamını işaretli onluk tamsayı olarak okur. Biçim bozuksa ya da
 * int'e sığmıyorsa false döner. Kilit: tutmaz. */
static bool parse_int(const char *s, long *out)
{
    char *end;
    long v;

    if (*s == '\0')
        return false;
    errno = 0;
    v = strtol(s, &end, 10);
    if (*end != '\0' || errno == ERANGE || v > INT_MAX || v < INT_MIN)
        return false;
    *out = v;
    return true;
}

/* Adı verilen tamponun sırasını döndürür; yoksa -1. Kilit: tutmaz. */
static int find_buffer(const Config *cfg, const char *name)
{
    for (int i = 0; i < cfg->buffer_count; i++)
        if (strcmp(cfg->buffers[i].name, name) == 0)
            return i;
    return -1;
}

/* Adı verilen iş parçacığının sırasını döndürür; yoksa -1. Kilit: tutmaz. */
static int find_thread(const Config *cfg, const char *name)
{
    for (int i = 0; i < cfg->thread_count; i++)
        if (strcmp(cfg->threads[i].name, name) == 0)
            return i;
    return -1;
}

/* İş parçacığını bulur; yoksa varsayılan değerlerle ekler. Sıra ilk geçiş
 * sırasıdır. Sınır aşılırsa hata yazar ve -1 döner. Kilit: tutmaz. */
static int get_or_add_thread(Config *cfg, ParseState *st, const char *name,
                             int line)
{
    int i = find_thread(cfg, name);
    Worker *w;

    if (i >= 0)
        return i;
    if (cfg->thread_count >= MAX_THREADS) {
        CFG_ERR(st, line, "en fazla %d iş parçacığı tanımlanabilir", MAX_THREADS);
        return -1;
    }
    i = cfg->thread_count++;
    w = &cfg->threads[i];
    w->id = i;
    snprintf(w->name, sizeof w->name, "%s", name);
    w->is_producer = (name[0] == 'P');
    w->in_buf = NO_BUFFER;
    w->out_buf = NO_BUFFER;
    w->period_ms = 0;
    w->lock_order[0] = NO_BUFFER;
    w->lock_order[1] = NO_BUFFER;
    atomic_init(&w->victim, false);
    memset(&w->stats, 0, sizeof w->stats);
    st->first_line[i] = line;
    return i;
}

/* Satırdaki bir tampon adını tampon sırasına çevirir. Ad geçersizse ya da
 * tampon tanımlı değilse hata yazar ve -1 döner. Kilit: tutmaz. */
static int resolve_buffer(const Config *cfg, const ParseState *st,
                          const char *name, int line)
{
    int b;

    if (!is_buffer_name(name)) {
        CFG_ERR(st, line, "geçersiz tampon adı '%s' (tek büyük harf olmalı: A..Z)",
                name);
        return -1;
    }
    b = find_buffer(cfg, name);
    if (b < 0)
        CFG_ERR(st, line, "tanımsız tampon '%s' (önce %s[BOYUT] satırıyla tanımlayın)",
                name, name);
    return b;
}

/* 1. geçiş: "A[22]" tampon tanımını işler. s değiştirilir. Kilit: tutmaz. */
static bool parse_buffer_def(Config *cfg, ParseState *st, char *s, int line)
{
    char *lb = strchr(s, '[');
    char *rb = strchr(lb, ']');
    const char *name = s;
    long size;
    int prev;
    Buffer *b;

    if (rb == NULL || rb[1] != '\0' || lb == s) {
        CFG_ERR(st, line, "tampon tanımı AD[BOYUT] biçiminde olmalı (örn. A[22])");
        return false;
    }
    *lb = '\0';
    *rb = '\0';

    if (!is_buffer_name(name)) {
        CFG_ERR(st, line, "geçersiz tampon adı '%s' (tek büyük harf olmalı: A..Z)",
                name);
        return false;
    }
    prev = find_buffer(cfg, name);
    if (prev >= 0) {
        CFG_ERR(st, line, "tampon '%s' iki kez tanımlandı (ilk tanım: satır %d)",
                name, st->buf_line[prev]);
        return false;
    }
    if (!parse_int(lb + 1, &size)) {
        CFG_ERR(st, line, "tampon '%s' boyutu tamsayı olmalı, '%s' verildi",
                name, lb + 1);
        return false;
    }
    if (size <= 0) {
        CFG_ERR(st, line, "tampon '%s' boyutu 0 ya da negatif olamaz (%ld verildi)",
                name, size);
        return false;
    }
    if (size > MAX_CAPACITY) {
        CFG_ERR(st, line, "tampon '%s' boyutu en fazla %d olabilir (%ld verildi)",
                name, MAX_CAPACITY, size);
        return false;
    }
    if (cfg->buffer_count >= MAX_BUFFERS) {
        CFG_ERR(st, line, "en fazla %d tampon tanımlanabilir", MAX_BUFFERS);
        return false;
    }

    b = &cfg->buffers[cfg->buffer_count];
    b->id = cfg->buffer_count;
    snprintf(b->name, sizeof b->name, "%s", name);
    b->capacity = (int)size;
    atomic_init(&b->contended, 0);
    st->buf_line[b->id] = line;
    cfg->buffer_count++;
    return true;
}

/* 1. geçiş: "t:20" çalışma süresini işler. Kilit: tutmaz. */
static bool parse_duration(Config *cfg, ParseState *st, const char *s, int line)
{
    long v;

    if (st->t_line != 0) {
        CFG_ERR(st, line, "çalışma süresi (t:) iki kez verildi (ilk: satır %d)",
                st->t_line);
        return false;
    }
    if (!parse_int(s + 2, &v)) {
        CFG_ERR(st, line, "çalışma süresi tamsayı olmalı (örn. t:60), '%s' verildi",
                s + 2);
        return false;
    }
    if (v <= 0) {
        CFG_ERR(st, line, "çalışma süresi 0 ya da negatif olamaz (%ld verildi)", v);
        return false;
    }
    cfg->duration_s = (int)v;
    st->t_line = line;
    return true;
}

/* 2. geçiş: "P1>A", "A>C1" ya da "B>C3>A" bağlantı satırını işler.
 * s değiştirilir. Kilit: tutmaz. */
static bool parse_connection(Config *cfg, ParseState *st, char *s, int line)
{
    char *tok[3];
    int n = 0, t, in = NO_BUFFER, out = NO_BUFFER;
    const char *thread;
    Worker *w;

    /* '>' işaretlerinden böl; en fazla üç parça olabilir. */
    tok[n++] = s;
    for (char *p = s; *p != '\0'; p++) {
        if (*p != '>')
            continue;
        if (n == 3) {
            CFG_ERR(st, line, "bir satırda en fazla iki '>' olabilir (örn. B>C3>A)");
            return false;
        }
        *p = '\0';
        tok[n++] = p + 1;
    }
    for (int i = 0; i < n; i++) {
        if (tok[i][0] == '\0') {
            CFG_ERR(st, line, "'>' işaretinin iki yanında da bir ad olmalı");
            return false;
        }
    }

    if (n == 2 && is_thread_name(tok[0])) {
        /* Üretici satırı: P1>A */
        thread = tok[0];
        if (thread[0] != 'P') {
            CFG_ERR(st, line, "%s bir tüketici; tüketici satırı A>%s biçiminde yazılır",
                    thread, thread);
            return false;
        }
        out = resolve_buffer(cfg, st, tok[1], line);
        if (out < 0)
            return false;
    } else if (n == 2 && is_thread_name(tok[1])) {
        /* Tüketici satırı: A>C1 */
        thread = tok[1];
        if (thread[0] != 'C') {
            CFG_ERR(st, line, "%s bir üretici; üretici satırı %s>A biçiminde yazılır",
                    thread, thread);
            return false;
        }
        in = resolve_buffer(cfg, st, tok[0], line);
        if (in < 0)
            return false;
    } else if (n == 3 && is_thread_name(tok[1])) {
        /* Tüketen ve yeniden üreten tüketici: B>C3>A */
        thread = tok[1];
        if (thread[0] != 'C') {
            CFG_ERR(st, line, "%s bir üretici; tüketip üreten iş parçacığı C ile başlamalı",
                    thread);
            return false;
        }
        in = resolve_buffer(cfg, st, tok[0], line);
        if (in < 0)
            return false;
        out = resolve_buffer(cfg, st, tok[2], line);
        if (out < 0)
            return false;
    } else {
        CFG_ERR(st, line, "bağlantı satırında geçerli bir iş parçacığı adı yok "
                "(P1>A, A>C1 ya da B>C3>A biçiminde olmalı)");
        return false;
    }

    t = get_or_add_thread(cfg, st, thread, line);
    if (t < 0)
        return false;
    if (st->conn_line[t] != 0) {
        CFG_ERR(st, line, "%s için bağlantı iki kez verildi (ilk: satır %d)",
                thread, st->conn_line[t]);
        return false;
    }
    w = &cfg->threads[t];
    w->in_buf = in;
    w->out_buf = out;
    st->conn_line[t] = line;
    return true;
}

/* 2. geçiş: "P1:2" periyot satırını işler. s değiştirilir. Kilit: tutmaz. */
static bool parse_period(Config *cfg, ParseState *st, char *s, int line)
{
    char *colon = strchr(s, ':');
    long v;
    int t;

    *colon = '\0';
    if (!is_thread_name(s)) {
        CFG_ERR(st, line, "geçersiz iş parçacığı adı '%s' (P1, C2 gibi olmalı)", s);
        return false;
    }
    if (!parse_int(colon + 1, &v)) {
        CFG_ERR(st, line, "%s periyodu tamsayı (ms) olmalı, '%s' verildi",
                s, colon + 1);
        return false;
    }
    if (v <= 0) {
        CFG_ERR(st, line, "%s periyodu 0 ya da negatif olamaz (%ld verildi)", s, v);
        return false;
    }
    if (v > MAX_PERIOD_MS) {
        CFG_ERR(st, line, "%s periyodu en fazla %d ms olabilir", s, MAX_PERIOD_MS);
        return false;
    }
    t = get_or_add_thread(cfg, st, s, line);
    if (t < 0)
        return false;
    if (st->period_line[t] != 0) {
        CFG_ERR(st, line, "%s periyodu iki kez verildi (ilk: satır %d)",
                s, st->period_line[t]);
        return false;
    }
    cfg->threads[t].period_ms = (int)v;
    st->period_line[t] = line;
    return true;
}

/* 2. geçiş: "P1#A,B" kilit sırası satırını işler (grubun eki, deney 3).
 * s değiştirilir. Kilit: tutmaz. */
static bool parse_lock_order(Config *cfg, ParseState *st, char *s, int line)
{
    char *hash = strchr(s, '#');
    char *comma;
    int first, second, t;

    *hash = '\0';
    if (!is_thread_name(s)) {
        CFG_ERR(st, line, "geçersiz iş parçacığı adı '%s' (P1, C2 gibi olmalı)", s);
        return false;
    }
    comma = strchr(hash + 1, ',');
    if (comma == NULL || strchr(comma + 1, ',') != NULL) {
        CFG_ERR(st, line, "kilit sırası %s#A,B biçiminde iki tampon içermeli", s);
        return false;
    }
    *comma = '\0';
    first = resolve_buffer(cfg, st, hash + 1, line);
    if (first < 0)
        return false;
    second = resolve_buffer(cfg, st, comma + 1, line);
    if (second < 0)
        return false;
    if (first == second) {
        CFG_ERR(st, line, "%s kilit sırasında iki farklı tampon olmalı", s);
        return false;
    }
    t = get_or_add_thread(cfg, st, s, line);
    if (t < 0)
        return false;
    if (st->lock_line[t] != 0) {
        CFG_ERR(st, line, "%s kilit sırası iki kez verildi (ilk: satır %d)",
                s, st->lock_line[t]);
        return false;
    }
    cfg->threads[t].lock_order[0] = first;
    cfg->threads[t].lock_order[1] = second;
    st->lock_line[t] = line;
    return true;
}

/* 1. geçişte bir satırı işler: yalnızca tampon tanımları ve süre.
 * Kilit: tutmaz. */
static bool pass1_line(Config *cfg, ParseState *st, char *s, int line)
{
    if (strchr(s, '[') != NULL)
        return parse_buffer_def(cfg, st, s, line);
    if (s[0] == 't' && s[1] == ':')
        return parse_duration(cfg, st, s, line);
    return true;    /* diğer satırlar 2. geçişte işlenir */
}

/* 2. geçişte bir satırı işler: bağlantı, periyot ve kilit sırası.
 * Kilit: tutmaz. */
static bool pass2_line(Config *cfg, ParseState *st, char *s, int line)
{
    if (strchr(s, '[') != NULL || (s[0] == 't' && s[1] == ':'))
        return true;    /* 1. geçişte işlendi */
    if (strchr(s, '#') != NULL)
        return parse_lock_order(cfg, st, s, line);
    if (strchr(s, '>') != NULL)
        return parse_connection(cfg, st, s, line);
    if (strchr(s, ':') != NULL)
        return parse_period(cfg, st, s, line);
    CFG_ERR(st, line, "anlaşılamayan satır: '%s'", s);
    return false;
}

/* Dosyayı baştan sona okuyup her boş olmayan satır için handler'ı çağırır.
 * Kilit: tutmaz. */
static bool run_pass(FILE *f, Config *cfg, ParseState *st,
                     bool (*handler)(Config *, ParseState *, char *, int))
{
    char line[CLEAN_LINE_MAX];
    int lineno = 0;
    bool err = false;

    rewind(f);
    while (next_line(f, line, sizeof line, &lineno, st, &err)) {
        if (line[0] == '\0')
            continue;   /* boş ya da yalnızca yorum içeren satır */
        if (!handler(cfg, st, line, lineno))
            return false;
    }
    return !err;
}

/* b tamponu w iş parçacığının kilit sırasında var mı? Kilit: tutmaz. */
static bool in_lock_order(const Worker *w, int b)
{
    return b == w->lock_order[0] || b == w->lock_order[1];
}

/* Bütün satırlar okunduktan sonra eksikleri ve tutarsızlıkları denetler.
 * Hata varsa false döner. Kullanılmayan tamponlar için uyarı yazar.
 * Kilit: tutmaz. */
static bool validate(Config *cfg, ParseState *st)
{
    bool has_writer[MAX_BUFFERS] = { false };
    bool has_reader[MAX_BUFFERS] = { false };

    if (st->t_line == 0) {
        CFG_ERR(st, 0, "çalışma süresi verilmemiş (örn. t:60)");
        return false;
    }

    for (int i = 0; i < cfg->thread_count; i++) {
        Worker *w = &cfg->threads[i];

        if (st->conn_line[i] == 0) {
            CFG_ERR(st, st->first_line[i],
                    "%s için bağlantı satırı yok (%s gibi)", w->name,
                    w->is_producer ? "P1>A" : "A>C1");
            return false;
        }
        if (st->period_line[i] == 0) {
            CFG_ERR(st, st->conn_line[i],
                    "%s için süre verilmemiş (%s:10 gibi bir satır ekleyin)",
                    w->name, w->name);
            return false;
        }
        if (w->lock_order[0] != NO_BUFFER) {
            bool ok = w->is_producer
                ? in_lock_order(w, w->out_buf)
                : in_lock_order(w, w->in_buf) &&
                  (w->out_buf == NO_BUFFER || in_lock_order(w, w->out_buf));
            if (!ok) {
                CFG_ERR(st, st->lock_line[i],
                        "%s kilit sırası, kullandığı tamponların hepsini içermeli",
                        w->name);
                return false;
            }
        }
        if (w->in_buf != NO_BUFFER)
            has_reader[w->in_buf] = true;
        if (w->out_buf != NO_BUFFER)
            has_writer[w->out_buf] = true;
    }

    if (cfg->thread_count < 3) {
        CFG_ERR(st, 0, "en az 3 iş parçacığı tanımlanmalı (%d tanımlı)",
                cfg->thread_count);
        return false;
    }

    /* Uyarılar: program yine de çalışır. */
    for (int b = 0; b < cfg->buffer_count; b++) {
        const char *name = cfg->buffers[b].name;

        if (!has_writer[b] && !has_reader[b])
            CFG_WARN(st, st->buf_line[b], "tampon %s hiç kullanılmıyor", name);
        else if (!has_writer[b])
            CFG_WARN(st, st->buf_line[b],
                     "tampon %s'ye yazan yok; tüketicileri hep bekleyecek", name);
        else if (!has_reader[b])
            CFG_WARN(st, st->buf_line[b],
                     "tampon %s'den okuyan yok; dolunca üreticileri bekleyecek", name);
    }
    return true;
}

/* path dosyasını okuyup cfg'yi doldurur. Tamponların yalnızca id, name ve
 * capacity alanları doldurulur; gerisini buffer_init kurar. Hatalı satırın
 * numarasını stderr'e yazar ve false döner (cfg o durumda kullanılmamalı).
 * Kilit: tutmaz; iş parçacıkları başlamadan çağrılır. */
bool config_load(const char *path, Config *cfg)
{
    ParseState st;
    FILE *f;
    bool ok;

    if (path == NULL || cfg == NULL)
        return false;

    memset(&st, 0, sizeof st);
    st.path = path;
    memset(cfg, 0, sizeof *cfg);

    f = fopen(path, "r");
    if (f == NULL) {
        fprintf(stderr, "%s: yapılandırma dosyası açılamadı: %s\n",
                path, strerror(errno));
        return false;
    }

    ok = run_pass(f, cfg, &st, pass1_line) &&
         run_pass(f, cfg, &st, pass2_line) &&
         validate(cfg, &st);

    if (fclose(f) != 0 && ok) {
        fprintf(stderr, "%s: dosya kapatılamadı: %s\n", path, strerror(errno));
        ok = false;
    }
    return ok;
}
