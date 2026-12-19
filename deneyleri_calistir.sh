#!/usr/bin/env bash
# deneyleri_calistir.sh — configs/deney1..5.txt'yi sırayla ./proje ile
# çalıştırır, tam çıktıyı sonuclar/tam/ altına (yerel inceleme için,
# repoya eklenmez), ilk 40 satır, izleyicinin ilk kilitlenme bildirimleri,
# performans tablosu ve tampon tutarlılığından oluşan kısa özeti
# sonuclar/deneyN_ozet.txt olarak (repoya eklenebilir) kaydeder.
# Her deney temiz başlar: o deneyin önceki logs/deneyN.log, logs/deneyN.csv,
# tam çıktısı ve özeti çalıştırmadan önce silinir (metrics.c CSV'ye ekleme
# kipinde yazdığı için silinmezse eski koşuların satırları birikirdi).
set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$REPO_ROOT"

BIN="./proje"
CONFIG_DIR="configs"
OUT_DIR="sonuclar"
FULL_LOG_DIR="$OUT_DIR/tam"   # yalnızca yerel inceleme içindir, commit'lenmez
TIMEOUT_S=90                  # her deney t:60 kullanır; güvenlik payı

mkdir -p "$OUT_DIR" "$FULL_LOG_DIR"

if [ ! -x "$BIN" ]; then
    echo "proje derlenmemiş, 'make' çalıştırılıyor..."
    make
fi

if [ ! -x "$BIN" ]; then
    echo "HATA: $BIN oluşturulamadı, önce derleme hatasını giderin." >&2
    exit 1
fi

basarisiz=0

for i in 1 2 3 4 5; do
    cfg="$CONFIG_DIR/deney${i}.txt"
    if [ ! -f "$cfg" ]; then
        echo "UYARI: $cfg bulunamadı, deney $i atlanıyor." >&2
        basarisiz=1
        continue
    fi

    full_log="$FULL_LOG_DIR/deney${i}_tam.log"
    ozet="$OUT_DIR/deney${i}_ozet.txt"
    # Temiz başlangıç: eski koşunun çıktılarının üstüne eklenmesin.
    rm -f "logs/deney${i}.log" "logs/deney${i}.csv" "$full_log" "$ozet"

    echo "=== Deney $i çalışıyor ($cfg, en fazla ${TIMEOUT_S} sn) ==="

    if timeout "$TIMEOUT_S" "$BIN" "$cfg" > "$full_log" 2>&1; then
        echo "  bitti -> $full_log"
    else
        rc=$?
        echo "  UYARI: deney $i çıkış kodu $rc ile bitti (zaman aşımı ya da hata olabilir)" >&2
        basarisiz=1
    fi

    {
        echo "# Deney $i -- $cfg"
        echo
        echo "## Çıktının başı (ilk 40 satır)"
        head -n 40 "$full_log" 2>/dev/null
        echo
        echo "## Kilitlenme izleyicisi (ilk 25 satır)"
        if grep -q "İZLEYİCİ" "$full_log" 2>/dev/null; then
            grep "İZLEYİCİ" "$full_log" | head -n 25
        else
            echo "(izleyici hiçbir kilitlenme bildirmedi)"
        fi
        echo
        echo "## Performans raporu"
        awk '/PERFORMANS RAPORU/,/^===+$/' "$full_log" 2>/dev/null
        echo
        echo "## Tampon tutarlılığı"
        grep -E "^  [A-Z] +put=" "$full_log" 2>/dev/null
    } > "$ozet"

    echo "  özet -> $ozet"
done

# Bütün deneylerin CSV satırlarını tek tabloda topla (rapordaki tablo için).
{
    echo "deney,$(head -n 1 logs/deney1.csv 2>/dev/null)"
    for i in 1 2 3 4 5; do
        [ -f "logs/deney${i}.csv" ] && echo "deney$i,$(tail -n 1 "logs/deney${i}.csv")"
    done
} > "$OUT_DIR/ozet.csv"
echo "tablo -> $OUT_DIR/ozet.csv"

echo
if [ "$basarisiz" -eq 0 ]; then
    echo "Tüm deneyler tamamlandı. Kısa özetler için sonuclar/deneyN_ozet.txt dosyalarına bakın."
else
    echo "Bazı deneylerde sorun oluştu, yukarıdaki uyarılara bakın."
fi

exit "$basarisiz"
