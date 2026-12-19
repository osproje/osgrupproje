/* deadlock_test.h — Sahibi: İlhan Yiğit Şenel.
 * ortak.h sözleşmesinin bir parçası DEĞİLDİR; yalnızca tests/test_deadlock.c
 * deadlock.c'nin iç tarama mantığını gerçek izleyici iş parçacığını
 * başlatmadan (test, 200 ms'lik gerçek zamanlamayı beklemeden) elle
 * sınayabilsin diye vardır. */
#ifndef DEADLOCK_TEST_H
#define DEADLOCK_TEST_H

/* Tek bir tarama çalıştırır: anlık görüntü alır, canlı kümesini hesaplar,
 * ölü küme bulursa 20 ms sonra yeniden tarar ve kararlıysa raporlar. */
void dl_test_scan_once(void);

#endif
