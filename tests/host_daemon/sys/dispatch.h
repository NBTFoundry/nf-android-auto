/* SPDX-License-Identifier: MPL-2.0 */
/* Copyright (c) 2026 NBTFoundry */
/* The host's stand-in for QNX's <sys/dispatch.h>: no /dev/name here. */
#ifndef NF_AA_HOST_DISPATCH_H
#define NF_AA_HOST_DISPATCH_H

#include <errno.h>

static inline int name_open(const char*, int) {
  errno = ENOENT;
  return -1;
}
static inline int name_close(int) {
  return 0;
}

#endif
