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

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>

#include <sys/ioctl.h>
#include <sys/wait.h>

#include <libssh/callbacks.h>
#include <libssh/server.h>
#include <libssh/sftp.h>
#include <libssh/sftpserver.h>

#include "log.h"
#include "sshsrv.h"
#include "shell.h"
#include "sys.h"


#define BUF_SIZE 0x1000
#define DRAIN_MAX 0x1000000
#define SESSION_END (SSH_CLOSED | SSH_CLOSED_ERROR)


/**
 * Keep track of the state of spawned processes.
 **/
typedef struct channel_ctx {
    pid_t pid;
  struct {
    socket_t master;
    socket_t slave;
  } pty;
  struct {
    socket_t stdin;
    socket_t stdout;
    socket_t stderr;
  } child;
  struct winsize winsize;
  char term[64];
  sftp_session sftp;
} channel_ctx_t;



/**
 * Execute the given command (or an interactive shell if cmd is NULL) in
 * the current (child) process. Never returns.
 **/
static void
sshsrv_exec(channel_ctx_t *cctx, const char* cmd) {
  if(cctx->term[0]) {
    setenv("TERM", cctx->term, 1);
  }

  shell_exec(cmd);
  LOG_PERROR("shell_exec");
  _exit(127);
}


/**
 * Spawn a new process and attach to a pty, then execute the given command.
 **/
static int
sshsrv_spawn_pty(channel_ctx_t *cctx, const char* cmd) {
  /* don't let the child inherit (and later emit) buffered log output */
  fflush(0);

  switch((cctx->pid=sys_fork())) {
  case -1:
    LOG_PERROR("sys_fork");
    if(close(cctx->pty.master)) {
      LOG_PERROR("close");
    }
    if(close(cctx->pty.slave)) {
      LOG_PERROR("close");
    }
    return SSH_ERROR;

  case 0:
    if(close(cctx->pty.master)) {
      LOG_PERROR("close");
      exit(EXIT_FAILURE);
    }
    if(sys_login_tty(cctx->pty.slave)) {
      LOG_PERROR("sys_login_tty");
      exit(EXIT_FAILURE);
    }

    sshsrv_exec(cctx, cmd);

  default:
    if(close(cctx->pty.slave)) {
      LOG_PERROR("close");
      if(close(cctx->pty.master)) {
	LOG_PERROR("close");
      }
      return SSH_ERROR;
    }
    cctx->child.stdin  = cctx->pty.master;
    cctx->child.stdout = cctx->pty.master;
  }

  return SSH_OK;
}


/**
 * Spawn a new process without attaching to a pty, then execute the given command.
 **/
static int
sshsrv_spawn_nopty(channel_ctx_t *cctx, const char* cmd) {
  int in[2] = {-1, -1};
  int out[2] = {-1, -1};
  int err[2] = {-1, -1};
  pid_t pid = -1;

  /* don't let the child inherit (and later emit) buffered log output */
  fflush(0);

  if(pipe(in)) {
    LOG_PERROR("pipe");

  } else if(pipe(out)) {
    LOG_PERROR("pipe");

  } else if(pipe(err)) {
    LOG_PERROR("pipe");

  } else if((pid=sys_fork()) < 0) {
    LOG_PERROR("sys_fork");

  } else if(!pid) {
    if(close(in[1])) {
      LOG_PERROR("close");
      exit(EXIT_FAILURE);
    }
    if(close(out[0])) {
      LOG_PERROR("close");
      exit(EXIT_FAILURE);
    }
    if(close(err[0])) {
      LOG_PERROR("close");
      exit(EXIT_FAILURE);
    }

    if(dup2(in[0], STDIN_FILENO) < 0) {
      LOG_PERROR("dup2");
      exit(EXIT_FAILURE);
    }
    if(dup2(out[1], STDOUT_FILENO) < 0) {
      LOG_PERROR("dup2");
      exit(EXIT_FAILURE);
    }
    if(dup2(err[1], STDERR_FILENO) < 0) {
      LOG_PERROR("dup2");
      exit(EXIT_FAILURE);
    }

    if(close(in[0])) {
      LOG_PERROR("close");
      exit(EXIT_FAILURE);
    }
    if(close(out[1])) {
      LOG_PERROR("close");
      exit(EXIT_FAILURE);
    }
    if(close(err[1])) {
      LOG_PERROR("close");
      exit(EXIT_FAILURE);
    }

    sshsrv_exec(cctx, cmd);

  } else if(pid > 0) {
    if(close(in[0])) {
      LOG_PERROR("close");
    }
    if(close(out[1])) {
      LOG_PERROR("close");
    }
    if(close(err[1])) {
      LOG_PERROR("close");
    }

    cctx->pid = pid;
    cctx->child.stdin = in[1];
    cctx->child.stdout = out[0];
    cctx->child.stderr = err[0];

    return SSH_OK;
  }

  if(in[0] != -1) {
    if(close(in[0])) {
      LOG_PERROR("close");
    }
  }
  if(in[1] != -1) {
    if(close(in[1])) {
      LOG_PERROR("close");
    }
  }
  if(out[0] != -1) {
    if(close(out[0])) {
      LOG_PERROR("close");
    }
  }
  if(out[1] != -1) {
    if(close(out[1])) {
      LOG_PERROR("close");
    }
  }
  if(err[0] != -1) {
    if(close(err[0])) {
      LOG_PERROR("close");
    }
  }
  if(err[1] != -1) {
    if(close(err[1])) {
      LOG_PERROR("close");
    }
  }

  return SSH_ERROR;
}


