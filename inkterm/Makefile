# Cross-compile for the Kindle (MediaTek, hard-float).
# CROSS is the toolchain prefix; the KOReader/NiLuJe "kindlehf" toolchain is the usual choice.
CROSS     ?= arm-kindlehf-linux-gnueabihf-
CC        := $(CROSS)gcc
FBINK_DIR ?= ../FBInk
# Path to the static FBInk library you built for the same target (see FBInk's README for its build targets).
FBINK_LIB ?= $(FBINK_DIR)/Release/libfbink.a

VERSION   ?= $(shell cat ../VERSION 2>/dev/null || echo dev)

CFLAGS  ?= -O2
CFLAGS  += -std=gnu11 -Wall -Wextra -I$(FBINK_DIR) -DINKTERM_VERSION='"$(VERSION)"'
# libvterm built for the same target (static library + include dir)
VTERM_DIR ?= ../libvterm
VTERM_LIB ?= $(VTERM_DIR)/.libs/libvterm.a
LDLIBS  += $(FBINK_LIB) -lpthread -lm -lrt

all: typewriter inkterm

inkterm: inkterm.o inkdisplay.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(VTERM_LIB) $(LDLIBS) -lutil

inkterm.o: inkterm.c inkdisplay.h
	$(CC) $(CFLAGS) -I$(VTERM_DIR)/include -c -o $@ $<

typewriter: typewriter.o inkdisplay.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

%.o: %.c inkdisplay.h
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f *.o typewriter inkterm

.PHONY: all clean
