// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "cluster/video/sixwb_hud.hpp"
#include "nbt/hud_wire.h"
#include <string.h>
#include <memory>
#include <new>

namespace hud {
// The terminal accepts segmented bitmaps. Keep one current raster and let
// the driver's acknowledgements pace the transfer, independently of updates.
class Map {
  typedef nbt::cluster::VideoProfile P;

 public:
  explicit Map(nbt::cluster::MapProfile profile)
      : profile_(profile), active_(false), pixels_(), last_() {}
  bool available() const {
    SixwbBusState s = {};
    sixwb_bus_state(aa_cluster::sixwb::layout(profile_).instance, &s);
    return s.host != 0;
  }
  void stop(bool yield) {
    if (!active_) return;
    if (!yield) driver_->close();
    active_ = false;
  }
  bool update(const nbt_hud_packet& packet, uint64_t now, bool idle) {
    if (!idle || packet.frame.kind == NBT_HUD_YIELD || !available()) {
      stop(true);
      return true;
    }
    if (packet.frame.kind != NBT_HUD_IMAGE || !nbt_hud_valid(packet.frame, now)) {
      stop(false);
      return true;
    }
    if (!active_ || memcmp(last_, packet.pixels, sizeof(last_))) {
      if (!active_) {
        // A previous owner may have taken over mid-transfer. Reset the
        // encoder without touching the old owner's display.
        driver_.reset(new (std::nothrow) aa_cluster::sixwb::Hud);
        if (!driver_ || !driver_->open(profile_)) return false;
        active_ = true;
      }
      memcpy(last_, packet.pixels, sizeof(last_));
      const uint32_t colors[] = {0xff000000, 0xffffffff, 0xff00ffff, 0xffffbf00};
      for (unsigned y = 0; y < P::ContentHeight; y++) {
        for (unsigned x = 0; x < P::FittedWidth; x++) {
          const unsigned i = (y * NBT_HUD_HEIGHT / P::ContentHeight) * NBT_HUD_WIDTH +
                             x * NBT_HUD_WIDTH / P::FittedWidth;
          pixels_[y * P::ContentWidth + P::PaddingX + x] =
              colors[(last_[i / 4] >> (6 - 2 * (i % 4))) & 3];
        }
      }
      driver_->changed();
    }
    return driver_->poll(reinterpret_cast<const uint8_t*>(pixels_), true,
                         static_cast<uint32_t>(now));
  }

 private:
  nbt::cluster::MapProfile profile_;
  bool active_;
  std::unique_ptr<aa_cluster::sixwb::Hud> driver_;
  uint32_t pixels_[P::ContentWidth * P::ContentHeight];
  uint8_t last_[NBT_HUD_BYTES];
};
}  // namespace hud