/**
 * When a spawned process emits data to stdout, pass it along to the ssh channel.
 **/
static int
sshsrv_on_child_stdout(socket_t fd, int revents, void *ctx) {
  ssh_channel ch = (ssh_channel)ctx;
  char buf[BUF_SIZE];
  int n = -1;

  if(ch && (revents & POLLIN)) {
    if((n=read(fd, buf, BUF_SIZE)) > 0) {
      if(ssh_channel_write(ch, buf, n) == SSH_ERROR) {
	return -1;
      }
    }
  }

  return n;
}


/**
 * When a spawned process emits data to stderr, pass it along to the ssh channel.
 **/
static int
sshsrv_on_child_stderr(socket_t fd, int revents, void *ctx) {
  ssh_channel ch = (ssh_channel)ctx;
  char buf[BUF_SIZE];
  int n = -1;

  if(ch && (revents & POLLIN)) {
    if((n=read(fd, buf, BUF_SIZE)) > 0) {
      if(ssh_channel_write_stderr(ch, buf, n) == SSH_ERROR) {
	return -1;
      }
    }
  }

  return n;
}


/**
 *
 **/
static int
sshsrv_on_data_request(ssh_session ses, ssh_channel ch, void *data, uint32_t len,
		      int is_stderr, void *ctx) {
  channel_ctx_t* cctx = (channel_ctx_t*)ctx;
  int n;

  if(cctx->sftp) {
    return sftp_channel_default_data_callback(ses, ch, data, len, is_stderr,
					      &cctx->sftp);
  }

  if(!len || cctx->pid < 1 || kill(cctx->pid, 0) < 0) {
    return 0;
  }

  // stdin has been closed, drop the data
  if(cctx->child.stdin == -1) {
    return len;
  }

  if((n=write(cctx->child.stdin, (char *)data, len)) < 0) {
    LOG_PERROR("write");
  }

  return n;
}


/**
 *
 **/
static void
sshsrv_on_eof(ssh_session ses, ssh_channel ch, void *ctx) {
  channel_ctx_t* cctx = (channel_ctx_t*)ctx;

  if(cctx->child.stdin == -1 || cctx->child.stdin == cctx->child.stdout) {
    return;
  }

  if(close(cctx->child.stdin)) {
    LOG_PERROR("close");
  }
  cctx->child.stdin = -1;
}


/**
 *
 **/
static int
sshsrv_on_pty_request(ssh_session ses, ssh_channel ch, const char *term,
		     int cols, int rows, int py, int px, void *ctx) {
  channel_ctx_t* cctx = (channel_ctx_t*)ctx;

  cctx->winsize.ws_row    = rows;
  cctx->winsize.ws_col    = cols;
  cctx->winsize.ws_xpixel = px;
  cctx->winsize.ws_ypixel = py;

  if(term) {
    snprintf(cctx->term, sizeof(cctx->term), "%s", term);
  }

  if(sys_openpty(&cctx->pty.master, &cctx->pty.slave, 0, 0, &cctx->winsize)) {
    LOG_PERROR("sys_openpty");
    return SSH_ERROR;
  }

  return SSH_OK;
}


/**
 *
 **/
