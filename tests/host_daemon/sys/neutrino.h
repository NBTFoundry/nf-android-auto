/* SPDX-License-Identifier: MPL-2.0 */
/* Copyright (c) 2026 NBTFoundry */
/* The host's stand-in for QNX's <sys/neutrino.h>, as src/video_manager.cpp
 * uses it: mdev (CarPlay's renderer) is never reached here (Makefile, "Host:
 * the adapter and the real daemon"). */
#ifndef NF_AA_HOST_NEUTRINO_H
#define NF_AA_HOST_NEUTRINO_H

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

typedef struct {
  void* iov_base;
  size_t iov_len;
} iov_t;
#define SETIOV(iov, base, len) ((iov)->iov_base = (void*)(base), (iov)->iov_len = (len))
#define _NTO_TIMEOUT_SEND 0x2u
#define _NTO_TIMEOUT_REPLY 0x4u

static inline int TimerTimeout(clockid_t, int, const void*, const uint64_t*, uint64_t*) {
  return 0;
}
static inline int MsgSendvs_r(int, const iov_t*, int, void*, int) {
  return -ENOSYS;
}

#endif
