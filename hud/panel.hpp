// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "cluster/display.hpp"
#include "nbt/hud_wire.h"
#include <stdio.h>
#include <string.h>

namespace hud {
using namespace nbt::kombinav;

inline std::string instruments(const nbt_hud_frame& f) {
  char line[40] = "", gear[8] = "";
  if (f.detail && f.detail <= 3) snprintf(gear, sizeof(gear), "%c", " PRN"[f.detail]);
  if (f.detail >= 4) snprintf(gear, sizeof(gear), "%u", unsigned(f.detail - 3));
  if (nbt_hud_number(f) == UINT32_MAX) return gear;
  snprintf(line, sizeof(line), "%u RPM%s%s", unsigned(nbt_hud_number(f)), gear[0] ? "  " : "",
           gear);
  return line;
}
inline NavView turn(const nbt_hud_frame& f) {
  NavView v;
  v.aa_type = f.detail;
  v.road = f.label;
  const unsigned m = nbt_hud_number(f);
  v.has_step_m = true;
  v.step_m = m;
  char distance[16];
  if (m < 1000) {
    v.aa_unit = 1;
    snprintf(distance, sizeof(distance), "%u", m);
  } else {
    v.aa_unit = 2;
    if (m < 10000)
      snprintf(distance, sizeof(distance), "%u.%u", m / 1000, (m / 100) % 10);
    else
      snprintf(distance, sizeof(distance), "%u", m / 1000);
  }
  v.dist_text = distance;
  return v;
}
// CDS is change-driven. Only an explicit idle answer permits drawing.
inline bool idle(const char* value) {
  if (!value) return false;
  char compact[64];
  unsigned n = 0;
  bool quoted = false;
  for (; *value; ++value) {
    if (*value == '"') quoted = !quoted;
    if (!quoted && *value == ' ') continue;
    if (n >= sizeof(compact) - 1) return false;
    compact[n++] = *value;
  }
  compact[n] = 0;
  return !strcmp(compact, "0") || !strcmp(compact, "{\"guidanceStatus\":0}");
}
class Panel {
 public:
  explicit Panel(ClusterDisplay& display) : display_(display), kind_(0), retry_(0) {}
  bool available(uint64_t now) const {
    return now >= retry_ && display_.ready() && !display_.factoryActive();
  }
  void apply(const nbt_hud_frame& f, uint64_t now, bool factoryIdle) {
    if (!factoryIdle || display_.factoryActive() || f.kind == NBT_HUD_YIELD) {
      // Cancelling here could erase the incoming owner's route.
      forget();
      return;
    }
    if (now < retry_) return;
    if (!nbt_hud_valid(f, now) || !f.kind || f.kind > NBT_HUD_TURN) {
      clear(now);
      return;
    }
    if (!display_.ready()) {
      forget();
      return;
    }
    // A turn and an idle line occupy the same surface. Invalidate the
    // driver’s cached idle line when switching modes.
    if (kind_ && (kind_ == NBT_HUD_TURN) != (f.kind == NBT_HUD_TURN)) {
      clear(now);
      if (kind_) return;
    }
    const double t = now / 1000.0;
    ClusterDisplay::Result r = ClusterDisplay::kOk;
    if (f.kind == NBT_HUD_TURN) {
      const NavView next = turn(f);
      const bool first = kind_ != NBT_HUD_TURN;
      const bool changed = first || !next.sameManeuver(view_);
      if (changed || display_.sameManeuver(next, t))
        r = display_.showManeuver(next, t, changed, first);
      else if (!next.sameDistance(view_))
        r = display_.updateDistance(next, t);
      else
        r = display_.keepUp(next, t);
      view_ = next;
    } else {
      const std::string line =
          display_.idleText(f.kind == NBT_HUD_TEXT ? std::string(f.label) : instruments(f));
      if (line.empty()) {
        clear(now);
        return;
      }
      r = display_.showIdleText(line, t);
    }
    kind_ = f.kind;
    if (r != ClusterDisplay::kOk) {
      clear(now);
      retry_ = now + 5000;
    }
  }

 private:
  void forget() {
    if (kind_ || display_.sentAny()) display_.forget();
    kind_ = 0;
  }
  void clear(uint64_t now) {
    if (display_.sentAny() && !display_.factoryActive() && !display_.clear(NULL)) {
      retry_ = now + 5000;
      return;
    }
    forget();
  }
  ClusterDisplay& display_;
  NavView view_;
  unsigned kind_;
  uint64_t retry_;
};
}  // namespace hud
