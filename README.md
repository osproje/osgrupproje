# osgrupproje — Üretici-Tüketici, Senkronizasyon ve Kilitlenme Tespiti

Sakarya Üniversitesi Bilgisayar Mühendisliği, 2026-2027 Güz İşletim Sistemleri
dönem projesi. Üretici ve tüketici iş parçacıkları paylaşılan sınırlı tamponlar
üzerinde eşzamanlı çalışır. Tampon kilitleri mutex ve koşul değişkenleriyle
korunur. Bir izleyici iş parçacığı kilitlenmeleri (deadlock) tespit edip
kullanıcıya gösterir.

## Gereksinimler

Linux (Windows'ta WSL / Ubuntu), `gcc`, `make`, POSIX thread kütüphanesi:

```sh
sudo apt install build-essential
```

## Derleme

```sh
make          # ./proje
make tsan     # ./proje_tsan  (ThreadSanitizer: veri yarışı denetimi)
make asan     # ./proje_asan  (AddressSanitizer + UBSan: bellek hataları)
make clean    # derleme çıktılarını siler
```

Proje `-std=c11 -D_GNU_SOURCE -Wall -Wextra -pthread` bayraklarıyla uyarısız
derlenir.

## Çalıştırma

```sh
./proje configs/deney1.txt        # olaylar terminale de yazılır
./proje configs/deney1.txt -q     # sessiz: olaylar yalnızca log dosyasına
```

Program yapılandırmadaki `t` süresi (saniye) dolunca iş parçacıklarını durdurur,
hepsinin bitmesini bekler, performans özetini yazar ve her tampon için
`eklenen = alınan + kalan` tutarlılık denetimini yapar.

## Yapılandırma dosyası

Her satır bir tanımdır. Boşluklar önemsizdir; `//` sonrası yorumdur; boş
satırlar atlanır. Satırların sırası serbesttir (dosya iki geçişte okunur).

| Satır     | Anlamı                                                         |
|-----------|----------------------------------------------------------------|
| `A[22]`   | `A` adlı tampon, kapasitesi 22                                 |
| `t:60`    | çalışma süresi 60 saniye                                       |
| `P1>A`    | üretici `P1`, `A` tamponuna üretir                             |
| `A>C1`    | tüketici `C1`, `A` tamponundan tüketir                         |
| `B>C3>A`  | tüketici `C3`, `B`'den tüketir, işlediği değeri `A`'ya üretir |
| `P1:2`    | `P1`'in periyodu 2 ms (üretici aralığı / tüketici işlem süresi) |
| `P1#A,B`  | **grubun eki:** `P1` her işlemde önce `A`, sonra `B` kilidini alır |

Kurallar:

- Tampon adı tek büyük harftir (`A`..`Z`, en fazla 26 tampon).
- İş parçacığı adı `P` (üretici) ya da `C` (tüketici) ile başlar, rakamla devam
  eder (`P1`, `C12`; en fazla 64 iş parçacığı).
- Her iş parçacığının bir bağlantı satırı ve bir periyot satırı olmalıdır.
- En az 3 iş parçacığı tanımlanmalıdır.
- `#` satırı yalnızca kilitlenme deneyi (deney 3) içindir. PDF'teki biçimde kilit
  sırasını yazmanın yolu olmadığı için eklenmiştir. Bu satırı olan iş parçacığı
  iki kilitli kipte çalışır: iki kilidi verilen sırayla alır, aralarında 0-2 ms
  bekler, işlemini yapar ve iki kilidi bırakır. Zıt sırada (`A,B` ve `B,A`)
  kilit alan iş parçacıkları kilitlenme oluşturur. Kilit sırası, iş parçacığının
  kullandığı tamponların hepsini içermelidir.

Örnek (ödev belgesindeki):

```text
A[22]
B[12]
t:20
P1>A
P2>A
P3>B
A>C1
B>C2
B>C3>A
P1:2
P2:3
P3:2
C1:2
C2:3
C3:2
```

Hatalı bir dosyada program çökmez; hatanın satır numarasını yazar ve çıkar:

```text
configs/x.txt:4: yapılandırma hatası: tanımsız tampon 'D' (önce D[BOYUT] satırıyla tanımlayın)
```

Denetlenen hatalar: tanımsız tampon, süresi verilmemiş iş parçacığı, 0 ya da
negatif boyut/periyot/süre, aynı tamponun, bağlantının ya da periyodun iki kez
tanımlanması, 3'ten az iş parçacığı, anlaşılamayan satır, ters yönde yazılmış
bağlantı (`C1>A`), eksik `t:` satırı. Hiç okunmayan ya da yazılmayan tampon için
uyarı verilir.

## Log biçimi

```text
[3.042] P1 üretti 100017 -> A
[3.043] C1 tüketti 100017 <- A
[3.104] C2 kilitlenme kurbanı seçildi (A kilidini bekliyordu); kilitlerini bıraktı, yeniden deneyecek
```

Köşeli parantezdeki değer programın başlangıcından beri geçen süredir
(saniye.milisaniye). Üreticinin ürettiği değer
`(iş parçacığı sırası + 1) * 100000 + n` biçimindedir (P1: 100000, 100001, ...); böylece bir öğenin hangi üreticiden geldiği okunabilir. Tüketip
yeniden üreten iş parçacığı değeri bir artırarak aktarır. Günlük kendi
mutex'ini kullanır; tampon kilitlerinden bağımsızdır.

## Deneyler

```sh
./deneyleri_calistir.sh   # 5 deneyi sırayla çalıştırır (her biri 60 sn, toplam ~5 dk)
```

Çıktılar `sonuclar/` altına yazılır: her deney için `deneyN_ozet.txt` (terminal
çıktısının başı, kilitlenme bildirimleri, performans raporu, tampon tutarlılığı)
ve bütün deneylerin metrikleri için `ozet.csv`. Tam çıktılar
`sonuclar/tam/` altındadır ve repoya eklenmez.

## Dizin yapısı

```text
Makefile
README.md
src/
  common/ortak.h   modüller arası ortak sözleşme (tipler ve fonksiyonlar)
  common/utils.c   zaman ölçümü ve uyuma
  sync.c           kilit alma/bırakma, koşul bekleme
  buffer.c         sınırlı dairesel tampon
  main.c           giriş noktası
  config.c         yapılandırma ayrıştırıcısı
  logger.c         olay günlüğü
  producer.c       üretici iş parçacığı
  consumer.c       tüketici iş parçacığı
  iki_kilit.c/.h   iki kilitli kip (deney 3), üretici ve tüketici ortak
  deadlock.c       kilitlenme tespiti
  metrics.c        performans ölçümü
configs/           deney yapılandırmaları
deneyleri_calistir.sh   deneyleri çalıştıran betik
sonuclar/          deney çıktıları
tests/             çekirdek, izleyici, metrik ve uçtan uca testler
tests/girdi/       girdi modüllerinin (config, logger, üretici/tüketici) testleri
docs/              ödev belgesi ve rapor
```

## Testler

```sh
make test        # bütün testler (normal derleme)
make test-tsan   # aynı testler ThreadSanitizer ile
make test-asan   # aynı testler AddressSanitizer + UBSan ile
```

`make test` sırayla çekirdek testini (`tests/test_buffer.c`), kilitlenme
izleyicisi ve metrik testlerini (`tests/test_deadlock.c`, `tests/test_metrics.c`),
girdi modüllerinin testlerini (`tests/girdi/calistir.sh`), main.c'nin akışını
(sahte modüllerle) ve iki uçtan uca testi çalıştırır: tampon kilitlenmesi
(`tests/test_tampon_kilitlenme.sh`) ve periyotlar çalışma süresinden uzunken
programın süre dolunca kapanması (`tests/test_sure_sonu.sh`). Bütün çıktılar `build/` altına
yazılır. Girdi modüllerinin testleri tek başına da çalıştırılabilir:

```sh
tests/girdi/calistir.sh          # normal derleme
tests/girdi/calistir.sh tsan     # ThreadSanitizer ile
tests/girdi/calistir.sh asan     # AddressSanitizer + UBSan ile
```

- `test_config`: ödev belgesindeki örnek, kilit sıralı bir dosya ve 12 hatalı
  dosya; hatalı dosyalarda doğru satır numarası denetlenir.
- `test_logger`: 8 iş parçacığı aynı anda 160 000 satır yazar; satırların
  bütünlüğü, sırası ve zaman damgaları denetlenir.
- `test_isci`: üretici ve tüketiciler gerçek iş parçacıklarıyla çalışır.
  Gerçek çekirdek yerine `tests/girdi/sahte_cekirdek.c` kullanılır.
  Normal kip, zıt sıralı iki kilit (deney 3 benzeri) ve döngüsel bağımlılık
  (deney 5 benzeri) senaryolarında hiçbir öğenin kaybolmadığı ve programın
  takılmadan durduğu denetlenir.
