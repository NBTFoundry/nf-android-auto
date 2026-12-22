// SPDX-License-Identifier: MPL-2.0
// Standalone signed renderer. NBT-AAD drivers retain their own PolyForm notices.
#include "panel.hpp"
#include "map.hpp"
#include "cluster/j29_display.hpp"
#include "cluster/hud6wa_display.hpp"
#include "cluster/profiles/guidance.hpp"
#include "nbt/app/car_data.hpp"
#include "nbt/app/lifecycle.hpp"
#include "nbt/app/clock.hpp"
#include "nbt/app/log.hpp"
#include <sys/socket.h>
#include <unistd.h>
#include <fcntl.h>

namespace {
using namespace nbt;
using namespace nbt::kombinav;
bool routeIdle(const app::CarData& car);
struct Connection {
  app::CarData car;
  Graph graph;
  KombiClient client;
  explicit Connection(const cluster::GuidanceProfile& p)
      : graph(p.handle, 255), client(p.host, p.port, 120) {}
  static KombiClient::Result transmit(void* self, const std::vector<Frame>& frames,
                                      std::string* detail) {
    Connection& c = *static_cast<Connection*>(self);
    const uint64_t start = app::monotonic_ms();
    for (size_t i = 0; i < frames.size(); i += 8) {
      if (!routeIdle(c.car) || app::monotonic_ms() - start > 1200) return KombiClient::kLink;
      const size_t count = frames.size() - i < 8 ? frames.size() - i : 8;
      const std::vector<Frame> chunk(frames.begin() + i, frames.begin() + i + count);
      const KombiClient::Result result = c.client.send(chunk, detail);
      if (result != KombiClient::kOk) return result;
    }
    return KombiClient::kOk;
  }
  static bool cancel(void* self, std::string* detail) {
    Connection* c = static_cast<Connection*>(self);
    if (!routeIdle(c->car)) return true;
    return c->client.cancel(c->graph, 0, 0, NULL, NULL, detail);
  }
};
bool routeIdle(const app::CarData& car) {
  char value[201];
  return car.read("navigation.guidanceStatus", value, sizeof(value), NULL) && hud::idle(value);
}
int run(app::Lifecycle& life, hud::Panel* panel, hud::Map* map) {
  app::CarData car;
  if (!car.init()) return 1;
  nbt_hud_packet packet = {};
  uint64_t last = 0;
  bool idle = false;
  const uint64_t started = app::monotonic_ms();
  while (!life.stopping()) {
    const uint64_t now = app::monotonic_ms();
    if (now >= last + 200) {
      last = now;
      for (unsigned i = 0; i < 32; i++) {
        char buf[sizeof(packet) + 1];
        const ssize_t n = recv(21, buf, sizeof(buf), 0);
        if (n < 0) break;
        (void)nbt_hud_decode(buf, static_cast<size_t>(n), now, packet);
      }
      idle = now >= started + 2000 && routeIdle(car);
      const bool ready = idle && packet.frame.kind != NBT_HUD_YIELD &&
                         (map ? map->available() : panel->available(now));
      life.tick(now, ready ? "HUD ready" : "HUD waiting", NULL);
      const unsigned mask =
          map ? NBT_HUD_MAP : (NBT_HUD_LINES | NBT_HUD_INSTRUMENTS | NBT_HUD_GUIDANCE);
      const nbt_hud_frame features = nbt_hud_make(NBT_HUD_FEATURES, now, 0, ready ? mask : 0);
      (void)send(21, &features, sizeof(features), 0);
      if (panel) panel->apply(packet.frame, now, idle);
    }
    if (map && !map->update(packet, now, idle)) {
      map->stop(!routeIdle(car));
      return 1;
    }
    usleep(map ? 20000 : 50000);
  }
  const uint64_t now = app::monotonic_ms();
  const bool ours = routeIdle(car) && packet.frame.kind != NBT_HUD_YIELD;
  if (panel) panel->apply(nbt_hud_make(NBT_HUD_CLEAR, now), now, ours);
  if (map) map->stop(!ours);
  return 0;
}
}  // namespace
int main(int argc, char** argv) {
  app::log_init("hud");
  app::Lifecycle life;
  int rc = life.init(argc, argv);
  if (rc) return rc;
  const char* profile = life.settings().get("profile", "off");
  if (!life.send_ready()) return 1;
  if (!life.is_user_mode() || !strcmp(profile, "off")) {
    while (!life.stopping()) {
      life.tick(app::monotonic_ms(), life.is_check_mode() ? "Checked" : "HUD off", NULL);
      usleep(100000);
    }
    return 0;
  }
  const char* fd = getenv("NBT_HUD_FD");
  if (!fd || strcmp(fd, "21") || fcntl(21, F_GETFL) < 0 || !(fcntl(21, F_GETFL) & O_NONBLOCK))
    return 1;
  const cluster::GuidanceProfile* p = cluster::guidanceProfile(profile);
  if (p) {
    if (!someipManaged()) return 1;
    Connection conn(*p);
    if (!conn.car.init()) return 1;
    Link link = {Connection::transmit, Connection::cancel, &conn};
    J29Display display(conn.graph, link, p->name);
    hud::Panel panel(display);
    return run(life, &panel, NULL);
  }
  if (!getenv("NBT_MOST_FD")) return 1;
  if (!strcmp(profile, "6wb") || !strcmp(profile, "6wb-nbt")) {
    const auto selected = !strcmp(profile, "6wb") ? cluster::MapSixwb : cluster::MapSixwbNbt;
    std::unique_ptr<hud::Map> map(new (std::nothrow) hud::Map(selected));
    if (!map || !sixwb_bus_open()) return 1;
    return run(life, NULL, map.get());
  }
  if (!strcmp(profile, "6wa")) profile = life.settings().get("layout", "6wa");
  const hudterm::HudProfile* layout = !strcmp(profile, "6wa")       ? &hudterm::k6wa
                                      : !strcmp(profile, "6wa-f15") ? &hudterm::k6waF15
                                      : !strcmp(profile, "6wa-f30") ? &hudterm::k6waF30
                                                                    : NULL;
  if (!layout) return 1;
  hudterm::Config config;
  config.handles = hudterm::handlesOf(*layout);
  config.navFrame = layout->frame;
  config.measureHandle = layout->singlePicture ? layout->bufB : layout->bufA;
  config.maxBatch = hudterm::batchCap(*layout, false);
  // Bridge callbacks live until process exit. Never destruct their targets underneath them.
  most::Client bus;
  hudterm::HudTerminal terminal(config);
  if (!terminal.attach(bus, true) || !terminal.start() || !bus.start("HUD")) _exit(1);
  Hud6waDisplay display(terminal, *layout, false);
  hud::Panel panel(display);
  rc = run(life, &panel, NULL);
  terminal.waitIdle(500);
  terminal.stop();
  _exit(rc);
}
