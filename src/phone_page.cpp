// SPDX-License-Identifier: MPL-2.0
#include "phone_page.hpp"
#include "daemon_settings.hpp"

#include <stdio.h>
#include <string.h>

#include "aad_version.h" /* generated from the pinned daemon (Makefile) */
#include "nbt/app/log.hpp"

namespace aa {

const char* connection_text(const char* setting) {
  setting = connection_mode(setting);
  return !setting                           ? "Wi-Fi Direct"
         : !strcmp(setting, "wifi-hotspot") ? "Wi-Fi hotspot (CarPlay)"
         : !strcmp(setting, "usb")          ? "USB"
                                            : "Wi-Fi Direct";
}

const char* aad_version() {
  return NF_AA_AAD_VERSION;
}

PhonePage::PhonePage() {}

bool PhonePage::init() {
  return page_.init();
}

void PhonePage::show(const char* state, const nbt::app::Settings& settings, bool restarting,
                     const char* hint) {
  if (!page_.available()) return;
  char line[NBT_COMPANION_TEXT_MAX + 1];
  page_.begin();
  page_.title("Android Auto");
  page_.text(restarting ? "Restarting Android Auto" : state);
  if (!restarting && hint && hint[0]) page_.text(hint);
  snprintf(line, sizeof(line), "Connection: %s",
           connection_text(settings.get("connection", "auto")));
  page_.text(line);
  snprintf(line, sizeof(line), "NBT-AAD %s", aad_version());
  page_.text(line);
  if (!restarting) page_.button("restart", "Restart Android Auto");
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
