#!/usr/bin/env bash
# test_tampon_kilitlenme.sh — gerçek bir tampon kilitlenmesinde izleyicinin
# davranışını uçtan uca sınar (tests/configs/tampon_kilitlenme.txt):
#   - kilitlenme tam 1 kez raporlanmalı,
#   - kilit döngüsü olmadığı için kurban seçilmemeli,
#   - program süre (t:5) dolunca kendiliğinden ve temiz kapanmalı.
# Kullanım (repo kökünden): tests/test_tampon_kilitlenme.sh [ikili]
#   ikili verilmezse ./proje kullanılır (örn. ./proje_tsan da verilebilir).
set -uo pipefail
cd "$(dirname "$0")/.."

BIN="${1:-./proje}"
CFG="tests/configs/tampon_kilitlenme.txt"
LOG="logs/tampon_kilitlenme.log"
OUT="build/test_tampon_kilitlenme.out"
mkdir -p build

hata=0
kontrol() {   # kontrol "açıklama" koşul_sonucu(0/1)
    if [ "$2" -eq 0 ]; then echo "  tamam: $1"; else echo "  BAŞARISIZ: $1"; hata=1; fi
}

echo "Tampon kilitlenmesi testi ($BIN $CFG, t:5)"
bas=$(date +%s%N)
timeout 30 "$BIN" "$CFG" -q > "$OUT" 2>&1
rc=$?
sure_ms=$(( ($(date +%s%N) - bas) / 1000000 ))

dl=$(sed -nE 's/^Kilitlenme sayısı[[:space:]]*:[[:space:]]*([0-9]+).*/\1/p' "$OUT")
kurban=$(sed -nE 's/^Kurban seçilme sayısı[[:space:]]*:[[:space:]]*([0-9]+).*/\1/p' "$OUT")
bloke=$(grep -c "İZLEYİCİ Bloke iş parçacıkları" "$LOG" 2>/dev/null)
tutarsiz=$(grep -cE "^  [A-Z].* HATA$" "$OUT")

echo "  çıkış=$rc süre=${sure_ms}ms kilitlenme=${dl:-?} kurban=${kurban:-?} rapor=${bloke:-?}"
kontrol "program 0 ile çıktı" $([ "$rc" -eq 0 ]; echo $?)
kontrol "süre dolunca kapandı (4.5-10 sn)" $([ "$sure_ms" -ge 4500 ] && [ "$sure_ms" -le 10000 ]; echo $?)
kontrol "kilitlenme tam 1 kez sayıldı" $([ "${dl:-x}" = "1" ]; echo $?)
kontrol "kilitlenme logda tam 1 kez raporlandı" $([ "${bloke:-x}" = "1" ]; echo $?)
kontrol "kurban seçilmedi" $([ "${kurban:-x}" = "0" ]; echo $?)
kontrol "tampon tutarlılığı bozulmadı" $([ "$tutarsiz" -eq 0 ]; echo $?)

if [ "$hata" -eq 0 ]; then echo "TÜM TESTLER GEÇTİ"; else echo "TEST BAŞARISIZ (çıktı: $OUT)"; fi
exit "$hata"
