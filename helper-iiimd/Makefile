# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
# 32-bit build against the IIIMF client library: the one shipped with ATOK X3
# (the default), or Debian's im-sdk 12.3.91 (tools/fetch-iiimf.sh), whose
# libraries have the same sonames and symbols.  It runs with ATOK X3's.
# -rpath-link: the library is found where it is when linking, and in the
# system's places when running (no RUNPATH).  compat/ comes last: it stands
# in for a header that ATOK X3's IIIMF lacks.  HAVE_STDINT_H: IIIMF's headers
# include <stdint.h> only when it is defined.
CC      ?= gcc
CFLAGS  ?= -O2 -Wall
IIIMF_INC ?= /usr/include/iiim
IIIMF_LIB ?= /usr/lib
PREFIX  ?= /usr/local

all: uim-atok-helper-iiimd

uim-atok-helper-iiimd: uim-atok-helper.c ../relay/auxrelay.h ../relay/atokwin.h
	$(CC) -m32 $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -std=gnu99 -DHAVE_STDINT_H -I../relay -I$(IIIMF_INC) -Icompat -o $@ $< \
	  $(IIIMF_LIB)/libiiimcf.so.3 $(IIIMF_LIB)/libiiimp.so.1 -Wl,-rpath-link,$(IIIMF_LIB)

install: uim-atok-helper-iiimd
	install -D -m 755 uim-atok-helper-iiimd $(DESTDIR)$(PREFIX)/libexec/uim-atok-helper-iiimd

.PHONY: all install clean

clean:
	rm -f uim-atok-helper-iiimd