static int
sshsrv_on_pty_resize(ssh_session ses, ssh_channel ch, int cols, int rows,
		    int py, int px, void *ctx) {
  channel_ctx_t* cctx = (channel_ctx_t*)ctx;

  cctx->winsize.ws_row    = rows;
  cctx->winsize.ws_col    = cols;
  cctx->winsize.ws_xpixel = px;
  cctx->winsize.ws_ypixel = py;

  if(ioctl(cctx->pty.master, TIOCSWINSZ, &cctx->winsize)) {
    LOG_PERROR("ioctl");
    return SSH_ERROR;
  }

  return SSH_OK;
}


/**
 *
 **/
static int
sshsrv_on_shell_request(ssh_session ses, ssh_channel ch, void *ctx) {
  channel_ctx_t* cctx = (channel_ctx_t*)ctx;

  if(cctx->pid > 0) {
    return SSH_ERROR;
  }

  if(cctx->pty.master != -1 && cctx->pty.slave != -1) {
    return sshsrv_spawn_pty(cctx, 0);
  }

  return sshsrv_spawn_nopty(cctx, 0);
}


/**
 *
 **/
static int
sshsrv_on_exec_request(ssh_session ses, ssh_channel ch, const char *cmd,
		      void *ctx) {
  channel_ctx_t* cctx = (channel_ctx_t*)ctx;

  if(cctx->pid > 0) {
    return SSH_ERROR;
  }

  if(cctx->pty.master != -1 && cctx->pty.slave != -1) {
    return sshsrv_spawn_pty(cctx, cmd);
  }

  return sshsrv_spawn_nopty(cctx, cmd);
}


/**
 *
 **/
static int
sshsrv_on_subsys_request(ssh_session ses, ssh_channel ch, const char *subsys,
			void *ctx) {
  channel_ctx_t* cctx = (channel_ctx_t*)ctx;

  if(!strcmp(subsys, "sftp")) {
    return sftp_channel_default_subsystem_request(ses, ch, subsys, &cctx->sftp);
  }

  return SSH_ERROR;
}


/**
 *
 **/
static int
sshsrv_on_server_pw_auth(ssh_session ses, const char *user, const char *pass,
			void *ctx) {
  return SSH_AUTH_SUCCESS;
}


/**
 *
 **/
static int
sshsrv_on_server_pk_auth(ssh_session ses, const char *user,
			struct ssh_key_struct *pk, char sigstate, void *ctx) {
  return SSH_AUTH_SUCCESS;
}


/**
 *
 **/
static int
sshsrv_on_server_no_auth(ssh_session ses, const char *user, void *ctx) {
  return SSH_AUTH_SUCCESS;
}


/**
 *
 **/
static ssh_channel
sshsrv_on_server_ch_open(ssh_session ses, void *ctx) {
  ssh_channel* ch = (ssh_channel*)ctx;

  *ch = ssh_channel_new(ses);

  return *ch;
}


/**
 *
 **/
static void
sshsrv_serve_sftp_channel(ssh_event evt, ssh_channel ch, channel_ctx_t* cctx) {
  while(ssh_channel_is_open(ch)) {
    if(ssh_event_dopoll(evt, -1) == SSH_ERROR) {
      break;
    }
  }
}


/**
 *
 **/
static void
sshsrv_drain(socket_t fd, ssh_channel ch, int is_stderr) {
  char buf[BUF_SIZE];
  size_t total = 0;
  ssize_t n;
  int flags;

  if((flags=fcntl(fd, F_GETFL)) == -1 ||
     fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) {
    LOG_PERROR("fcntl");
    return;
  }

  while(total < DRAIN_MAX && (n=read(fd, buf, sizeof(buf))) > 0) {
    if(is_stderr) {
      n = ssh_channel_write_stderr(ch, buf, n);
    } else {
      n = ssh_channel_write(ch, buf, n);
    }
    if(n == SSH_ERROR) {
      return;
    }
    total += n;
  }
}


/**
 *
 **/
