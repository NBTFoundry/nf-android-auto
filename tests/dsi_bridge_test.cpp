// SPDX-License-Identifier: MPL-2.0
// Seam S15 on a host: NBT-AAD's DsiClient with NBT_DSI_FD goes through NBT
// Manager's `dsi` channel (here a fake manager on a socketpair): open, the
// attached callback sending from the SDK's thread as NBT-AAD's do, messages
// back with type, id and sequence, detach and attach again, a service the
// manager refuses. Without NBT_DSI_FD it is NBT-AAD's own client (which finds
// no DSI library on a desktop). (This file is ours; it links NBT-AAD's
// PolyForm NC dsi_client.cpp only in this test.)
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <vector>

#include "dsi_client.hpp"
#include "nbt/dsi_wire.h"

namespace {

int g_failures = 0;
#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                                   \
    }                                                                 \
  } while (0)

struct Manager {
  int fd;
  volatile bool stop;
  pthread_mutex_t mutex;
  std::vector<uint32_t> notified, requested;
  std::vector<uint8_t> last_body;
};

void tell(int fd, uint8_t kind, uint8_t client, uint8_t argument, uint32_t id = 0, uint32_t type = 0,
          uint32_t sequence = 0, const uint8_t* body = NULL, size_t size = 0) {
  uint8_t out[NBT_DSI_WIRE_MAX];
  const int n = nbt_dsi_wire_encode(kind, client, argument, id, type, sequence, body, size, out, sizeof(out));
  CHECK(n > 0 && send(fd, out, static_cast<size_t>(n), 0) == n);
}

void* manager_main(void* arg) {
  Manager* m = static_cast<Manager*>(arg);
  static uint8_t data[NBT_DSI_WIRE_MAX + 1];
  uint32_t sequence = 0;
  while (!m->stop) {
    struct pollfd p = {m->fd, POLLIN, 0};
    if (poll(&p, 1, 20) <= 0) continue;
    const ssize_t n = recv(m->fd, data, sizeof(data), 0);
    nbt_dsi_datagram d;
    if (n <= 0 || nbt_dsi_wire_decode(data, static_cast<size_t>(n), &d)) continue;
    if (d.kind == NBT_DSI_OPEN) {
      const bool gap = d.size == 22 && !memcmp(d.body, "BSS_GAP.SGBluetoothGap", 22);
      tell(m->fd, NBT_DSI_OPENED, d.client, gap ? NBT_DSI_OK : NBT_DSI_UNDECLARED);
      if (gap) tell(m->fd, NBT_DSI_ATTACHED, d.client, 0);
    } else if (d.kind == NBT_DSI_NOTIFY) {
      pthread_mutex_lock(&m->mutex);
      m->notified.push_back(d.id);
      pthread_mutex_unlock(&m->mutex);
    } else if (d.kind == NBT_DSI_REQUEST && d.id == 0xdead) {
      tell(m->fd, NBT_DSI_DETACHED, d.client, 0);
      tell(m->fd, NBT_DSI_ATTACHED, d.client, 0);
    } else if (d.kind == NBT_DSI_REQUEST) {
      pthread_mutex_lock(&m->mutex);
      m->requested.push_back(d.id);
      m->last_body.assign(d.body, d.body + d.size);
      pthread_mutex_unlock(&m->mutex);
      tell(m->fd, NBT_DSI_DATA, d.client, 0, 0x80000000u | d.id, 0x101, ++sequence, d.body, d.size);
    }
  }
  return NULL;
}

struct Seen {
  pthread_mutex_t mutex;
  int attached, detached, messages;
  uint32_t type, id, sequence;
  std::vector<uint8_t> body;
};

void on_attached(nbt::DsiClient* c, void* user) {
  Seen* s = static_cast<Seen*>(user);
  pthread_mutex_lock(&s->mutex);
  const int count = ++s->attached;
  pthread_mutex_unlock(&s->mutex);
  if (count == 1) {  // as NBT-AAD's Bluetooth manager: from the callback
    CHECK(c->attached());
    CHECK(c->setNotification(0x80000001u));
    std::vector<uint8_t> p;
    nbt::DsiClient::putString(p, "NBTAAD");
    nbt::DsiClient::putU32(p, 0);
    CHECK(c->sendRequest(0x2e, p));
  }
}

void on_detached(nbt::DsiClient* c, void* user) {
  Seen* s = static_cast<Seen*>(user);
  CHECK(!c->attached());
  pthread_mutex_lock(&s->mutex);
  ++s->detached;
  pthread_mutex_unlock(&s->mutex);
}

