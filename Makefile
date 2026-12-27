# Sakarya Üniversitesi - İşletim Sistemleri Dersi Projesi Makefile
# Derleme: make
# Temizleme: make clean
# ThreadSanitizer (race testi): make tsan

CC       := gcc
CFLAGS   := -std=c11 -Wall -Wextra -Wpedantic -O2 -pthread -D_POSIX_C_SOURCE=200809L
LDFLAGS  := -pthread
TARGET   := sim

SRCS := src/main.c \
        src/config.c \
        src/buffer.c \
        src/producer.c \
        src/consumer.c \
        src/deadlock.c \
        src/metrics.c \
        src/common/utils.c

OBJS := $(SRCS:.c=.o)

.PHONY: all debug tsan clean run-example run-exp1 run-exp2 run-exp3 run-exp4 run-exp5

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) $(LDFLAGS)

src/%.o: src/%.c
	$(CC) $(CFLAGS) -c $< -o $@

debug:
	$(MAKE) clean
	$(MAKE) CFLAGS="-std=c11 -Wall -Wextra -Wpedantic -g -O0 -pthread -D_POSIX_C_SOURCE=200809L" all

tsan:
	$(MAKE) clean
	$(MAKE) CFLAGS="-std=c11 -Wall -Wextra -Wpedantic -g -O1 -fsanitize=thread -pthread -D_POSIX_C_SOURCE=200809L" LDFLAGS="-fsanitize=thread -pthread" all

clean:
	rm -f $(OBJS) $(TARGET) $(TARGET).exe

run-example: $(TARGET)
	./$(TARGET) configs/example.cfg --log logs/example.log

run-exp1: $(TARGET)
	./$(TARGET) configs/exp1_low_load.cfg --quiet --log logs/exp1_low_load.log --summary-file logs/exp1_summary.txt

run-exp2: $(TARGET)
	./$(TARGET) configs/exp2_high_load.cfg --quiet --log logs/exp2_high_load.log --summary-file logs/exp2_summary.txt

run-exp3: $(TARGET)
	./$(TARGET) configs/exp3_deadlock.cfg --deadlock-mode --quiet --log logs/exp3_deadlock.log --summary-file logs/exp3_summary.txt

run-exp4: $(TARGET)
	./$(TARGET) configs/exp4_bottleneck.cfg --quiet --log logs/exp4_bottleneck.log --summary-file logs/exp4_summary.txt

run-exp5: $(TARGET)
	./$(TARGET) configs/exp5_circular.cfg --quiet --log logs/exp5_circular.log --summary-file logs/exp5_summary.txt