static void
sshsrv_serve_child_channel(ssh_event evt, ssh_channel ch, channel_ctx_t* cctx) {
  int status = 0;
  pid_t res = 0;

  if(cctx->child.stdout != -1) {
    if(ssh_event_add_fd(evt, cctx->child.stdout, POLLIN,
			sshsrv_on_child_stdout, ch) != SSH_OK) {
      fprintf(stderr, "Failed to register stdout to poll context\n");
      ssh_channel_close(ch);
    }
  }

  if(cctx->child.stderr != -1){
    if (ssh_event_add_fd(evt, cctx->child.stderr, POLLIN,
			 sshsrv_on_child_stderr, ch) != SSH_OK) {
      fprintf(stderr, "Failed to register stderr to poll context\n");
      ssh_channel_close(ch);
    }
  }

  while(ssh_channel_is_open(ch)) {
    if(ssh_event_dopoll(evt, -1) == SSH_ERROR) {
      break;
    }

    if((res=waitpid(cctx->pid, &status, WNOHANG))) {
      break;
    }
  }

  /*
   * Unregister before closing. With a pty, stdin and stdout are the same
   * fd (the pty master), and a closed fd left in the event makes every
   * later ssh_event_dopoll() fail at once.
   */
  if(cctx->child.stdout != -1) {
    ssh_event_remove_fd(evt, cctx->child.stdout);
  }
  if(cctx->child.stderr != -1) {
    ssh_event_remove_fd(evt, cctx->child.stderr);
  }

  if(ssh_channel_is_open(ch)) {
    if(cctx->child.stdout != -1) {
      sshsrv_drain(cctx->child.stdout, ch, 0);
    }
    if(cctx->child.stderr != -1) {
      sshsrv_drain(cctx->child.stderr, ch, 1);
    }
  }

  if(cctx->child.stdin != -1) {
    if(close(cctx->child.stdin)) {
      LOG_PERROR("close");
    }
  }
  if(cctx->child.stdout != -1 && cctx->child.stdout != cctx->child.stdin) {
    if(close(cctx->child.stdout)) {
      LOG_PERROR("close");
    }
  }
  if(cctx->child.stderr != -1 && cctx->child.stdout != cctx->child.stderr) {
    if(close(cctx->child.stderr)) {
      LOG_PERROR("close");
    }
  }

  /*
   * The loop above may end before the child has been reaped, e.g. when
   * the pty master reports EIO because the child just exited. With its
   * stdio now closed, give the child a moment to exit on its own (SIGHUP
   * from the pty, SIGPIPE from the pipes), then kill it. Either way, reap
   * it so that no zombie is left behind.
   */
  for(int i=0; !res && i<10; i++) {
    if(!(res=waitpid(cctx->pid, &status, WNOHANG))) {
      usleep(100000);
    }
  }
  if(!res) {
    kill(cctx->pid, SIGKILL);
    res = waitpid(cctx->pid, &status, 0);
  }

  if(res == cctx->pid && WIFEXITED(status)) {
    ssh_channel_request_send_exit_status(ch, WEXITSTATUS(status));
  }
}


/**
 *
 **/
static void
sshsrv_serve_session(ssh_event evt, ssh_session ses) {
  struct ssh_server_callbacks_struct srv_cb = {0};
  struct ssh_channel_callbacks_struct ch_cb = {0};
  channel_ctx_t cctx = {0};
  ssh_channel ch = 0;

  ssh_callbacks_init(&srv_cb);
  srv_cb.userdata                              = &ch;
  srv_cb.auth_none_function                    = sshsrv_on_server_no_auth;
  srv_cb.auth_password_function                = sshsrv_on_server_pw_auth;
  srv_cb.auth_pubkey_function                  = sshsrv_on_server_pk_auth;
  srv_cb.channel_open_request_session_function = sshsrv_on_server_ch_open;
  ssh_set_server_callbacks(ses, &srv_cb);

  cctx.pid           = 0;
  cctx.sftp          = 0;
  cctx.pty.master   = -1;
  cctx.pty.slave    = -1;
  cctx.child.stdin  = -1;
  cctx.child.stdout = -1;
  cctx.child.stderr = -1;

  ssh_callbacks_init(&ch_cb);
  ch_cb.userdata                           = &cctx;
  ch_cb.channel_pty_request_function       = sshsrv_on_pty_request;
  ch_cb.channel_pty_window_change_function = sshsrv_on_pty_resize;
  ch_cb.channel_shell_request_function     = sshsrv_on_shell_request;
  ch_cb.channel_exec_request_function      = sshsrv_on_exec_request;
  ch_cb.channel_data_function              = sshsrv_on_data_request;
  ch_cb.channel_eof_function               = sshsrv_on_eof;
  ch_cb.channel_subsystem_request_function = sshsrv_on_subsys_request;

  if(ssh_handle_key_exchange(ses) != SSH_OK) {
    LOG_STDERR("ssh_handle_key_exchange: %s\n", ssh_get_error(ses));
    return;
  }

  // authenticate
  ssh_event_add_session(evt, ses);
  ssh_set_auth_methods(ses, SSH_AUTH_METHOD_NONE | SSH_AUTH_METHOD_PASSWORD |
		       SSH_AUTH_METHOD_PUBLICKEY);
  while(!ch) {
    if(ssh_event_dopoll(evt, 100) == SSH_ERROR) {
      LOG_STDERR("ssh_event_dopoll: %s\n", ssh_get_error(ses));
      return;
    }
    if(ssh_get_status(ses) & SESSION_END) {
      return;
    }
  }

  ssh_set_channel_callbacks(ch, &ch_cb);
  while(!cctx.pid && !cctx.sftp) {
    if(ssh_event_dopoll(evt, -1) == SSH_ERROR) {
      ssh_channel_close(ch);
      break;
    }
    if(!ssh_channel_is_open(ch) || (ssh_get_status(ses) & SESSION_END)) {
      break;
    }
  }

  // the client went away before asking for a command
  if(!cctx.pid && !cctx.sftp) {
    if(cctx.pty.master != -1 && close(cctx.pty.master)) {
      LOG_PERROR("close");
    }
    if(cctx.pty.slave != -1 && close(cctx.pty.slave)) {
      LOG_PERROR("close");
    }
    return;
  }

  if(cctx.sftp) {
    sshsrv_serve_sftp_channel(evt, ch, &cctx);
    return;
  } else {
    sshsrv_serve_child_channel(evt, ch, &cctx);
  }

  if(ssh_channel_is_open(ch)) {
    ssh_channel_send_eof(ch);
    ssh_channel_close(ch);
  }

  for (int i=0; i<50; i++) {
    if(ssh_get_status(ses) & SSH_CLOSED) {
      return;
    }
    if(ssh_get_status(ses) & SSH_CLOSED_ERROR) {
      return;
    }
    ssh_event_dopoll(evt, 100);
  }
}


