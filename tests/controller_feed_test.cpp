// SPDX-License-Identifier: MPL-2.0
// Seam S8 on a host: NBT-AAD's knob input (third_party/nbt-aad, built with NBT_CONTROLLER_FEED) from NBT Manager's
// controller states instead of the controller's MOST messages. The decoder alone, then CcsInput and InputActivity on
// the daemon's MOST client over a socket pair standing for the manager's `most` socket, with a second one for
// NBT_CONTROLLER_FD. (This file is ours; it links NBT-AAD's PolyForm NC sources only in this test program.)
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "car/ccs_input.hpp"
#include "car/controller_feed.hpp"
#include "car/input_activity.hpp"
#include "most/client.hpp"
#include "nbt/controller_wire.h"
#include "nbt/most_wire.h"

namespace {

#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      exit(1);                                                        \
    }                                                                 \
  } while (0)

using nbt::car::CcsEvent;
using nbt::car::FeedDecoder;

// "<what> <down|up|delta>[ cancel]" per event, the decoder's or a callback's.
std::string text(const CcsEvent& e) {
  char line[64];
  if (e.kind == 2)
    snprintf(line, sizeof(line), "%s %+d", e.what, e.delta);
  else
    snprintf(line, sizeof(line), "%s %s %u%s", e.what, e.down ? "down" : "up", e.keycode, e.cancel ? " cancel" : "");
  return line;
}

std::string feed(FeedDecoder& d, uint32_t keys, bool connected, uint32_t pressed, uint32_t released, int rotation) {
  const nbt::controller::Event e = {pressed, released, rotation};
  CcsEvent out[FeedDecoder::kMaxEvents];
  const int n = d.feed(keys, connected, e, out, FeedDecoder::kMaxEvents);
  std::string all;
  for (int i = 0; i < n; ++i) all += (i ? ", " : "") + text(out[i]);
  return all;
}

void test_tilt() {
  CHECK(FeedDecoder::tiltKey(0) == 0);
  CHECK(FeedDecoder::tiltKey(NBT_CONTROLLER_TILT_UP) == nbt::AAK_DPAD_UP);
  CHECK(FeedDecoder::tiltKey(NBT_CONTROLLER_TILT_RIGHT) == nbt::AAK_DPAD_RIGHT);
  CHECK(FeedDecoder::tiltKey(NBT_CONTROLLER_TILT_DOWN) == nbt::AAK_DPAD_DOWN);
  CHECK(FeedDecoder::tiltKey(NBT_CONTROLLER_TILT_LEFT) == nbt::AAK_DPAD_LEFT);
  // Diagonals as CcsDecoder's clock: 2 up, 5 right, 8 down, 11 left.
  CHECK(FeedDecoder::tiltKey(NBT_CONTROLLER_TILT_UP | NBT_CONTROLLER_TILT_RIGHT) == nbt::AAK_DPAD_UP);
  CHECK(FeedDecoder::tiltKey(NBT_CONTROLLER_TILT_RIGHT | NBT_CONTROLLER_TILT_DOWN) == nbt::AAK_DPAD_RIGHT);
  CHECK(FeedDecoder::tiltKey(NBT_CONTROLLER_TILT_DOWN | NBT_CONTROLLER_TILT_LEFT) == nbt::AAK_DPAD_DOWN);
  CHECK(FeedDecoder::tiltKey(NBT_CONTROLLER_TILT_LEFT | NBT_CONTROLLER_TILT_UP) == nbt::AAK_DPAD_LEFT);
}

