#!/usr/bin/env bash
# calistir.sh — girdi modüllerinin (config, logger, üretici/tüketici)
# testlerini derleyip çalıştırır. "make test" de bu betiği çağırır.
# Repo kökünden çalıştırın:
#   tests/girdi/calistir.sh            # normal derleme
#   tests/girdi/calistir.sh tsan       # ThreadSanitizer ile
#   tests/girdi/calistir.sh normal config logger isci   # yalnızca seçilenler
# Çıktılar build/test_girdi/ altına yazılır (build/ .gitignore'da).
set -euo pipefail

cd "$(dirname "$0")/../.."

MODE="${1:-normal}"
shift || true
TESTS=("$@")
if [ ${#TESTS[@]} -eq 0 ]; then
    TESTS=(config logger isci)
fi

CC=gcc
CFLAGS="-std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -pthread -g"
case "$MODE" in
    normal) CFLAGS="$CFLAGS -O2" ;;
    tsan)   CFLAGS="$CFLAGS -O1 -fno-omit-frame-pointer -fsanitize=thread" ;;
    asan)   CFLAGS="$CFLAGS -O1 -fno-omit-frame-pointer -fsanitize=address,undefined" ;;
    *) echo "bilinmeyen kip: $MODE (normal | tsan | asan)"; exit 2 ;;
esac

OUT="build/test_girdi/$MODE"
mkdir -p "$OUT"

# Her testin kaynak dosyaları.
declare -A SRCS=(
    [config]="tests/girdi/test_config.c src/config.c"
    [logger]="tests/girdi/test_logger.c src/logger.c"
    [isci]="tests/girdi/test_isci.c tests/girdi/sahte_cekirdek.c src/producer.c src/consumer.c src/iki_kilit.c src/config.c src/logger.c"
)

status=0
for t in "${TESTS[@]}"; do
    echo "=== [$MODE] test_$t: derleniyor"
    # shellcheck disable=SC2086
    $CC $CFLAGS -o "$OUT/test_$t" ${SRCS[$t]}
    echo "=== [$MODE] test_$t: çalışıyor"
    if "$OUT/test_$t"; then
        echo "=== [$MODE] test_$t: GEÇTİ"
    else
        echo "=== [$MODE] test_$t: KALDI"
        status=1
    fi
done
exit $status
