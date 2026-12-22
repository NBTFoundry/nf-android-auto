// SPDX-License-Identifier: MPL-2.0
#include "panel.hpp"
#include "map.hpp"
#include "cluster/j29_display.hpp"
#include "cluster/hud6wa_display.hpp"
#include <assert.h>

using namespace nbt::kombinav;
using namespace nbt::hudterm;
struct Sink : Port {
  int batches = 0, cancels = 0;
  bool busy = false;
  bool reject = false;
  static KombiClient::Result transmit(void* context, const std::vector<Frame>& frames,
                                      std::string*) {
    Sink& s = *static_cast<Sink*>(context);
    assert(!frames.empty());
    for (const auto& frame : frames) assert(methodAllowed(frame.method));
    s.batches++;
    return s.reject ? KombiClient::kLink : KombiClient::kOk;
  }
  static bool cancel(void* context, std::string*) {
    static_cast<Sink*>(context)->cancels++;
    return true;
  }
  SubmitResult submit(const Batch& b) {
    assert(!b.calls.empty() && !busy);
    if (b.slot == kSlotAll)
      ++cancels;
    else
      ++batches;
    return kQueued;
  }
  Status status() const { return busy ? kNavActive : kReady; }
  uint32_t epoch() const { return 1; }
  bool waiting(int) const { return false; }
  void reset() {}
  bool waitIdle(uint32_t) { return true; }
};
static void exercise(ClusterDisplay& display, Sink& s) {
  hud::Panel panel(display);
  auto drive = nbt_hud_make(NBT_HUD_DRIVE, 1000, 3500, 6);
  assert(hud::instruments(drive) == "3500 RPM  3");
  assert(hud::instruments(nbt_hud_make(NBT_HUD_DRIVE, 1000, UINT32_MAX, 2)) == "R");
  panel.apply(drive, 1000, false);
  assert(!s.batches);
  panel.apply(drive, 1000, true);
  assert(s.batches == 1);
  panel.apply(drive, 1200, true);
  assert(s.batches == 1);
  auto nav = nbt_hud_make(NBT_HUD_TURN, 1400, 800, 7);
  strcpy(nav.label, "Oak");
  panel.apply(nav, 1400, true);
  assert(s.batches > 1);
  const int count = s.batches;
  nav = nbt_hud_make(NBT_HUD_TURN, 1600, 600, 7);
  strcpy(nav.label, "Oak");
  panel.apply(nav, 1600, true);
  assert(s.batches > count);
  panel.apply(nav, 1800, false);
  assert(s.cancels == 1);
  panel.apply(drive, 2000, true);
  panel.apply(drive, 2300, true);
  assert(s.cancels == 2);
  panel.apply(drive, 2500, true);
  assert(s.cancels == 2);
  panel.apply(nav, 2600, true);
  panel.apply(nbt_hud_make(NBT_HUD_YIELD, 2700), 2700, true);
  panel.apply(nbt_hud_make(NBT_HUD_CLEAR, 2800), 2800, true);
  assert(s.cancels == 2);
}
static SixwbBusState terminal;
static unsigned displayed, hidden, segments;
extern "C" bool sixwb_bus_open() {
  return true;
}
extern "C" void sixwb_bus_state(unsigned, SixwbBusState* out) {
  *out = terminal;
}
extern "C" bool sixwb_bus_send(unsigned instance, unsigned generation, unsigned method,
                               const uint8_t* data, unsigned size) {
  assert(terminal.host && generation == terminal.generation);
  assert(instance == 0 || instance == 2);
  if (method == 0xc05) {
    assert(size > 10 && size <= 210 && data[7] && data[7] <= data[8]);
    terminal.handle = data[1];
    terminal.segment = data[7];
    ++terminal.reply;
    ++segments;
  } else if (method == 0xc07)
    ++displayed;
  else {
    assert(method == 0x204 && size == 3);
    if (!data[2]) ++hidden;
  }
  return true;
}
static void mapTest(nbt::cluster::MapProfile profile) {
  terminal = SixwbBusState();
  terminal.host = 0x143;
  terminal.generation = 1;
  displayed = hidden = segments = 0;
  std::unique_ptr<hud::Map> map(new hud::Map(profile));
  nbt_hud_packet packet = {};
  packet.frame = nbt_hud_make(NBT_HUD_IMAGE, 1000);
  memset(packet.pixels, 0x55, sizeof(packet.pixels));
  assert(map->update(packet, 1000, false) && !segments);
  for (unsigned t = 1000; t < 2000; t += 20) assert(map->update(packet, t, true));
  assert(displayed == 1 && segments && !hidden);
  assert(map->update(packet, 2250, true) && hidden == 2);
  packet.frame = nbt_hud_make(NBT_HUD_IMAGE, 2500);
  assert(map->update(packet, 2500, true));
  terminal.host = 0;
  const unsigned before = segments;
  assert(map->update(packet, 2520, true) && segments == before && hidden == 2);
}

int main() {
  mapTest(nbt::cluster::MapSixwb);
  mapTest(nbt::cluster::MapSixwbNbt);
  assert(hud::idle(" { \"guidanceStatus\" : 0 }") && hud::idle("0"));
  assert(!hud::idle(NULL) && !hud::idle("1") && !hud::idle("{\"guidanceStatus\":0}junk"));
  Sink ip, bus;
  Graph graph(0xc8, 255);
  Link link = {Sink::transmit, Sink::cancel, &ip};
  J29Display j(graph, link);
  exercise(j, ip);
  Hud6waDisplay h(bus, k6wa, false);
  exercise(h, bus);
  bus.busy = true;
  const int count = bus.batches;
  hud::Panel(h).apply(nbt_hud_make(NBT_HUD_DRIVE, 1000, 1000), 1000, true);
  assert(count == bus.batches);
  ip.reject = true;
  hud::Panel p(j);
  p.apply(nbt_hud_make(NBT_HUD_DRIVE, 1000, 1000), 1000, true);
  assert(!p.available(2000));
}