void test_decoder() {
  nbt::car::CcsConfig cfg;
  FeedDecoder d;
  d.configure(cfg);
  CHECK(feed(d, 0, true, 0, 0, 3) == "ROTARY +3");
  const uint32_t ur = NBT_CONTROLLER_TILT_UP | NBT_CONTROLLER_TILT_RIGHT;
  CHECK(feed(d, ur, true, ur, 0, 0) == "TILT_UP down 19");
  CHECK(feed(d, NBT_CONTROLLER_TILT_RIGHT, true, 0, NBT_CONTROLLER_TILT_UP, 0) == "TILT_UP up 19, TILT_RIGHT down 22");
  CHECK(feed(d, NBT_CONTROLLER_TILT_RIGHT | NBT_CONTROLLER_PUSH, true, NBT_CONTROLLER_PUSH, 0, -1) ==
        "ROTARY -1, PUSH down 23");
  // Slots in BMW's order with NBT-AAD's keys: MENU HOME, BACK BACK, OPTIONS none.
  CHECK(feed(d, NBT_CONTROLLER_MENU | NBT_CONTROLLER_OPTION, true,
             NBT_CONTROLLER_MENU | NBT_CONTROLLER_OPTION, NBT_CONTROLLER_TILT_RIGHT | NBT_CONTROLLER_PUSH, 0) ==
        "TILT_RIGHT up 22, PUSH up 23, MENU down 3, OPTIONS down 0");
  // The manager went quiet: made-up releases.
  CHECK(feed(d, 0, false, 0, NBT_CONTROLLER_MENU | NBT_CONTROLLER_OPTION, 0) ==
        "MENU up 3 cancel, OPTIONS up 0 cancel");
  // NBT_KEY_<SLOT> and NBT_KNOB_INVERT apply.
  cfg.invert = true;
  cfg.slotSet[2] = true;
  cfg.slotKey[2] = 82;
  FeedDecoder inv;
  inv.configure(cfg);
  CHECK(feed(inv, NBT_CONTROLLER_OPTION | NBT_CONTROLLER_MAP, true, NBT_CONTROLLER_OPTION | NBT_CONTROLLER_MAP, 0,
             2) == "ROTARY -2, OPTIONS down 82, MAP down 65538");
  // Favourite keys are not the controller's: nothing.
  CHECK(feed(inv, NBT_CONTROLLER_FAVOURITE(1), true, NBT_CONTROLLER_FAVOURITE(1), 0, 0) == "");
}

pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
std::vector<std::string> g_keys, g_activity;
nbt::most::LinkState g_link = nbt::most::kDetached;

void on_link(nbt::most::LinkState s, void*) {
  pthread_mutex_lock(&g_mu);
  g_link = s;
  pthread_mutex_unlock(&g_mu);
}

void on_key(const CcsEvent& e, void*) {
  pthread_mutex_lock(&g_mu);
  g_keys.push_back(text(e));
  pthread_mutex_unlock(&g_mu);
}

void on_activity(const char* what, void*) {
  pthread_mutex_lock(&g_mu);
  g_activity.push_back(what);
  pthread_mutex_unlock(&g_mu);
}

bool wait_for(size_t keys, size_t activity) {
  for (int i = 0; i < 300; ++i) {
    pthread_mutex_lock(&g_mu);
    const bool ok = g_keys.size() >= keys && g_activity.size() >= activity;
    pthread_mutex_unlock(&g_mu);
    if (ok) return true;
    usleep(10000);
  }
  return false;
}

void send_state(int fd, uint32_t sequence, uint32_t keys, int32_t rotation, bool connected) {
  nbt_controller_wire_state st;
  memset(&st, 0, sizeof(st));
  st.sequence = sequence;
  st.keys = keys;
  st.rotation = rotation;
  st.connected = connected ? 1 : 0;
  uint8_t out[NBT_CONTROLLER_WIRE_SIZE];
  CHECK(nbt_controller_wire_encode(&st, out, sizeof(out)) == (int)sizeof(out));
  CHECK(send(fd, out, sizeof(out), 0) == (ssize_t)sizeof(out));
}

