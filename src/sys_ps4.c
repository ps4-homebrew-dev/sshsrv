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
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <libutil.h>

#include <sys/sysctl.h>
#include <sys/syscall.h>

#include "log.h"
#include "shell.h"
#include "sys.h"


typedef struct notify_request {
  char useless1[45];
  char message[3075];
} notify_request_t;


int sceKernelSendNotificationRequest(int, notify_request_t*, size_t, int);


static int
sys_budget_set(long budget) {
  return syscall(0x23b, budget);
}


pid_t
sys_fork(void) {
  pid_t pid;

  if(!(pid=fork())) {
    sys_budget_set(0);
  }

  return pid;
}


int
sys_login_tty(int fd) {
  return login_tty(fd);
}



int
sys_openpty(int *master, int *slave, char *name,
	    const struct termios *term, const struct winsize *win) {
  return openpty(master, slave, name, (struct termios*)term,
		 (struct winsize*)win);
}


/**
 *
 **/
static void
notify(const char *fmt, ...) {
  notify_request_t req;
  va_list args;

  bzero(&req, sizeof req);
  va_start(args, fmt);
  vsnprintf(req.message, sizeof req.message, fmt, args);
  va_end(args);

  sceKernelSendNotificationRequest(0, &req, sizeof req, 0);
  LOG_PUTS(req.message);
}


/**
 * Get the pid of a process with the given name.
 **/
static pid_t
find_pid(const char* name) {
  int mib[4] = {1, 14, 8, 0};
  pid_t mypid = getpid();
  pid_t pid = -1;
  size_t buf_size;
  uint8_t *buf;

  if(sysctl(mib, 4, 0, &buf_size, 0, 0)) {
    LOG_PERROR("sysctl");
    return -1;
  }

  if(!(buf=malloc(buf_size))) {
    LOG_PERROR("malloc");
    return -1;
  }

  if(sysctl(mib, 4, buf, &buf_size, 0, 0)) {
    LOG_PERROR("sysctl");
    free(buf);
    return -1;
  }

  for(uint8_t *ptr=buf; ptr<(buf+buf_size);) {
    int ki_structsize = *(int*)ptr;
    pid_t ki_pid = *(pid_t*)&ptr[72];
    char *ki_tdname = (char*)&ptr[447];

    ptr += ki_structsize;
    if(!strcmp(name, ki_tdname) && mypid != ki_pid) {
      pid = ki_pid;
    }
  }

  free(buf);

  return pid;
}


int
sys_init(int argc, char* argv[]) {
  pid_t pid;

  syscall(SYS_thr_set_name, -1, "sshsrv.elf");

  for(int i=0; (pid=find_pid("sshsrv.elf")) > 0; i++) {
    if(i >= 10) {
      notify("Unable to kill the running sshsrv (pid %d)", pid);
      return -1;
    }
    if(kill(pid, SIGKILL)) {
      LOG_PERROR("kill");
    }
    sleep(1);
  }

  if(shell_init(BUSYBOX_PATH)) {
    notify("Unable to install %s", BUSYBOX_PATH);
  }

  notify("Serving SSH on port %s", "22");

  return 0;
}