/**
 *
 **/
static void*
sshsrv_on_session_thread(void* arg) {
  ssh_session ses = (ssh_session)arg;
  ssh_event evt;

  if((evt=ssh_event_new())) {
    sshsrv_serve_session(evt, ses);
    ssh_event_free(evt);
  } else {
    LOG_PERROR("ssh_event_new");
  }

  ssh_disconnect(ses);
  ssh_free(ses);

  return 0;
}


/**
 *
 **/
int
sshsrv_serve(const char* bind_addr, const char* bind_port,
	    const char* host_rsa_key) {
  ssh_session ses;
  ssh_bind bnd;
  pthread_t trd;
  ssh_key key;
  int err;

  if((err=ssh_init()) < 0) {
    LOG_STDERR("ssh_init: %d\n", err);
    return -1;
  }

  if((err=ssh_pki_import_privkey_base64(host_rsa_key, 0,
    0, 0, &key)) != SSH_OK) {
    LOG_STDERR("ssh_pki_import_privkey_base64: %d\n", err);
    return -1;
  }

  if(!((bnd=ssh_bind_new()))) {
    LOG_PERROR("ssh_bind_new");
    return -1;
  }

  ssh_bind_options_set(bnd, SSH_BIND_OPTIONS_BINDADDR, bind_addr);
  ssh_bind_options_set(bnd, SSH_BIND_OPTIONS_BINDPORT_STR, bind_port);
  ssh_bind_options_set(bnd, SSH_BIND_OPTIONS_HOSTKEY, "ssh-rsa");
  ssh_bind_options_set(bnd, SSH_BIND_OPTIONS_IMPORT_KEY, key);

  if(ssh_bind_listen(bnd) < 0) {
    LOG_STDERR("ssh_bind_listen: %s\n", ssh_get_error(bnd));
    return -1;
  }

  while(1) {
    if(!((ses=ssh_new()))) {
      LOG_PERROR("ssh_new");
      break;

    }

    if(ssh_bind_accept(bnd, ses) == SSH_ERROR) {
      LOG_STDERR("ssh_bind_accept: %s\n", ssh_get_error(bnd));
      ssh_disconnect(ses);
      ssh_free(ses);
      break;
    }

    if(pthread_create(&trd, NULL, sshsrv_on_session_thread, ses)) {
      LOG_PERROR("pthread_create");
      ssh_disconnect(ses);
      ssh_free(ses);
      break;
    }

    pthread_detach(trd);
  }

  ssh_bind_free(bnd);
  ssh_finalize();

  return 0;
}