void test_daemon() {
  int most[2], ctl[2];
  CHECK(socketpair(AF_UNIX, SOCK_DGRAM, 0, most) == 0);
  CHECK(socketpair(AF_UNIX, SOCK_DGRAM, 0, ctl) == 0);
  char text_fd[16];
  snprintf(text_fd, sizeof(text_fd), "%d", most[1]);
  setenv("NBT_MOST_FD", text_fd, 1);
  snprintf(text_fd, sizeof(text_fd), "%d", ctl[1]);
  setenv("NBT_CONTROLLER_FD", text_fd, 1);

  nbt::most::Client client;
  nbt::car::CcsInput ccs;
  nbt::car::InputActivity activity;
  const nbt::car::CcsConfig cfg = nbt::car::readCcsConfig();
  CHECK(ccs.attach(client, cfg, &on_key, NULL));
  CHECK(activity.attach(client, cfg, &on_activity, NULL));
  CHECK(client.addLinkListener(&on_link, NULL));
  CHECK(client.start("TEST"));

  uint8_t record[NBT_MOST_WIRE_RECORD_MAX];
  nbt_most_wire_state up = {NBT_MOST_LINK_UP, 0x0123, 0};
  long n = nbt_most_wire_encode_state(&up, record, sizeof(record));
  CHECK(n > 0 && send(most[0], record, (size_t)n, 0) == n);
  // The controller's own MOST message reaches no route: a push and two detents, ignored.
  const uint8_t c46[8] = {0x4c, 0x80, 0x03, 0x01, 0x00, 0x00, 0x00, 0xff};
  nbt_most_wire_message m;
  memset(&m, 0, sizeof(m));
  m.src = 0x0102;
  m.dst = 0x0123;
  m.fblock = 0xE5;
  m.inst = 0x03;
  m.fkt = 0xC46;
  m.op = nbt::most::kOpStatus;
  m.data = c46;
  m.length = sizeof(c46);
  for (int i = 0; i < 2; ++i) {
    n = nbt_most_wire_encode_message(NBT_MOST_WIRE_MESSAGE, &m, record, sizeof(record));
    CHECK(n > 0 && send(most[0], record, (size_t)n, 0) == n);
  }

  // The manager's states: armed with every key up, a turn, a tilt, BACK; then iDrive takes the screen.
  send_state(ctl[0], 1, 0, 0, true);
  send_state(ctl[0], 2, 0, 2, true);
  send_state(ctl[0], 3, NBT_CONTROLLER_TILT_DOWN, 2, true);
  send_state(ctl[0], 4, NBT_CONTROLLER_BACK, 2, true);
  send_state(ctl[0], 5, 0, 2, false);
  CHECK(wait_for(5, 3));
  pthread_mutex_lock(&g_mu);
  const char* keys[] = {"ROTARY +2", "TILT_DOWN down 20", "TILT_DOWN up 20", "BACK down 4", "BACK up 4 cancel"};
  CHECK(g_keys.size() == 5);
  for (size_t i = 0; i < 5; ++i) CHECK(g_keys[i] == keys[i]);
  const char* acts[] = {"ROTARY", "TILT_DOWN", "BACK"};
  CHECK(g_activity.size() == 3);
  for (size_t i = 0; i < 3; ++i) CHECK(g_activity[i] == acts[i]);
  pthread_mutex_unlock(&g_mu);

  // Back on screen (every key up first), MENU held; the manager's end lets it go, and the MOST client carries on.
  send_state(ctl[0], 6, 0, 2, true);
  send_state(ctl[0], 7, NBT_CONTROLLER_MENU, 2, true);
  CHECK(wait_for(6, 4));
  CHECK(shutdown(ctl[1], SHUT_RDWR) == 0);   // the feed's socket fails (a datagram pair has no end of its own)
  CHECK(wait_for(7, 4));
  pthread_mutex_lock(&g_mu);
  CHECK(g_keys[5] == "MENU down 3" && g_keys[6] == "MENU up 3 cancel");
  pthread_mutex_unlock(&g_mu);
  nbt_most_wire_state gone = {NBT_MOST_LINK_DETACHED, 0, 0};
  n = nbt_most_wire_encode_state(&gone, record, sizeof(record));
  CHECK(n > 0 && send(most[0], record, (size_t)n, 0) == n);
  for (int i = 0; i < 300; ++i) {
    pthread_mutex_lock(&g_mu);
    const bool detached = g_link == nbt::most::kDetached;
    pthread_mutex_unlock(&g_mu);
    if (detached) break;
    usleep(10000);
  }
  pthread_mutex_lock(&g_mu);
  CHECK(g_link == nbt::most::kDetached && g_keys.size() == 7);
  pthread_mutex_unlock(&g_mu);
  close(most[0]);
  close(ctl[0]);
}

}  // namespace

int main() {
  test_tilt();
  test_decoder();
  test_daemon();
  printf("controller feed: NBT-AAD's knob input from NBT Manager's controller states\n");
  return 0;
}
