# Proje kuralları
- C11, gcc, pthread, Linux. Derleme: -std=c11 -D_GNU_SOURCE -Wall -Wextra -pthread, uyarısız.
- src/common/ortak.h sözleşmedir. DEĞİŞTİRME. Eksik görürsen dur ve bana söyle.
- Dosya sahipliği:
  Kişi 1: sync.c buffer.c main.c common/utils.c common/utils.h Makefile
  Kişi 2: config.c logger.c producer.c consumer.c README.md
  Kişi 3: deadlock.c metrics.c configs/ deneyleri_calistir.sh
  Bana ait olmayan dosyayı değiştirme. Hata görürsen düzeltme, raporla.
  (Tek istisna: Kişi 1, Adım A'da bütün .c dosyalarının boş gövdeli hâlini oluşturur.)
- Tampon kilitleri yalnızca sync_lock / sync_unlock / sync_wait ile alınır ve bırakılır.
- sync_wait her zaman while döngüsünde çağrılır (sahte uyanma).
- Her malloc, fopen ve pthread_* dönüş değeri kontrol edilir.
- Yorumlar Türkçe: her fonksiyonun üstünde ne yaptığı ve hangi kilidi tuttuğu yazar.
- Her adımda derle ve çalıştır. Küçük, Türkçe mesajlı commit'ler at.
