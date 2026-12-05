SDK_BIN  ?= /opt/mipsel-buildroot-linux-gnu_sdk-buildroot/bin
CC       := $(SDK_BIN)/mips-mti-linux-gnu-gcc
STRIP    := $(SDK_BIN)/mips-mti-linux-gnu-strip

TARGET   := $(notdir $(CURDIR))

ROOT_DIR := ../..
SRCS     := main.c \
            $(ROOT_DIR)/VIDEO/DRAWSF3000.c \
            $(ROOT_DIR)/JOY/JOY.C \
            $(ROOT_DIR)/AUDIO/sf3000_audio.c

CFLAGS   := -O2 -Wall -I.. -I$(ROOT_DIR)/VIDEO -I$(ROOT_DIR)/JOY -I$(ROOT_DIR)/AUDIO
LDFLAGS  := -ldl -lpthread -lm

all: $(TARGET)

$(TARGET): $(SRCS)
	$(CC) $(CFLAGS) $(SRCS) -o $@ $(LDFLAGS)
	$(STRIP) $@

clean:
	rm -f $(TARGET)

.PHONY: all clean
