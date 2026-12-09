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

#pragma once

#include <errno.h>
#include <stdio.h>

#define LOG_PUTS(s) {				\
    puts(s);					\
  }

#define LOG_STDOUT(s, ...) {			\
    fprintf(stdout, s, __VA_ARGS__);		\
  }

#define LOG_STDERR(s, ...) {			\
    fprintf(stderr, s, __VA_ARGS__);		\
  }

#define LOG_PERROR(s) {						\
    fprintf(stderr, "%s:%d:%s: %s\n", __FILE__, __LINE__,	\
	    s, strerror(errno));				\
  }
