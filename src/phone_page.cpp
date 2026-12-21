// SPDX-License-Identifier: MPL-2.0
#include "phone_page.hpp"
#include "daemon_settings.hpp"

#include <stdio.h>
#include <string.h>

#include "aad_version.h" /* generated from the pinned daemon (Makefile) */
#include "nbt/app/log.hpp"
#include "nbt/app/projection.hpp"
#include "nbt/ui/text.hpp"

namespace aa {

const char* connection_text(const char* setting) {
  setting = connection_mode(setting);
  /* An opt-in hotspot is the original NBT's own access point, not CarPlay's. */
  const TextId hotspot = nbt::app::projection.wireless_hotspot == nbt::app::kWirelessOptIn
                             ? T_WIFI_CAR_TEST
                             : T_WIFI_HOTSPOT;
  return tr(!setting                           ? T_WIFI_DIRECT
            : !strcmp(setting, "wifi-hotspot") ? hotspot
            : !strcmp(setting, "usb")          ? T_USB
                                               : T_WIFI_DIRECT);
}

const char* aad_version() {
  return NF_AA_AAD_VERSION;
}

PhonePage::PhonePage() {}

bool PhonePage::init() {
  return page_.init();
}

void PhonePage::show(TextId state, const nbt::app::Settings& settings, bool restarting,
                     TextId hint) {
  if (!page_.available()) return;
  char line[NBT_COMPANION_TEXT_MAX + 1];
  page_.begin();
  page_.title("Android Auto");
  page_.text(tr(restarting ? T_RESTARTING : state));
  if (!restarting && hint < kTextCount) page_.text(tr(hint));
  nbt::ui::textf(line, sizeof(line), tr(T_CONNECTION),
                 connection_text(settings.get("connection", "auto")));
  page_.text(line);
  snprintf(line, sizeof(line), "NBT-AAD %s", aad_version());
  page_.text(line);
  if (!restarting) page_.button("restart", tr(T_RESTART));
  (void)page_.publish();
}

bool PhonePage::restart_requested() {
  nbt::app::Companion::Event event;
  bool restart = false;
  while (page_.available() && page_.next(&event)) {
    nbt::app::log_info("phone: %s", event.id);
    restart = restart || !strcmp(event.id, "restart");
  }
  return restart;
}

}  // namespace aa
