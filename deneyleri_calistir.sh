#!/usr/bin/env bash
# deneyleri_calistir.sh — configs/deney1..5.txt'yi sırayla ./proje ile
# çalıştırır, tam çıktıyı sonuclar/tam/ altına (yerel inceleme için,
# repoya eklenmez), ilk 40 satır + performans tablosundan oluşan kısa
# özeti sonuclar/deneyN_ozet.txt olarak (repoya eklenebilir) kaydeder.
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
        echo "## Performans raporu"
        awk '/PERFORMANS RAPORU/,/^===+$/' "$full_log" 2>/dev/null
    } > "$ozet"

    echo "  özet -> $ozet"
done

echo
if [ "$basarisiz" -eq 0 ]; then
    echo "Tüm deneyler tamamlandı. Kısa özetler için sonuclar/deneyN_ozet.txt dosyalarına bakın."
else
    echo "Bazı deneylerde sorun oluştu, yukarıdaki uyarılara bakın."
fi

exit "$basarisiz"
