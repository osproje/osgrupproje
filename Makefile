# Makefile — Sahibi: Kişi 1
#   make        -> ./proje
#   make tsan   -> ./proje_tsan  (ThreadSanitizer: veri yarışı)
#   make asan   -> ./proje_asan  (AddressSanitizer + UBSan: bellek hataları)
#   make clean  -> derleme çıktılarını siler

CC      := gcc
CFLAGS  := -std=c11 -D_GNU_SOURCE -Wall -Wextra -pthread
LDFLAGS := -pthread

SRCS := $(wildcard src/*.c src/common/*.c)
HDRS := $(wildcard src/*.h src/common/*.h)
OBJS := $(patsubst src/%.c,build/%.o,$(SRCS))

TARGET := proje

.PHONY: all tsan asan clean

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

clean:
	rm -rf build $(TARGET) $(TARGET)_tsan $(TARGET)_asan
