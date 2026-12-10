# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
# uim-atok-helper-direct: i386, because it loads the ATOK X3 language engine
# (/usr/lib/iiim/le/atokx3/atokx3.so) into its own process.
CC      ?= gcc
CFLAGS  ?= -O2 -Wall
PREFIX  ?= /usr/local

# iml/ and include/ are the IML library of im-sdk (see iml/README): built as
# they are, with their own warnings switched off.
IML_CFLAGS = -std=gnu99 -O1 -w -fcommon -DHAVE_CONFIG_H -include cfg/config.h -Icfg -Iinclude -Iinclude/iml -Iiml
# -fno-strict-aliasing: an IML instruction carries its operand in place of
# a char* member, to be read as the struct the opcode implies
OWN_CFLAGS = $(CFLAGS) -std=gnu99 -fno-strict-aliasing -include cfg/config.h -Icfg -Iinclude -Iinclude/iml -I../relay

IML_OBJ = iml/SunIM.o iml/SunIMSubr.o iml/SunIMSubr2.o iml/SunIMConf.o iml/SunIMConf2.o \
          iml/SunIMMMan.o iml/IMLSubr.o iml/IMUtil.o
OWN_OBJ = uim-atok-helper.o engine.o iiimp.o paths.o sandbox.o fop_local.o ns_stubs.o compat.o

all: uim-atok-helper-direct

# --export-dynamic-symbol: atokx3.so must find our dlclose() (compat.c)
uim-atok-helper-direct: $(OWN_OBJ) $(IML_OBJ)
	$(CC) -m32 $(LDFLAGS) -o $@ $(OWN_OBJ) $(IML_OBJ) -ldl -lpthread -Wl,--export-dynamic-symbol=dlclose

iml/%.o: iml/%.c
	$(CC) -m32 $(IML_CFLAGS) -c $< -o $@

%.o: %.c common.h sandbox.h engine.h ../relay/auxrelay.h ../relay/atokwin.h
	$(CC) -m32 $(CPPFLAGS) $(OWN_CFLAGS) -c $< -o $@

install: uim-atok-helper-direct
	install -D -m 755 uim-atok-helper-direct $(DESTDIR)$(PREFIX)/libexec/uim-atok-helper-direct

.PHONY: all install clean

clean:
	rm -f uim-atok-helper-direct *.o iml/*.o
