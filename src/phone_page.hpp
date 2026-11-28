// SPDX-License-Identifier: MPL-2.0
#ifndef NF_AA_PHONE_PAGE_HPP
#define NF_AA_PHONE_PAGE_HPP

#include "nbt/app/companion.hpp"
#include "nbt/app/settings.hpp"

namespace aa {

/* The page in NBT Manager's phone app (capability `companion`, bridge 1.9):
 * the connection as the menu label says it, the Wi-Fi network and USB
 * settings, the NBT-AAD version, and Restart Android Auto. */
class PhonePage {
 public:
  PhonePage();
  /* False when the package or the manager gives no page. */
  bool init();
  bool available() const { return page_.available(); }
  /* Publishes the page (written only when it changed). `state`: the menu's
   * status label; `restarting` while a restart from the phone runs. */
  void show(const char* state, const nbt::app::Settings& settings, bool restarting);
  /* Whether the phone asked for a restart since the last call. */
  bool restart_requested();

 private:
  nbt::app::Companion page_;
};

/* The settings as the page words them: "Wi-Fi Direct", "CarPlay hotspot";
 * "on", "off". */
const char* wifi_text(const char* setting);
const char* usb_text(const char* setting);

/* The NBT-AAD version this adapter carries ("1.9.120"). */
const char* aad_version();

}  // namespace aa

#endif  // NF_AA_PHONE_PAGE_HPP
