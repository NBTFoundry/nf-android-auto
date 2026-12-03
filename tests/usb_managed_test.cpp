// SPDX-License-Identifier: MPL-2.0
// Seam S16 on a host: NBT-AAD's UsbDirect with NBT_ACCESSORY_FD goes through
// NBT Manager's `accessory` channel (here a fake manager on a socketpair): the
// identity, the accessories it tells, the switch, a link's reads in order,
// writes, the end of receiving, a reset. Without NBT_ACCESSORY_FD it is
// NBT-AAD's own io-usb path (which finds no io-usb on a desktop). (This file is
// ours; it links NBT-AAD's PolyForm NC usb_direct.cpp only in this test.)
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "nbt/accessory_wire.h"
#include "usb_aoap.hpp"
#include "usb_direct.hpp"

namespace {

int g_failures = 0;
#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                                   \
    }                                                                 \
  } while (0)

bool take(int fd, uint8_t* data, size_t size) {
  while (size) {
    const ssize_t n = recv(fd, data, size, 0);
    if (n <= 0) return false;
    data += n;
    size -= static_cast<size_t>(n);
  }
  return true;
}

void tell(int fd, uint8_t kind, uint8_t link, uint8_t argument, uint32_t value, const void* body = NULL,
          size_t size = 0) {
  static uint8_t out[NBT_ACCESSORY_FRAME_MAX];
  const int n = nbt_accessory_wire_encode(kind, link, argument, value, static_cast<const uint8_t*>(body), size,
                                          out, sizeof(out));
  CHECK(n > 0 && send(fd, out, static_cast<size_t>(n), 0) == n);
}

void tell_text(int fd, uint8_t kind, uint8_t link, uint8_t argument, uint32_t value, const char* text) {
  tell(fd, kind, link, argument, value, text, strlen(text));
}

struct Manager {
  int fd;
  std::string manufacturer, model;
  uint32_t switch_age_ms;
  int resets;
};

void* manager_main(void* arg) {
  Manager* m = static_cast<Manager*>(arg);
  const uint8_t none = NBT_ACCESSORY_NO_LINK;
  static uint8_t frame[NBT_ACCESSORY_FRAME_MAX];
  for (;;) {
    uint8_t head[4];
    if (!take(m->fd, head, 4)) break;
    const long size = nbt_accessory_wire_size(head);
    nbt_accessory_frame f;
    if (size < 0 || !take(m->fd, frame, static_cast<size_t>(size)) ||
        nbt_accessory_wire_decode(frame, static_cast<size_t>(size), &f)) {
      break;
    }
    const std::string body(reinterpret_cast<const char*>(f.body), f.size);
    switch (f.kind) {
      case NBT_ACCESSORY_HELLO: {
        const char* fields[NBT_ACCESSORY_FIELDS];
        CHECK(!nbt_accessory_identity_parse(f.body, f.size, fields));
        m->manufacturer = fields[0];
        m->model = fields[1];
        const uint8_t flags = NBT_ACCESSORY_DRIVER_CLAIMED;
        tell(m->fd, NBT_ACCESSORY_READY, none, NBT_ACCESSORY_OK, f.value, &flags, 1);
        tell_text(m->fd, NBT_ACCESSORY_PLUGGED, none, 1, 0x18d12d01, "usb1.5.1");
        break;
      }
      case NBT_ACCESSORY_SWITCH:
        m->switch_age_ms = f.value;
        tell(m->fd, NBT_ACCESSORY_SWITCHED, none, NBT_ACCESSORY_OK, 1);
        break;
      case NBT_ACCESSORY_OPEN:
        tell(m->fd, NBT_ACCESSORY_OPENED, f.link, body == "usb1.5.1" ? NBT_ACCESSORY_OK : NBT_ACCESSORY_NO_DEVICE, 0);
        break;
      case NBT_ACCESSORY_RECEIVE:
        tell_text(m->fd, NBT_ACCESSORY_DATA, f.link, 0, 0, "one");
        tell_text(m->fd, NBT_ACCESSORY_DATA, f.link, 0, 1, "two");
        break;
      case NBT_ACCESSORY_WRITE:
        tell(m->fd, NBT_ACCESSORY_WRITTEN, f.link, body == "fail" ? NBT_ACCESSORY_IO : NBT_ACCESSORY_OK, 0);
        if (body == "end") {
          tell_text(m->fd, NBT_ACCESSORY_ENDED, f.link, NBT_ACCESSORY_IO, 0, "a USB read failed");
        } else if (body != "fail") {
          tell(m->fd, NBT_ACCESSORY_DATA, f.link, 0, 2, f.body, f.size);
        }
        break;
      case NBT_ACCESSORY_CLOSE:
        tell(m->fd, NBT_ACCESSORY_CLOSED, f.link, NBT_ACCESSORY_OK, 0);
        break;
      case NBT_ACCESSORY_RESET:
        ++m->resets;
        tell(m->fd, NBT_ACCESSORY_RESET_DONE, none, NBT_ACCESSORY_OK, 0, f.body, f.size);
        break;
      default:
        break;
    }
  }
  return NULL;
}

