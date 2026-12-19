/* logger.c — Olay günlüğü (dosyaya ve isteğe bağlı terminale).
 * Sahibi: Kişi 2. İskelet Kişi 1 tarafından oluşturuldu; gövdeler boş. */
#include "common/ortak.h"

/* Günlük dosyasını açar; echo true ise terminale de yazılır.
 * Kilit: tutmaz; iş parçacıkları başlamadan çağrılır. TODO (Kişi 2). */
bool log_open(const char *path, bool echo)
{
    (void)path;
    (void)echo;
    return false;
}

/* who adına printf biçimli bir satır yazar.
 * Kilit: günlüğün kendi iç kilidi (henüz yok). TODO (Kişi 2). */
void log_event(const char *who, const char *fmt, ...)
{
    (void)who;
    (void)fmt;
}

/* Günlük dosyasını kapatır. Kilit: tutmaz; join'den sonra çağrılır.
 * TODO (Kişi 2). */
void log_close(void)
{
}
