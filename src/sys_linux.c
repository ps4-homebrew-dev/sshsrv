/* Copyright (C) 2025 John Törnblom

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

#include <pty.h>
#include <spawn.h>
#include <unistd.h>
#include <utmp.h>

#include "sys.h"


int
sys_login_tty(int fd) {
  return login_tty(fd);
}


int
sys_openpty(int *master, int *slave, char *name,
	    const struct termios *term, const struct winsize *win) {
  return openpty(master, slave, name, term, win);
}


int
sys_exec_shell(const char *cmd) {
  char *argv[] = {"sh", "-c", (char*)cmd, 0};

  if(!cmd) {
    argv[1] = 0;
  }

  return execv("/bin/sh", argv);
}


pid_t
sys_fork(void) {
  return fork();
}


int
sys_init(int argc, char* argv[]) {
  return 0;
}
