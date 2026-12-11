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

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/stat.h>

#include "asset.h"
#include "log.h"
#include "shell.h"


INCASSET(busybox, BUSYBOX_BIN);


extern char **environ;


static char shell_path[PATH_MAX];
static int shell_fd = -1;
static int shell_maxfd = 1024;


int
shell_init(const char *path) {
  const unsigned char *p = busybox;
  size_t len = busybox_size;
  size_t n = strlen(path);
  int temp = 0;
  long maxfd;
  ssize_t r;
  int fd;

  if((maxfd=sysconf(_SC_OPEN_MAX)) > 0) {
    shell_maxfd = maxfd;
  }

  if(n >= sizeof(shell_path)) {
    errno = ENAMETOOLONG;
    LOG_PERROR("shell_init");
    return -1;
  }
  strcpy(shell_path, path);

  if(n >= 6 && !strcmp(shell_path + n - 6, "XXXXXX")) {
    temp = 1;
    fd = mkstemp(shell_path);
  } else {
    unlink(shell_path);
    fd = open(shell_path, O_WRONLY | O_CREAT | O_EXCL, 0755);
  }
  if(fd < 0) {
    LOG_PERROR("open");
    shell_path[0] = 0;
    return -1;
  }

  while(len > 0) {
    if((r=write(fd, p, len)) < 0) {
      if(errno == EINTR) {
	continue;
      }
      LOG_PERROR("write");
      close(fd);
      unlink(shell_path);
      shell_path[0] = 0;
      return -1;
    }
    p += r;
    len -= r;
  }

  if(fchmod(fd, 0755)) {
    LOG_PERROR("fchmod");
  }

  /* executing a file that is open for writing fails with ETXTBSY,
     so keep a read-only descriptor of the temporary file instead */
  if(temp) {
    if((shell_fd=open(shell_path, O_RDONLY)) < 0) {
      LOG_PERROR("open");
    } else if(fcntl(shell_fd, F_SETFD, FD_CLOEXEC)) {
      LOG_PERROR("fcntl");
    }
    if(unlink(shell_path)) {
      LOG_PERROR("unlink");
    }
    if(shell_fd < 0) {
      shell_path[0] = 0;
    }
  }

  if(close(fd)) {
    LOG_PERROR("close");
  }

  return shell_path[0] ? 0 : -1;
}


int
shell_exec(const char *cmd) {
  char *argv[] = {"sh", "-c", (char*)cmd, 0};

  if(!cmd) {
    argv[1] = 0;
  }

  /* don't pass on the fds of the server or of other sessions */
  for(int fd=3; fd<shell_maxfd; fd++) {
    if(fd != shell_fd) {
      close(fd);
    }
  }

  /* busybox picks the applet from argv[0], so no symlink is needed */
  if(shell_fd >= 0) {
    return fexecve(shell_fd, argv, environ);
  }

  if(!shell_path[0]) {
    errno = ENOENT;
    return -1;
  }

  return execv(shell_path, argv);
}
