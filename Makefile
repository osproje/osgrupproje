# Makefile — Sahibi: Kişi 1
#   make        -> ./proje
#   make tsan   -> ./proje_tsan  (ThreadSanitizer: veri yarışı)
#   make asan   -> ./proje_asan  (AddressSanitizer + UBSan: bellek hataları)
#   make test       -> çekirdek birim testi (build/test_buffer)
#   make test-tsan  -> aynı test ThreadSanitizer ile
#   make test-asan  -> aynı test AddressSanitizer + UBSan ile
#   make clean      -> derleme çıktılarını siler

CC      := gcc
CFLAGS  := -std=c11 -D_GNU_SOURCE -Wall -Wextra -pthread
LDFLAGS := -pthread

SRCS := $(wildcard src/*.c src/common/*.c)
HDRS := $(wildcard src/*.h src/common/*.h)
OBJS := $(patsubst src/%.c,build/%.o,$(SRCS))

TARGET := proje

.PHONY: all tsan asan test test-tsan test-asan clean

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

# Çekirdek testi yalnızca utils.c + sync.c + buffer.c ile bağlanır;
# main/logger/deadlock yerine testin kendi sahte tanımları kullanılır.
CORE_SRCS := src/common/utils.c src/sync.c src/buffer.c
TEST_SRCS := tests/test_buffer.c $(CORE_SRCS)
SAN_FLAGS := -O1 -g -fno-omit-frame-pointer

test: $(TEST_SRCS) $(HDRS)
	@mkdir -p build
	$(CC) $(CFLAGS) -O2 -g -o build/test_buffer $(TEST_SRCS)
	./build/test_buffer

test-tsan: $(TEST_SRCS) $(HDRS)
	@mkdir -p build
	$(CC) $(CFLAGS) $(SAN_FLAGS) -fsanitize=thread -o build/test_buffer_tsan $(TEST_SRCS)
	TSAN_OPTIONS=halt_on_error=1 ./build/test_buffer_tsan

test-asan: $(TEST_SRCS) $(HDRS)
	@mkdir -p build
	$(CC) $(CFLAGS) $(SAN_FLAGS) -fsanitize=address,undefined -o build/test_buffer_asan $(TEST_SRCS)
	./build/test_buffer_asan

clean:
	rm -rf build $(TARGET) $(TARGET)_tsan $(TARGET)_asan
