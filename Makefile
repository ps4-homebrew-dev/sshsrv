#   Copyright (C) 2026 John Törnblom
#
# This file is free software; you can redistribute it and/or modify it
# under the terms of the GNU General Public License as published by
# the Free Software Foundation; either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful, but
# WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
# General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program; see the file COPYING. If not see
# <http://www.gnu.org/licenses/>.

PS4_HOST ?= ps4
PS4_PORT ?= 9021

ifdef PS4_HOMEBREW_SDK
    include $(PS4_HOMEBREW_SDK)/toolchain/orbis.mk
    SYS_SRC     := src/sys_ps4.c
    TARGET      := sshsrv.self
    LDLIBS      := -lcrypto -lz
else
    PKG_CONFIG  ?= pkg-config
    SYS_SRC     := src/sys_linux.c
    LDLIBS      := -lutil
    TARGET      := sshsrv
endif

SRCS := src/main.c src/sshsrv.c $(SYS_SRC)

CFLAGS += -Wall $(shell $(PKG_CONFIG) --cflags libssh)
LDLIBS := $(shell $(PKG_CONFIG) --libs libssh) $(LDLIBS)

all: $(TARGET)

sshsrv sshsrv.elf: $(SRCS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

sshsrv.self: sshsrv.elf
	$(ELF2SELF) $^ $@

clean:
	rm -f sshsrv *.o *.elf *.self

test: sshsrv.self
	$(DEPLOY) -h $(PS4_HOST) -p $(PS4_PORT) $^

.PHONY: all clean test
