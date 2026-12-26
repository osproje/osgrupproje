# Makefile
#   make        -> ./proje
#   make tsan   -> ./proje_tsan  (ThreadSanitizer: veri yarışı)
#   make asan   -> ./proje_asan  (AddressSanitizer + UBSan: bellek hataları)
#   make test       -> bütün testler: çekirdek, kilitlenme izleyicisi, metrikler,
#                      girdi modülleri (tests/girdi), main.c akışı ve uçtan uca
#                      tampon kilitlenmesi ve süre sonu. Bütün çıktılar build/ altına gider.
#   make test-tsan  -> aynı testler ThreadSanitizer ile
#   make test-asan  -> aynı testler AddressSanitizer + UBSan ile
#   make test-main  -> yalnızca main.c'nin akışı, sahte modüllerle
#   make clean      -> derleme çıktılarını siler

CC      := gcc
CFLAGS  := -std=c11 -D_GNU_SOURCE -Wall -Wextra -pthread
LDFLAGS := -pthread

SRCS := $(wildcard src/*.c src/common/*.c)
HDRS := $(wildcard src/*.h src/common/*.h)
OBJS := $(patsubst src/%.c,build/%.o,$(SRCS))

TARGET := proje

.PHONY: all tsan asan test test-tsan test-asan test-main clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^

build/%.o: src/%.c $(HDRS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -O2 -g -c -o $@ $<

# Sanitizer sürümleri ayrı bayraklarla doğrudan kaynaktan derlenir;
# normal derlemenin .o dosyalarıyla karışmaz.
tsan: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) -O1 -g -fno-omit-frame-pointer -fsanitize=thread \
		-o $(TARGET)_tsan $(SRCS)

asan: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined \
		-o $(TARGET)_asan $(SRCS)

# ---------- Testler ----------
# Çekirdek testi yalnızca utils.c + sync.c + buffer.c ile bağlanır;
# main/logger/deadlock yerine testin kendi sahte tanımları kullanılır.
CORE_SRCS      := src/common/utils.c src/sync.c src/buffer.c
BUF_TEST_SRCS  := tests/test_buffer.c $(CORE_SRCS)
DL_TEST_SRCS   := tests/test_deadlock.c src/deadlock.c src/logger.c src/common/utils.c
MET_TEST_SRCS  := tests/test_metrics.c src/metrics.c src/deadlock.c src/logger.c src/common/utils.c
# main.c'yi config/logger/üretici/tüketici/izleyici/metrik modülleri yerine
# tests/sahte_moduller.c ile bağlar; pthread_create hata enjeksiyonu için sarılır.
MAIN_TEST_SRCS := src/main.c tests/sahte_moduller.c $(CORE_SRCS)
SAN_FLAGS      := -O1 -g -fno-omit-frame-pointer
COMMA          := ,

# Bütün testleri sırayla derleyip çalıştırır; ilki başarısız olursa durur.
#   $(1) kip adı (normal | tsan | asan; tests/girdi/calistir.sh'e de geçer)
#   $(2) ek derleme bayrakları   $(3) ikili dosya soneki
#   $(4) çalıştırırken ortam değişkenleri   $(5) uçtan uca test için proje ikilisi
define RUN_TESTS
	@mkdir -p build
	@echo "===== [$(1)] çekirdek: test_buffer"
	$(CC) $(CFLAGS) $(2) -o build/test_buffer$(3) $(BUF_TEST_SRCS)
	$(4) ./build/test_buffer$(3)
	@echo "===== [$(1)] kilitlenme izleyicisi: test_deadlock"
	$(CC) $(CFLAGS) $(2) -Isrc -o build/test_deadlock$(3) $(DL_TEST_SRCS)
	$(4) ./build/test_deadlock$(3)
	@echo "===== [$(1)] metrikler: test_metrics"
	$(CC) $(CFLAGS) $(2) -Isrc -o build/test_metrics$(3) $(MET_TEST_SRCS)
	$(4) ./build/test_metrics$(3) build/test_metrics$(3).csv
	@echo "===== [$(1)] girdi modülleri: tests/girdi/calistir.sh"
	$(4) bash tests/girdi/calistir.sh $(1)
	@echo "===== [$(1)] main.c akışı (sahte modüllerle)"
	$(CC) $(CFLAGS) $(2) -Wl,--wrap=pthread_create -o build/proje_sahte$(3) $(MAIN_TEST_SRCS)
	$(4) ./build/proje_sahte$(3) tests/sahte_config.txt -q
	@echo "===== [$(1)] uçtan uca: tampon kilitlenmesi"
	$(4) bash tests/test_tampon_kilitlenme.sh $(5)
	@echo "===== [$(1)] uçtan uca: süre sonu"
	$(4) bash tests/test_sure_sonu.sh $(5)
	@echo "===== [$(1)] BÜTÜN TESTLER GEÇTİ"
endef

test: $(TARGET)
	$(call RUN_TESTS,normal,-O2 -g,,,./$(TARGET))

test-tsan: tsan
	$(call RUN_TESTS,tsan,$(SAN_FLAGS) -fsanitize=thread,_tsan,TSAN_OPTIONS=halt_on_error=1,./$(TARGET)_tsan)

test-asan: asan
	$(call RUN_TESTS,asan,$(SAN_FLAGS) -fsanitize=address$(COMMA)undefined,_asan,,./$(TARGET)_asan)

test-main: $(MAIN_TEST_SRCS) $(HDRS)
	@mkdir -p build
	$(CC) $(CFLAGS) -O2 -g -Wl,--wrap=pthread_create -o build/proje_sahte $(MAIN_TEST_SRCS)
	./build/proje_sahte tests/sahte_config.txt -q

clean:
	rm -rf build $(TARGET) $(TARGET)_tsan $(TARGET)_asan
