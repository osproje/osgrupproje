#!/usr/bin/env bash
# test_sure_sonu.sh — iş parçacığı periyotları çalışma süresinden uzunken
# (tests/configs/uzun_periyot.txt) programın süre dolunca kapandığını sınar.
# Kullanım (repo kökünden): tests/test_sure_sonu.sh [ikili]
#   ikili verilmezse ./proje kullanılır (örn. ./proje_tsan da verilebilir).
set -uo pipefail
cd "$(dirname "$0")/.."

BIN="${1:-./proje}"
CFG="tests/configs/uzun_periyot.txt"
OUT="build/test_sure_sonu.out"
mkdir -p build

hata=0
kontrol() {   # kontrol "açıklama" koşul_sonucu(0/1)
    if [ "$2" -eq 0 ]; then echo "  tamam: $1"; else echo "  BAŞARISIZ: $1"; hata=1; fi
}

echo "Süre sonu testi ($BIN $CFG, t:2)"
bas=$(date +%s%N)
timeout 30 "$BIN" "$CFG" -q > "$OUT" 2>&1
rc=$?
sure_ms=$(( ($(date +%s%N) - bas) / 1000000 ))

echo "  çıkış=$rc süre=${sure_ms}ms"
kontrol "program 0 ile çıktı" $([ "$rc" -eq 0 ]; echo $?)
kontrol "süre dolunca kapandı (1.9-5 sn)" $([ "$sure_ms" -ge 1900 ] && [ "$sure_ms" -le 5000 ]; echo $?)

if [ "$hata" -eq 0 ]; then echo "TÜM TESTLER GEÇTİ"; else echo "TEST BAŞARISIZ (çıktı: $OUT)"; fi
exit "$hata"
