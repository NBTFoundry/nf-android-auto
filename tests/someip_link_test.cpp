// SPDX-License-Identifier: MPL-2.0
// Seam S12 on a host: the daemon's KOMBI connections through NBT Manager's
// SOME/IP channel (third_party/nbt-aad, cluster/someip_link.hpp, NBTFoundry's
// file in our fork), against a fake manager.
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "cluster/someip_link.hpp"
#include "nbt/someip_wire.h"

namespace {

int fails = 0;
#define CHECK(c)                                         \
  do {                                                   \
    if (!(c)) {                                          \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
      ++fails;                                           \
    }                                                    \
  } while (0)

/* The manager's side: "kombi" opens, each request comes back as a response;
 * what came on link 7 (the last words) is counted. */
struct Manager {
  int fd;
  volatile bool stop;
  volatile int last_words;  // CLOSE, OPEN and SENDs on link 7
};

void* manager(void* arg) {
  Manager* m = static_cast<Manager*>(arg);
  static uint8_t data[NBT_SOMEIP_WIRE_MAX + 1], out[NBT_SOMEIP_WIRE_MAX], reply[NBT_SOMEIP_MESSAGE_MAX];
  while (!m->stop) {
    struct pollfd p = {m->fd, POLLIN, 0};
    if (poll(&p, 1, 20) <= 0) continue;
    const ssize_t n = recv(m->fd, data, sizeof(data), 0);
    nbt_someip_datagram d;
    if (n <= 0 || nbt_someip_wire_decode(data, static_cast<size_t>(n), &d)) continue;
    if (d.link == 7) {
      ++m->last_words;
      continue;
    }
    int k = -1;
    if (d.kind == NBT_SOMEIP_OPEN) {
      const bool kombi = d.size == 5 && !memcmp(d.payload, "kombi", 5);
      k = nbt_someip_wire_encode(NBT_SOMEIP_OPENED, d.link, kombi ? NBT_SOMEIP_OK : NBT_SOMEIP_UNDECLARED,
                                 NULL, 0, out, sizeof(out));
    } else if (d.kind == NBT_SOMEIP_SEND) {
      memcpy(reply, d.payload, d.size);
      reply[14] = 0x80;
      k = nbt_someip_wire_encode(NBT_SOMEIP_RECV, d.link, 0, reply, d.size, out, sizeof(out));
    }
    if (k > 0) (void)!send(m->fd, out, static_cast<size_t>(k), 0);
  }
  return NULL;
}

const uint8_t kRequest[] = {0xb0, 0x06, 0x00, 0x02, 0, 0, 0, 9, 0x7e, 0x01, 0, 1, 1, 1, 0, 0, 0x2a};

int without_the_variable() {
  int fd = -1;
  unsetenv("NBT_SOMEIP_FD");
  return nbt::someipConnect("160.48.199.96", 30502, 100, 100, &fd) ? 1 : 0;
}

}  // namespace

int main() {
  /* No NBT_SOMEIP_FD (an older manager, no grant): the daemon connects itself. */
  const pid_t child = fork();
  if (child == 0) _exit(without_the_variable());
  int status = 0;
  CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);

  int pair[2];
  CHECK(socketpair(AF_UNIX, SOCK_DGRAM, 0, pair) == 0);
  char number[16];
  snprintf(number, sizeof(number), "%d", pair[0]);
  setenv("NBT_SOMEIP_FD", number, 1);
  Manager m = {pair[1], false, 0};
  pthread_t thread;
  CHECK(pthread_create(&thread, NULL, manager, &m) == 0);

  /* Another address: direct, as before. */
  int fd = -1;
  CHECK(!nbt::someipConnect("160.48.199.97", 30502, 100, 100, &fd) && fd == -1);
  CHECK(!nbt::someipConnect("160.48.199.96", 30501, 100, 100, &fd) && fd == -1);

  /* The KOMBI: a link through the manager, with the client's I/O timeout. */
  CHECK(nbt::someipConnect("160.48.199.96", 30502, 1000, 1500, &fd) && fd >= 0);
  struct timeval tv = {0, 0};
  socklen_t size = sizeof(tv);
  CHECK(getsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, &size) == 0 && tv.tv_sec == 1 && tv.tv_usec >= 490000);
  CHECK(write(fd, kRequest, sizeof(kRequest)) == static_cast<ssize_t>(sizeof(kRequest)));
  uint8_t answer[sizeof(kRequest)];
  size_t got = 0;
  while (got < sizeof(answer)) {
    const ssize_t n = read(fd, answer + got, sizeof(answer) - got);
    if (n <= 0) break;
    got += static_cast<size_t>(n);
  }
  CHECK(got == sizeof(answer) && answer[14] == 0x80 && answer[16] == 0x2a);
  close(fd);

  /* The emergency cancel: last words through the manager for the KOMBI only. */
  struct sockaddr_in kombi;
  memset(&kombi, 0, sizeof(kombi));
  kombi.sin_family = AF_INET;
  kombi.sin_port = htons(30502);
  inet_pton(AF_INET, "160.48.199.96", &kombi.sin_addr);
  uint8_t messages[2 * sizeof(kRequest)];
  memcpy(messages, kRequest, sizeof(kRequest));
  memcpy(messages + sizeof(kRequest), kRequest, sizeof(kRequest));
  const size_t sizes[] = {sizeof(kRequest), sizeof(kRequest)};
  CHECK(nbt::someipSendNow(kombi, messages, sizes, 2));
  for (int i = 0; i < 100 && m.last_words < 4; ++i) usleep(10000);
  CHECK(m.last_words == 4);  // CLOSE, OPEN, two SENDs
  struct sockaddr_in other = kombi;
  other.sin_port = htons(30501);
  CHECK(!nbt::someipSendNow(other, messages, sizes, 2));

  m.stop = true;
  pthread_join(thread, NULL);
  if (fails) return 1;
  printf("someip_link_test: OK\n");
  return 0;
}
