// SPDX-License-Identifier: MPL-2.0
// Seam S6 on a host: NBT-AAD's own MOST client (third_party/nbt-aad, built
// with NBT_MOST_BRIDGE) over a socket pair standing for NBT Manager's `most`
// socket, with the SDK's record codec on the manager's side. The link state,
// the registry, routed messages, sends and refusals, as the daemon's
// consumers see them. (This file is ours; it links NBT-AAD's PolyForm NC
// sources only in this test program.)
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <vector>

#include "most/client.hpp"
#include "nbt/most_wire.h"

namespace {

#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      exit(1);                                                        \
    }                                                                 \
  } while (0)

using nbt::most::Client;

pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
int g_speed_calls = 0;
uint16_t g_speed = 0;
nbt::most::LinkState g_link = nbt::most::kDetached;
size_t g_registry = 0;

void on_speed(const nbt::most::View& m, void*) {
  pthread_mutex_lock(&g_mu);
  ++g_speed_calls;
  if (m.len >= 2) g_speed = static_cast<uint16_t>(m.data[0] << 8 | m.data[1]);
  pthread_mutex_unlock(&g_mu);
}

void on_link(nbt::most::LinkState s, void*) {
  pthread_mutex_lock(&g_mu);
  g_link = s;
  pthread_mutex_unlock(&g_mu);
}

void on_registry(const std::vector<nbt::most::RegistryEntry>& reg, void*) {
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

}  // namespace

int main() {
  int pair[2];
  CHECK(socketpair(AF_UNIX, SOCK_DGRAM, 0, pair) == 0);
  const int host = pair[0];
  char fd_text[16];
  snprintf(fd_text, sizeof(fd_text), "%d", pair[1]);
  setenv("NBT_MOST_FD", fd_text, 1);

  Client client;
  CHECK(client.addRoute(0x05, 0x00, 0x621, nbt::most::kOpStatus, &on_speed, NULL));
  CHECK(client.addLinkListener(&on_link, NULL));
  CHECK(client.addRegistryListener(&on_registry, NULL));
  CHECK(client.addDevCtrl(0xE510));
  CHECK(client.allowSend(0x82, 0x00));
  CHECK(client.start("TEST"));

  uint8_t record[NBT_MOST_WIRE_RECORD_MAX];
  /* Up, with this client's address. */
  nbt_most_wire_state st = {NBT_MOST_LINK_REGISTERING, 0, 0};
  host_send(host, record, nbt_most_wire_encode_state(&st, record, sizeof(record)));
  CHECK(wait_until([] { return g_link == nbt::most::kRegistering; }));
  st.link = NBT_MOST_LINK_UP;
  st.address = 0x0123;
  host_send(host, record, nbt_most_wire_encode_state(&st, record, sizeof(record)));
  CHECK(wait_until([] { return g_link == nbt::most::kUp; }));
  CHECK(client.selfAddress() == 0x0123);

  /* The registry. */
  const nbt_most_wire_entry entries[2] = {{0x0101, 0x8200}, {0x0102, 0x0500}};
  host_send(host, record, nbt_most_wire_encode_registry(entries, 2, record, sizeof(record)));
  CHECK(wait_until([] { return g_registry == 2; }));

  /* A routed status, and one no route wants. */
  const uint8_t speed[2] = {0x01, 0x2c};
  nbt_most_wire_message m;
  memset(&m, 0, sizeof(m));
  m.src = 0x0102;
  m.dst = 0x0123;
  m.fblock = 0x05;
  m.inst = 0x00;
  m.fkt = 0x621;
  m.op = nbt::most::kOpStatus;
  m.data = speed;
  m.length = sizeof(speed);
  host_send(host, record,
            nbt_most_wire_encode_message(NBT_MOST_WIRE_MESSAGE, &m, record, sizeof(record)));
  m.fkt = 0x622;
  host_send(host, record,
            nbt_most_wire_encode_message(NBT_MOST_WIRE_MESSAGE, &m, record, sizeof(record)));
  CHECK(wait_until([] { return g_speed_calls == 1 && g_speed == 300; }));

  /* A send: one SEND record as the host takes it. */
  nbt::most::Msg out;
  memset(&out, 0, sizeof(out) - sizeof(out.data));
  out.dst = 0x0101;
  out.fblock = 0x82;
  out.inst = 0x00;
  out.fkt = 0x123;
  out.opType = nbt::most::kOpStartResultAck;
  out.data.push_back(0xAB);
  CHECK(client.send(out));
  struct timeval tv = {2, 0};
  setsockopt(host, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  const ssize_t n = recv(host, record, sizeof(record), 0);
  nbt_most_wire_message sent;
  CHECK(n > 0 && nbt_most_wire_decode_message(record, static_cast<size_t>(n), &sent) == 0);
  CHECK(nbt_most_wire_type(record, static_cast<size_t>(n)) == NBT_MOST_WIRE_SEND);
  CHECK(sent.fblock == 0x82 && sent.inst == 0 && sent.fkt == 0x123 && sent.dst == 0x0101);
  CHECK(sent.op == nbt::most::kOpStartResultAck && sent.length == 1 && sent.data[0] == 0xAB);
  CHECK(sent.request == 1);
  /* Refused by the host: counted. */
  const nbt_most_wire_result refused = {sent.request, NBT_MOST_NOT_ALLOWED};
  host_send(host, record, nbt_most_wire_encode_result(&refused, record, sizeof(record)));
  for (int i = 0; i < 200 && client.stats().sendRefused == 0; ++i) usleep(10000);
  CHECK(client.stats().sendRefused == 1 && client.stats().sent == 0);
  /* Not to a block it did not name, nor while down. */
  out.fblock = 0x05;
  CHECK(!client.send(out));
  st.link = NBT_MOST_LINK_COMM_LOST;
  host_send(host, record, nbt_most_wire_encode_state(&st, record, sizeof(record)));
  CHECK(wait_until([] { return g_link == nbt::most::kCommNotOk; }));
  out.fblock = 0x82;
  CHECK(!client.send(out));
  /* Detached again: no sends until up. */
  st.link = NBT_MOST_LINK_DETACHED;
  host_send(host, record, nbt_most_wire_encode_state(&st, record, sizeof(record)));
  CHECK(wait_until([] { return g_link == nbt::most::kDetached; }));
  CHECK(client.selfAddress() == 0);
  close(host);
  printf("most bridge: the daemon's MOST client works over the manager's socket\n");
  return 0;
}
