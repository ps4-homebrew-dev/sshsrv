/* Copyright (C) 2026 John Törnblom

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 2, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

/* Included before every busybox source file when building for the PS4. */

#pragma once

#ifndef __ASSEMBLER__

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

/* On the PS4, a process that was started by execve() and is then killed by
   a signal (other than SIGKILL, SIGTERM and SIGTRAP) is stopped and
   coredumped by SceSysCore instead, and enough of those bring down the
   system. So when busybox starts, every such signal that has its default
   action gets a handler that exits with the status a shell would report
   for a process killed by it. */
#include <ucontext.h>

__attribute__((weak)) void ps4_signal_exit(int sig, siginfo_t *info,
					  void *uctx);
__attribute__((weak)) void
ps4_signal_exit(int sig, siginfo_t *info, void *uctx) {
  if(sig == SIGSEGV || sig == SIGBUS || sig == SIGILL || sig == SIGFPE) {
    const mcontext_t *mc = &((ucontext_t*)uctx)->uc_mcontext;
    char buf[160];
    int n = snprintf(buf, sizeof buf, "fatal signal %d at %p (rip=%#lx), "
		     "exiting\n", sig, info->si_addr,
		     (unsigned long)mc->mc_rip);
    if(n > 0) {
      write(2, buf, n < (int)sizeof buf ? n : (int)sizeof buf - 1);
    }
  }
  _exit(128 + sig);
}

__attribute__((constructor, weak)) void ps4_signal_init(void);
__attribute__((constructor, weak)) void
ps4_signal_init(void) {
  static int done;
  const int sigs[] = {SIGHUP, SIGINT, SIGQUIT, SIGILL, SIGABRT, SIGFPE,
                      SIGBUS, SIGSEGV, SIGSYS, SIGPIPE, SIGALRM, SIGXCPU,
                      SIGXFSZ, SIGVTALRM, SIGPROF, SIGUSR1, SIGUSR2};
  struct sigaction sa;

  if(done++) {
    return;
  }
  for(unsigned long i=0; i<sizeof sigs / sizeof sigs[0]; i++) {
    if(sigaction(sigs[i], 0, &sa) || sa.sa_handler != SIG_DFL) {
      continue;
    }
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = ps4_signal_exit;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    sigaction(sigs[i], &sa, 0);
  }
}

/* The PS4 kernel refuses to close fd 0, 1 and 2 (EPERM). Busybox expects
   close() to succeed, and the next open() or dup() to return the lowest
   free descriptor, e.g. "close(0); open("/dev/null", O_RDONLY) == 0".
   Remember which of them were closed, and move the next new descriptor
   onto the lowest one with dup2(). */
__attribute__((weak)) unsigned ps4_closed_stdfds;

static inline int
ps4_take_stdfd(int fd) {
  for(int low=0; low<3 && fd > low; low++) {
    if(ps4_closed_stdfds & (1u << low)) {
      if(dup2(fd, low) < 0) {
	return fd;
      }
      ps4_closed_stdfds &= ~(1u << low);
      close(fd);
      return low;
    }
  }
  return fd;
}

static inline int
ps4_close(int fd) {
  int r = close(fd);
  if(r < 0 && errno == EPERM && fd >= 0 && fd < 3) {
    ps4_closed_stdfds |= 1u << fd;
    return 0;
  }
  return r;
}

static inline int
ps4_open(const char *path, int flags, ...) {
  mode_t mode = 0;
  va_list ap;
  int fd;

  if(flags & O_CREAT) {
    va_start(ap, flags);
    mode = va_arg(ap, int);
    va_end(ap);
  }
  if((fd=open(path, flags, mode)) >= 0) {
    fd = ps4_take_stdfd(fd);
  }
  return fd;
}

static inline int
ps4_dup(int oldfd) {
  int fd = dup(oldfd);
  return fd >= 0 ? ps4_take_stdfd(fd) : fd;
}

static inline int
ps4_dup2(int oldfd, int newfd) {
  int fd = dup2(oldfd, newfd);
  if(fd >= 0 && newfd >= 0 && newfd < 3) {
    ps4_closed_stdfds &= ~(1u << newfd);
  }
  return fd;
}

static inline int
ps4_fclose(FILE *f) {
  int fd = fileno(f);
  int r = fclose(f);
  if(r == EOF && errno == EPERM && fd >= 0 && fd < 3) {
    ps4_closed_stdfds |= 1u << fd;
    return 0;
  }
  return r;
}

#define close(fd)       ps4_close(fd)
#define open(...)       ps4_open(__VA_ARGS__)
#define dup(fd)         ps4_dup(fd)
#define dup2(fd, nfd)   ps4_dup2(fd, nfd)
#define fclose(f)       ps4_fclose(f)

/* Busybox is a single binary, and its applets are not installed in PATH on
   the PS4, so a program name that is an applet (e.g. gzip, run by tar) runs
   that applet. Other names are searched in PATH by the SDK's execvp(). */
extern const char bb_busybox_exec_path[];
__attribute__((weak)) int find_applet_by_name(const char *name);

__attribute__((weak)) int ps4_execvp(const char *file, char *const argv[]);
__attribute__((weak)) int
ps4_execvp(const char *file, char *const argv[]) {
  if(file && !strchr(file, '/') &&
     find_applet_by_name && find_applet_by_name(file) >= 0) {
    return execv(bb_busybox_exec_path, argv);
  }
  return execvp(file, argv);
}

__attribute__((weak)) int ps4_execlp(const char *file, const char *arg, ...);
__attribute__((weak)) int
ps4_execlp(const char *file, const char *arg, ...) {
  const char *argv[256];
  va_list ap;
  int i = 0;

  argv[i++] = arg;
  va_start(ap, arg);
  while(arg && i < 256) {
    arg = va_arg(ap, const char *);
    argv[i++] = arg;
  }
  va_end(ap);
  if(arg) {
    errno = E2BIG;
    return -1;
  }
  return ps4_execvp(file, (char *const *)argv);
}

#define execvp(file, argv) ps4_execvp(file, argv)
#define execlp(...)        ps4_execlp(__VA_ARGS__)

#endif /* __ASSEMBLER__ */
