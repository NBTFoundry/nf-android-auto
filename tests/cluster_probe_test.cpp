// SPDX-License-Identifier: MPL-2.0
// The test-only cluster probe (fork branch aa-cluster-probe, cluster/cluster_probe.cpp) on a host: one cycle of its
// steps over NBT-AAD's J29 driver with a fake KOMBI link, on a simulated clock. (This file is ours; it links NBT-AAD's
// PolyForm NC sources only in this test program.)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "cluster/cluster_probe.hpp"
#include "cluster/j29_display.hpp"

namespace {

#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      exit(1);                                                        \
    }                                                                 \
  } while (0)

using nbt::kombinav::Frame;
using nbt::kombinav::KombiClient;

struct Sent {
  double t;
  std::vector<Frame> frames;
};

std::vector<Sent> g_sent;
std::vector<double> g_cancels;
double g_now = 0;

KombiClient::Result fake_send(void*, const std::vector<Frame>& frames, std::string*) {
  Sent s = {g_now, frames};
  g_sent.push_back(s);
  return KombiClient::kOk;
}

bool fake_cancel(void*, std::string*) {
  g_cancels.push_back(g_now);
  return true;
}

bool has_text(const Sent& s, const char* text) {
  const nbt::kombinav::Bytes want = nbt::kombinav::utf16be(text);
  for (size_t i = 0; i < s.frames.size(); ++i) {
    const nbt::kombinav::Bytes& b = s.frames[i].body;
    if (b.size() >= want.size() && std::search(b.begin(), b.end(), want.begin(), want.end()) != b.end()) return true;
  }
  return false;
}

/* Maneuver 0's arrow (ManeuverDescription 0x0F), -1 when the send has none. */
int arrow(const Sent& s) {
  for (size_t i = 0; i < s.frames.size(); ++i) {
    const nbt::kombinav::Bytes& b = s.frames[i].body;
    if (s.frames[i].method == 0x000A && nbt::kombinav::modelType(b) == 15 && nbt::kombinav::modelIndex(b) == 0)
      return b[33];
  }
  return -1;
}

bool distance_only(const Sent& s) {
  return s.frames.size() == 1 && s.frames[0].method == 0x000A && nbt::kombinav::modelType(s.frames[0].body) == 29;
}

/* Sends in [from, to) of the probe's clock. */
std::vector<Sent> between(double from, double to) {
  std::vector<Sent> out;
  for (size_t i = 0; i < g_sent.size(); ++i)
    if (g_sent[i].t >= from && g_sent[i].t < to) out.push_back(g_sent[i]);
  return out;
}

}  // namespace

int main() {
  using nbt::kombinav::ClusterProbeHooks;
  nbt::kombinav::Graph graph(0xC8, 255);
  nbt::kombinav::Link link = {&fake_send, &fake_cancel, NULL};
  nbt::kombinav::J29Display display(graph, link);

  CHECK(setenv("NBT_CLUSTER_PROBE", "1", 1) == 0);
  CHECK(ClusterProbeHooks::active());
  CHECK(!ClusterProbeHooks::tick(&display, false, 0));  // another cluster: not the probe's
  CHECK(g_sent.empty());

  const double t0 = 1000.0, cycle = 198.0;
  for (g_now = t0; g_now < t0 + cycle + 5; g_now += 0.02) CHECK(ClusterProbeHooks::tick(&display, true, g_now));

  /* P1: a full graph, no arrow, its name in the road line. */
  std::vector<Sent> p1 = between(t0, t0 + 20);
  CHECK(p1.size() == 1 && p1[0].frames.size() > 20 && arrow(p1[0]) == 0 && has_text(p1[0], "P1 no arrow"));
  /* P2: in place, no arrow, the distance 3500. */
  std::vector<Sent> p2 = between(t0 + 20, t0 + 40);
  CHECK(p2.size() == 1 && p2[0].frames.size() < p1[0].frames.size());
  CHECK(arrow(p2[0]) == 0 && has_text(p2[0], "3500") && has_text(p2[0], "P2 3500 no arrow"));
  /* P3: the straight-on arrow. */
  std::vector<Sent> p3 = between(t0 + 40, t0 + 60);
  CHECK(p3.size() == 1 && arrow(p3[0]) == 1 && has_text(p3[0], "3500"));

  /* P4: the road line counts at 1, 2, 5, 10 a second for 12 s, then its last count. */
  const int rates[] = {1, 2, 5, 10};
  double at = t0 + 60;
  for (int r = 0; r < 4; ++r, at += 16) {
    std::vector<Sent> step = between(at, at + 16);
    const size_t want = static_cast<size_t>(rates[r] * 12);
    CHECK(step.size() == want + 1);
    char first[32], last[32];
    snprintf(first, sizeof(first), "P4 %d/s 1", rates[r]);
    snprintf(last, sizeof(last), "P4 %d/s end %u", rates[r], static_cast<unsigned>(want));
    CHECK(has_text(step[0], first) && arrow(step[0]) == 0);
    CHECK(has_text(step.back(), last));
    CHECK(step.back().t - at >= 12.0 && step.back().t - at < 12.1);
  }
  /* P5: the arrow, then the distance alone counts (one frame each), then the last count. */
  for (int r = 0; r < 4; ++r, at += 16) {
    std::vector<Sent> step = between(at, at + 16);
    const size_t want = static_cast<size_t>(rates[r] * 12);
    CHECK(step.size() == want + 2);
    char label[32];
    snprintf(label, sizeof(label), "P5 %d/s", rates[r]);
    CHECK(has_text(step[0], label) && arrow(step[0]) == 1);
    size_t only = 0;
    for (size_t i = 1; i + 1 < step.size(); ++i) only += distance_only(step[i]) ? 1 : 0;
    CHECK(only == want);
    char count[12];
    snprintf(count, sizeof(count), "%u", static_cast<unsigned>(want));
    CHECK(has_text(step[1], "1") && has_text(step[want], count));
    CHECK(has_text(step.back(), count) && arrow(step.back()) == 1);
  }
  /* P6: one cancel, nothing sent. */
  CHECK(g_cancels.size() == 1 && g_cancels[0] >= at && g_cancels[0] < at + 0.1);
  CHECK(between(at, at + 10).empty());
  /* The next cycle opens with a full graph again. */
  std::vector<Sent> again = between(t0 + cycle, t0 + cycle + 5);
  CHECK(again.size() == 1 && again[0].frames.size() == p1[0].frames.size() && has_text(again[0], "P1 no arrow"));
  CHECK(display.sentAny());  // the worker's exit clear is due

  printf("cluster probe test passed (%u sends in one cycle)\n", static_cast<unsigned>(g_sent.size()));
  return 0;
}
