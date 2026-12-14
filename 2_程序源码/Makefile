CROSS ?= /usr/local/arm/5.4.0/usr/bin/arm-linux-
CC := $(CROSS)gcc

MBED_DIR := build/mbedtls-2.28.9
MBED_INC := -I$(MBED_DIR)/include
MBED_LIBS := $(MBED_DIR)/library/libmbedtls.a $(MBED_DIR)/library/libmbedx509.a $(MBED_DIR)/library/libmbedcrypto.a

INC := -Iinc $(MBED_INC)
CFLAGS := -O2 -Wall -D_GNU_SOURCE $(INC)
LDFLAGS := $(MBED_LIBS) -lm -lpthread

SRCS := src/main.c src/ui.c src/gfx.c src/data.c \
       src/lcddev.c src/font.c src/touch.c src/truetype.c src/bmp.c src/mqtt.c \
       src/voice.c src/voice_ai.c src/beep.c log/log.c third_party/cJSON/cJSON.c
OBJS := $(SRCS:.c=.o)
TARGET := main

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) -o $@ $(OBJS) $(LDFLAGS)

$(MBED_DIR)/library/libmbedtls.a: third_party/v2.28.9.tar.gz tools/build_mbedtls.sh
	bash tools/build_mbedtls.sh

$(OBJS): $(MBED_DIR)/library/libmbedtls.a

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)

.PHONY: all clean
