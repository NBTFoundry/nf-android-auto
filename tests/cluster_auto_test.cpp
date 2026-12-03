// SPDX-License-Identifier: MPL-2.0
// Seam S13 on a host: NBT_CLUSTER=auto worked out from the MOST registry NBT
// Manager's bridge gives before the daemon's MOST client starts (seam S6),
// over a socket pair standing for the manager's `most` socket. The records
// read for it still reach the client once it starts. (This file is ours; it
// links NBT-AAD's PolyForm NC sources only in this test program.)
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <vector>

#include "cluster/cluster_auto.hpp"
#include "most/bridge.hpp"
#include "most/client.hpp"
#include "nbt/most_wire.h"
#include "nbt_env.hpp"

namespace {

#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      exit(1);                                                        \
    }                                                                 \
  } while (0)

using nbt::most::RegistryEntry;

pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
nbt::most::LinkState g_link = nbt::most::kDetached;
size_t g_registry = 0;

void on_link(nbt::most::LinkState s, void*) {
  pthread_mutex_lock(&g_mu);
  g_link = s;
  pthread_mutex_unlock(&g_mu);
}

void on_message(const nbt::most::View&, void*) {}

void on_registry(const std::vector<RegistryEntry>& reg, void*) {
  pthread_mutex_lock(&g_mu);
  g_registry = reg.size();
  pthread_mutex_unlock(&g_mu);
}

bool wait_until(bool (*done)()) {
  for (int i = 0; i < 200; ++i) {
    pthread_mutex_lock(&g_mu);
    const bool ok = done();
    pthread_mutex_unlock(&g_mu);
    if (ok) return true;
    usleep(10000);
  }
  return false;
}

void host_send(int fd, const uint8_t* record, long n) {
  CHECK(n > 0 && send(fd, record, static_cast<size_t>(n), 0) == n);
}

std::vector<RegistryEntry> registry(const uint16_t (*pairs)[2], size_t n) {
  std::vector<RegistryEntry> reg;
  for (size_t i = 0; i < n; ++i) {
    RegistryEntry e;
    e.address = pairs[i][0];
    e.key = pairs[i][1];
    reg.push_back(e);
  }
  return reg;
}

void test_from_registry() {
  uint16_t host = 1;
  const uint16_t f_series[][2] = {{0x0101, 0x8200}, {0x0101, 0x8202}, {0x2021, 0x5200}};
  CHECK(strcmp(nbt::clusterauto::fromRegistry(registry(f_series, 3), &host), "6wa") == 0 && host == 0x0101);
  /* This car: no 82/00 at all. */
  const uint16_t kombi_on_ethernet[][2] = {{0x2021, 0x5200}, {0x2060, 0xA001}, {0x1014, 0xF001}};
  CHECK(strcmp(nbt::clusterauto::fromRegistry(registry(kombi_on_ethernet, 3), &host), "j29") == 0 && host == 0);
  /* 82/00 hosted off the ring: not a host HudTerminal takes. */
  const uint16_t off_ring[][2] = {{0x2060, 0x8200}};
  CHECK(strcmp(nbt::clusterauto::fromRegistry(registry(off_ring, 1), &host), "j29") == 0 && host == 0);
  CHECK(strcmp(nbt::clusterauto::fromRegistry(std::vector<RegistryEntry>(), NULL), "j29") == 0);
  /* Anything but "auto" goes through untouched. */
  CHECK(strcmp(nbt::clusterauto::resolve("j29"), "j29") == 0);
  CHECK(strcmp(nbt::clusterauto::resolve("6wa-f15"), "6wa-f15") == 0);
  CHECK(nbt::clusterauto::resolve(NULL) == NULL);
}

}  // namespace

int main() {
  test_from_registry();

  int pair[2];
  CHECK(socketpair(AF_UNIX, SOCK_DGRAM, 0, pair) == 0);
  const int host = pair[0];
  char fd_text[16];
  snprintf(fd_text, sizeof(fd_text), "%d", pair[1]);
  setenv("NBT_MOST_FD", fd_text, 1);
  setenv("NBT_CLUSTER", "auto", 1);

  /* What the manager's host sends before the daemon reads: the link, then the
   * registry with an F-series HUD terminal. */
  uint8_t record[NBT_MOST_WIRE_RECORD_MAX];
  nbt_most_wire_state st = {NBT_MOST_LINK_UP, 0x0123, 0};
  host_send(host, record, nbt_most_wire_encode_state(&st, record, sizeof(record)));
  const nbt_most_wire_entry entries[3] = {{0x0101, 0x8200}, {0x0102, 0x0500}, {0x2021, 0x5200}};
  host_send(host, record, nbt_most_wire_encode_registry(entries, 3, record, sizeof(record)));

  /* The daemon's own path: clusterProfile(), before its client starts. */
  char flag[24];
  CHECK(strcmp(nbt::clusterProfile(flag, sizeof(flag)), "6wa") == 0);
  CHECK(strcmp(nbt::clusterProfile(flag, sizeof(flag)), "6wa") == 0);   // kept: no second wait
  std::vector<RegistryEntry> again;
  CHECK(!nbt::most::Bridge::registryBeforeStart(10, again));            // once only

  /* The client still gets both records, then the live ones. */
  nbt::most::Client client;
  CHECK(client.addRoute(0x82, 0x00, -1, -1, &on_message, NULL));   // a client with no route never starts
  CHECK(client.addLinkListener(&on_link, NULL));
  CHECK(client.addRegistryListener(&on_registry, NULL));
  CHECK(client.allowSend(0x82, 0x00));
  CHECK(client.start("TEST"));
  CHECK(wait_until([] { return g_link == nbt::most::kUp && g_registry == 3; }));
  CHECK(client.selfAddress() == 0x0123);
  host_send(host, record, nbt_most_wire_encode_registry(entries, 2, record, sizeof(record)));
  CHECK(wait_until([] { return g_registry == 2; }));
  CHECK(!nbt::most::Bridge::registryBeforeStart(10, again));            // nor after start()

  printf("cluster auto: ok\n");
  return 0;
}