struct Reads {
  pthread_mutex_t mutex;
  std::vector<std::string> seen;  // the bytes of each read, "END" when receiving ended
};

bool on_read(const uint8_t* data, size_t n, void* user) {
  Reads* r = static_cast<Reads*>(user);
  pthread_mutex_lock(&r->mutex);
  r->seen.push_back(data ? std::string(reinterpret_cast<const char*>(data), n) : std::string("END"));
  pthread_mutex_unlock(&r->mutex);
  return true;
}

bool reads_reach(Reads* r, size_t count) {
  for (int tries = 0; tries < 200; ++tries) {
    pthread_mutex_lock(&r->mutex);
    const bool done = r->seen.size() >= count;
    pthread_mutex_unlock(&r->mutex);
    if (done) return true;
    usleep(5000);
  }
  return false;
}

/* Without NBT_ACCESSORY_FD: NBT-AAD's own path, no io-usb here. */
int unmanaged() {
  unsetenv("NBT_ACCESSORY_FD");
  nbt::UsbDirect direct;
  CHECK(!direct.start());
  CHECK(direct.accessories(0).empty());
  CHECK(direct.open("usb1.5.1") == NULL);
  return g_failures;
}

}  // namespace

int main() {
  const pid_t child = fork();
  if (child == 0) _exit(unmanaged());
  int status = 0;
  CHECK(child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);

  int pair[2];
  CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
  char number[16];
  snprintf(number, sizeof(number), "%d", pair[0]);
  setenv("NBT_ACCESSORY_FD", number, 1);
  Manager manager;
  manager.fd = pair[1];
  manager.switch_age_ms = 0;
  manager.resets = 0;
  pthread_t thread;
  CHECK(pthread_create(&thread, NULL, manager_main, &manager) == 0);
  pthread_detach(thread);

  nbt::UsbDirect direct;
  CHECK(direct.start());
  CHECK(manager.manufacturer == "Android" && manager.model == "Android Auto");
  CHECK(direct.claimAoapDriver() && direct.stopAoapDriver() == 0);
  std::vector<std::string> keys;
  for (int tries = 0; tries < 200 && keys.empty(); ++tries) {
    keys = direct.accessories(2.0);  // the manager has waited out iDrive's driver already
    if (keys.empty()) usleep(5000);
  }
  CHECK(keys.size() == 1 && keys[0] == "usb1.5.1");
  CHECK(direct.takePresentAtStart("usb1.5.1") && !direct.takePresentAtStart("usb1.5.1"));
  nbt::aoap::Identity id;
  nbt::aoap::fillIdentity(id);
  direct.noteSwitchSent();
  CHECK(direct.switchPhones(id, 3.0) == 1 && manager.switch_age_ms == 3000);
  CHECK(direct.open("usb9.9.9") == NULL);

  Reads reads;
  pthread_mutex_init(&reads.mutex, NULL);
  nbt::UsbDirectLink* link = direct.open("usb1.5.1");
  CHECK(link != NULL);
  if (link) {
    CHECK(link->startRx(on_read, &reads) && reads_reach(&reads, 2));
    CHECK(link->write(reinterpret_cast<const uint8_t*>("hello"), 5) && reads_reach(&reads, 3));
    CHECK(!link->write(reinterpret_cast<const uint8_t*>("fail"), 4));
    CHECK(link->write(reinterpret_cast<const uint8_t*>("end"), 3) && reads_reach(&reads, 4));
    CHECK(!strcmp(link->why(), "a USB read failed"));
    link->abort();
    link->close();  // deletes it; no callback after it
  }
  pthread_mutex_lock(&reads.mutex);
  CHECK(reads.seen.size() == 4 && reads.seen[0] == "one" && reads.seen[1] == "two" && reads.seen[2] == "hello" &&
        reads.seen[3] == "END");
  pthread_mutex_unlock(&reads.mutex);
  CHECK(direct.resetDevice("usb1.5.1") && manager.resets == 1);
  CHECK(direct.open("usb1.5.1") != NULL);  // the link closed above is free again
  direct.stop();

  if (g_failures) {
    fprintf(stderr, "usb managed test: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("usb managed test: OK\n");
  return 0;
}
