// SPDX-License-Identifier: MPL-2.0
#ifndef NF_AA_PHONE_PAGE_HPP
#define NF_AA_PHONE_PAGE_HPP

#include "nbt/app/companion.hpp"
#include "nbt/app/settings.hpp"

#include "aa_text.hpp" /* generated from src/text (make text) */

namespace aa {

/* The page in NBT Manager's phone app (capability `companion`, bridge 1.9):
 * the connection as the menu label says it, the Connection setting, the
 * NBT-AAD version, and Restart Android Auto. */
class PhonePage {
 public:
  PhonePage();
  /* False when the package or the manager gives no page. */
  bool init();
  bool available() const { return page_.available(); }
  /* Publishes the page (written only when it changed), in the language set
   * in NBT Manager. `state`: the status (status_of()); `restarting` while a
   * restart from the phone runs; `hint` explaining a waiting stall
   * (hint_of(), kTextCount for none). */
  void show(TextId state, const nbt::app::Settings& settings, bool restarting,
            TextId hint = kTextCount);
  /* Whether the phone asked for a restart since the last call. */
  bool restart_requested();

 private:
  nbt::app::Companion page_;
};

/* The Connection setting as the page words it, in the language shown: "Wi-Fi
 * Direct", "Wi-Fi hotspot (CarPlay)" (the original NBT: "Car Wi-Fi (test)"),
 * "USB". */
const char* connection_text(const char* setting);

/* The NBT-AAD version this adapter carries ("1.9.120"). */
const char* aad_version();

}  // namespace aa

#endif  // NF_AA_PHONE_PAGE_HPP