void on_data(nbt::DsiClient*, uint32_t type, uint32_t id, uint32_t seq, const uint8_t* payload, uint32_t len,
             void* user) {
  Seen* s = static_cast<Seen*>(user);
  pthread_mutex_lock(&s->mutex);
  ++s->messages;
  s->type = type;
  s->id = id;
  s->sequence = seq;
  s->body.assign(payload, payload + len);
  pthread_mutex_unlock(&s->mutex);
}

bool wait_for(Seen* s, const int* counter, int want) {
  for (int i = 0; i < 200; ++i) {
    pthread_mutex_lock(&s->mutex);
    const bool done = *counter >= want;
    pthread_mutex_unlock(&s->mutex);
    if (done) return true;
    usleep(10000);
  }
  return false;
}

/* Without NBT_DSI_FD: NBT-AAD's own client, which needs the head unit's library. */
int unmanaged() {
  const pid_t pid = fork();
  if (pid == 0) {
    unsetenv("NBT_DSI_FD");
    nbt::DsiClient c;
    _exit(c.open("SGBluetoothGap", "BSS_GAP", 35, 0) ? 1 : 0);
  }
  int status = 0;
  return pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) ? WEXITSTATUS(status) : 2;
}

}  // namespace

int main() {
  CHECK(unmanaged() == 0);
  int pair[2];
  CHECK(socketpair(AF_UNIX, SOCK_DGRAM, 0, pair) == 0);
  char number[16];
  snprintf(number, sizeof(number), "%d", pair[0]);
  setenv("NBT_DSI_FD", number, 1);
  Manager manager;
  manager.fd = pair[1];
  manager.stop = false;
  pthread_mutex_init(&manager.mutex, NULL);
  pthread_t thread;
  CHECK(pthread_create(&thread, NULL, manager_main, &manager) == 0);

  Seen seen;
  seen.attached = seen.detached = seen.messages = 0;
  pthread_mutex_init(&seen.mutex, NULL);
  nbt::DsiClient gap;
  gap.setCallbacks(on_attached, on_data, &seen);
  gap.setDetachCallback(on_detached);
  CHECK(!gap.sendRequest(0x13, std::vector<uint8_t>()));  // not open
  CHECK(gap.open("SGBluetoothGap", "BSS_GAP", 35, 0));
  CHECK(!gap.open("SGBluetoothGap", "BSS_GAP", 35, 0));  // open already
  CHECK(wait_for(&seen, &seen.attached, 1) && wait_for(&seen, &seen.messages, 1));
  pthread_mutex_lock(&seen.mutex);
  CHECK(seen.type == 0x101 && seen.id == 0x8000002eu && seen.sequence == 1);
  pthread_mutex_unlock(&seen.mutex);
  pthread_mutex_lock(&manager.mutex);
  CHECK(manager.notified.size() == 1 && manager.notified[0] == 0x80000001u);
  CHECK(manager.requested.size() == 1 && manager.requested[0] == 0x2e);
  CHECK(manager.last_body == seen.body && !manager.last_body.empty());  // the bytes, both ways
  pthread_mutex_unlock(&manager.mutex);

  // From another thread, as NBT-AAD's wireless thread does.
  std::vector<uint8_t> list;
  nbt::DsiClient::putString(list, "00:11:22:33:44:55");
  CHECK(gap.sendRequest(0x18, list) && wait_for(&seen, &seen.messages, 2));
  pthread_mutex_lock(&seen.mutex);
  CHECK(seen.id == 0x80000018u && seen.sequence == 2 && seen.body == list);
  pthread_mutex_unlock(&seen.mutex);

  // The service goes away and comes back.
  CHECK(gap.sendRequest(0xdead, std::vector<uint8_t>()));
  CHECK(wait_for(&seen, &seen.detached, 1) && wait_for(&seen, &seen.attached, 2) && gap.attached());

  // A service outside the package's policy does not open.
  nbt::DsiClient voice;
  voice.setCallbacks(on_attached, on_data, &seen);
  CHECK(!voice.open("DSCPSpeechHandsfreeAudio", "Other", 1, 0));
  CHECK(!voice.sendRequest(3, std::vector<uint8_t>()) && !voice.setNotification(1));

  manager.stop = true;
  pthread_join(thread, NULL);
  if (g_failures) {
    fprintf(stderr, "dsi bridge: %d failures\n", g_failures);
    return 1;
  }
  printf("dsi bridge: ok\n");
  return 0;
}
