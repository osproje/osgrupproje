#!/usr/bin/env bash
# deneyleri_calistir.sh — configs/deney1..5.txt'i sirayla ./proje ile
# calistirir, tam ciktiyi sonuclar/tam/ altina (yerel inceleme icin,
# repoya eklenmez), ilk 40 satir + performans tablosundan olusan kisa
# ozeti sonuclar/deneyN_ozet.txt olarak (repoya eklenebilir) kaydeder.
# Sahibi: İlhan Yiğit Şenel.
set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$REPO_ROOT"

BIN="./proje"
CONFIG_DIR="configs"
OUT_DIR="sonuclar"
FULL_LOG_DIR="$OUT_DIR/tam"   # yalnizca yerel inceleme icindir, commit'lenmez
TIMEOUT_S=90                  # her deney t:60 kullanir; guvenlik payi

mkdir -p "$OUT_DIR" "$FULL_LOG_DIR"

if [ ! -x "$BIN" ]; then
    echo "proje derlenmemis, 'make' calistiriliyor..."
    make
fi

if [ ! -x "$BIN" ]; then
    echo "HATA: $BIN olusturulamadi, once derleme hatasini giderin." >&2
    exit 1
fi

basarisiz=0

for i in 1 2 3 4 5; do
    cfg="$CONFIG_DIR/deney${i}.txt"
    if [ ! -f "$cfg" ]; then
        echo "UYARI: $cfg bulunamadi, deney $i atlaniyor." >&2
        basarisiz=1
        continue
    fi

    echo "=== Deney $i calisiyor ($cfg, en fazla ${TIMEOUT_S} sn) ==="
    full_log="$FULL_LOG_DIR/deney${i}_tam.log"
    ozet="$OUT_DIR/deney${i}_ozet.txt"

    if timeout "$TIMEOUT_S" "$BIN" "$cfg" > "$full_log" 2>&1; then
        echo "  bitti -> $full_log"
    else
        rc=$?
        echo "  UYARI: deney $i cikis kodu $rc ile bitti (zaman asimi ya da hata olabilir)" >&2
        basarisiz=1
    fi

    {
        echo "# Deney $i -- $cfg"
        echo
        echo "## Ciktinin basi (ilk 40 satir)"
        head -n 40 "$full_log" 2>/dev/null
        echo
        echo "## Performans raporu"
        awk '/PERFORMANS RAPORU/,/^===+$/' "$full_log" 2>/dev/null
    } > "$ozet"

    echo "  ozet -> $ozet"
done

echo
if [ "$basarisiz" -eq 0 ]; then
    echo "Tum deneyler tamamlandi. Kisa ozetler icin sonuclar/deneyN_ozet.txt dosyalarina bakin."
else
    echo "Bazi deneylerde sorun olustu, yukaridaki uyarilara bakin."
fi

exit "$basarisiz"
