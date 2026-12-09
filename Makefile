CC      ?= cc
CFLAGS  ?= -O2 -g
CFLAGS  += -std=c11 -Wall -Wextra -Wno-unused-parameter
PREFIX  ?= /usr/local

UNAME := $(shell uname -s)
NCURSES_CFLAGS := $(shell pkg-config --cflags ncursesw 2>/dev/null)
NCURSES_LIBS   := $(shell pkg-config --libs ncursesw 2>/dev/null || echo -lncursesw)

LIBS = $(NCURSES_LIBS) -lm
ifeq ($(UNAME),Linux)
  LIBS += -lutil
endif

SRC = src/main.c src/vt.c src/art.c src/glados.c src/fetch.c
OBJ = $(SRC:.c=.o)

aperture: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LIBS) $(LDFLAGS)

src/%.o: src/%.c src/vt.h src/art.h src/glados.h src/fetch.h
	$(CC) $(CFLAGS) $(NCURSES_CFLAGS) -c -o $@ $<

install: aperture
	install -Dm755 aperture $(DESTDIR)$(PREFIX)/bin/aperture

clean:
	rm -f aperture $(OBJ)

.PHONY: install clean
