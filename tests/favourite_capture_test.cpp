// SPDX-License-Identifier: MPL-2.0
// Seam S24 on a host: the favourites strip's LayerManagerControl commands answered by NBT Manager's `capture`
// channel (favcap::command over the SDK's nbt::app::Capture, a socket pair standing for NBT_CAPTURE_FD and a thread
// for the manager). The panel size, QNX Screen's on the car (S21), is the test's.
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

#include <string>

#include "favourite_capture.hpp"
#include "nbt/capture_wire.h"

namespace nbt {
void carProfileDisplaySize(int& w, int& h) {
  w = 1280;
  h = 480;
}
}  // namespace nbt

namespace {

int failures = 0;

void check(bool ok, const char* what) {
  if (!ok) {
    fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
  }
}

const char kCopy[] = "BM a copy of iDrive's bar";

struct Host {
  int fd;
  int bars[8];       // each BAR's argument, in order
  unsigned barCount;
  unsigned barAnswer;   // NBT_CAPTURE_OK or another answer
  char copyPath[64];
};

void answer(int fd, uint8_t kind, uint8_t argument, int passed) {
  uint8_t data[NBT_CAPTURE_WIRE_SIZE];
  nbt_capture_wire_encode(kind, argument, data, sizeof(data));
  struct iovec io = {data, sizeof(data)};
  struct msghdr m;
  memset(&m, 0, sizeof(m));
  m.msg_iov = &io;
  m.msg_iovlen = 1;
  char room[CMSG_SPACE(sizeof(int))];
  if (passed >= 0) {
    memset(room, 0, sizeof(room));
    m.msg_control = room;
    m.msg_controllen = sizeof(room);
    struct cmsghdr* c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(c), &passed, sizeof(int));
  }
  sendmsg(fd, &m, 0);
}

// The manager's side: a copy of kCopy for COPY, its answer for BAR; ends when the daemon's end closes.
void* host(void* arg) {
  Host* h = static_cast<Host*>(arg);
  for (;;) {
    uint8_t data[16];
    const ssize_t got = recv(h->fd, data, sizeof(data), 0);
    if (got <= 0) break;
    nbt_capture_datagram d;
    if (nbt_capture_wire_decode(data, static_cast<size_t>(got), &d)) {
      answer(h->fd, NBT_CAPTURE_COPIED, NBT_CAPTURE_MALFORMED, -1);
    } else if (d.kind == NBT_CAPTURE_COPY) {
      const int out = open(h->copyPath, O_RDWR | O_CREAT | O_TRUNC, 0600);
      if (write(out, kCopy, sizeof(kCopy) - 1) != (ssize_t)(sizeof(kCopy) - 1)) break;
      close(out);
      const int in = open(h->copyPath, O_RDONLY);
      unlink(h->copyPath);
      answer(h->fd, NBT_CAPTURE_COPIED, NBT_CAPTURE_OK, in);
      close(in);
    } else if (d.kind == NBT_CAPTURE_BAR) {
      if (h->barCount < 8) h->bars[h->barCount++] = d.argument;
      answer(h->fd, NBT_CAPTURE_BAR_SET, static_cast<uint8_t>(h->barAnswer), -1);
    }
  }
  return NULL;
}

std::string contents(const char* path) {
  std::string s;
  FILE* f = fopen(path, "rb");
  if (!f) return s;
  char block[256];
  size_t n;
  while ((n = fread(block, 1, sizeof(block), f)) > 0) s.append(block, n);
  fclose(f);
  return s;
}

}  // namespace

int main() {
  using namespace nbt;
  unsetenv("NBT_CAPTURE_FD");
  int w = 0, h = 0;
  check(!favcap::managed(), "no NBT_CAPTURE_FD: LayerManagerControl as before");
  check(!favcap::start(&w, &h), "no channel: no strip");

  int pair[2];
  if (socketpair(AF_UNIX, SOCK_DGRAM, 0, pair)) return 1;
  char fd[8];
  snprintf(fd, sizeof(fd), "%d", pair[1]);
  setenv("NBT_CAPTURE_FD", fd, 1);
  Host manager;
  memset(&manager, 0, sizeof(manager));
  manager.fd = pair[0];
  manager.barAnswer = NBT_CAPTURE_OK;
  snprintf(manager.copyPath, sizeof(manager.copyPath), "/tmp/nbt-favcap-host-%d", (int)getpid());
  pthread_t thread;
  pthread_create(&thread, NULL, host, &manager);

  check(favcap::managed(), "NBT_CAPTURE_FD given: managed");
  check(favcap::start(&w, &h) && w == 1280 && h == 480, "started with Screen's panel size");

  const char* show[] = {"-", "set", "surface", "1283", "visibility", "1", NULL};
  const char* hide[] = {"-", "set", "surface", "1283", "visibility", "0", NULL};
  check(favcap::command(show) == 0, "visibility 1 done");
  check(favcap::command(hide) == 0, "visibility 0 done");
  check(manager.barCount == 2 && manager.bars[0] == 1 && manager.bars[1] == 0, "BAR 1 then BAR 0 asked");

  char path[64];
  snprintf(path, sizeof(path), "/tmp/nbt-favcap-frame-%d.bmp", (int)getpid());
  const char* dump[] = {"-", "dump", "surface", "256", "to", path, NULL};
  check(favcap::command(dump) == 0, "dump done");
  check(contents(path) == kCopy, "the manager's copy written where the overlay reads it");
  unlink(path);

  const char* other[] = {"-", "get", "surface", "1283", NULL};
  const char* wrong[] = {"-", "set", "surface", "1282", "visibility", "1", NULL};
  check(favcap::command(other) == -1, "other commands refused");
  check(favcap::command(wrong) == -1, "other surfaces refused");
  check(manager.barCount == 2, "nothing asked for them");

  manager.barAnswer = NBT_CAPTURE_UNAVAILABLE;
  check(favcap::command(show) == 1, "visibility refused by the manager: not done");
  check(!favcap::bar(true), "bar() false then");

  shutdown(pair[0], SHUT_RDWR);   // ends the manager's thread
  pthread_join(thread, NULL);
  close(pair[0]);
  if (failures) return 1;
  puts("favourite_capture_test: OK");
  return 0;
}
