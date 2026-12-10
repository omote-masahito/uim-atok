# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
# 32-bit build against the IIIMF client library (see helper-iiimd/Makefile)
CC      ?= gcc
CFLAGS  ?= -O2 -Wall
IIIMF_INC ?= /usr/include/iiim
IIIMF_LIB ?= /usr/lib
PREFIX  ?= /usr/local

all: uim-atok-aux uim-atok-gtkfix.so

uim-atok-aux: uim-atok-aux.c auxif.h ../relay/auxrelay.h ../relay/atokwin.h
	$(CC) -m32 $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -std=gnu99 -DHAVE_STDINT_H -I../relay -I$(IIIMF_INC) -I../helper-iiimd/compat -o $@ $< \
	  $(IIIMF_LIB)/libiiimcf.so.3 $(IIIMF_LIB)/libiiimp.so.1 -Wl,-rpath-link,$(IIIMF_LIB) \
	  -lX11 -ldl

# preloaded into ATOK's own windows (uim-atok-tool, atok-gtk-fix)
uim-atok-gtkfix.so: uim-atok-gtkfix.c
	$(CC) -m32 $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -std=gnu99 -shared -fPIC -o $@ $< -ldl

install: uim-atok-aux uim-atok-gtkfix.so
	install -D -m 755 uim-atok-aux $(DESTDIR)$(PREFIX)/libexec/uim-atok-aux
	install -D -m 644 uim-atok-gtkfix.so $(DESTDIR)$(PREFIX)/lib/uim-atok/uim-atok-gtkfix.so

.PHONY: all install clean

clean:
	rm -f uim-atok-aux uim-atok-gtkfix.so
