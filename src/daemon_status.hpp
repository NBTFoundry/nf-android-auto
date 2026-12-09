// SPDX-License-Identifier: MPL-2.0
#ifndef NF_AA_DAEMON_STATUS_HPP
#define NF_AA_DAEMON_STATUS_HPP

#include <stddef.h>
#include <sys/types.h>

#include "aa_text.hpp" /* generated from src/text (make text) */

namespace aa {

/* The daemon's shared-memory folder: /dev/shmem on the head unit; on a host,
 * NF_AA_SHMEM_DIR (tests) or /dev/shm. */
const char* shmem_dir();

/* The state record: which daemon writes it and whether it is on screen. */
struct DaemonState {
  char state[24];
  pid_t pid;
  int overlay; /* 0 hidden, 1-5 on screen (src/protocol.hpp) */
  int preview; /* 1 while iDrive's favourites bar is previewed over it */
};
bool parse_state(const char* text, DaemonState* out);
bool read_state(DaemonState* out);

/* A text's English (the car's status line, the log); NULL for kTextCount. */
const char* english(TextId id);

/* What a status record says, one of the catalog's status texts:
 * T_WAITING, T_NO_WIFI_USB_ONLY, T_CONNECTING, T_CONNECTED_WIFI,
 * T_CONNECTED_USB, or a concise connection hint while waiting. kTextCount
 * for a record it cannot read. */
TextId status_of(const char* record, const char* hint_record = NULL);
/* Its English, the menu's status label (at most 24 characters); NULL for a
 * record it cannot read. */
const char* status_label(const char* record, const char* hint_record = NULL);
/* The status of the current status file (with hints), or `fallback`. */
TextId current_status(TextId fallback);
/* Why a waiting phone is stuck, a sentence for the phone page (T_HINT_*),
 * or kTextCount when connected or no actionable hint is present. */
TextId hint_of(const char* record, const char* hint_record);
/* Its English; NULL for none. */
const char* hint_detail(const char* record, const char* hint_record);
/* The hint of the current status files, or kTextCount. */
TextId current_hint();

}  // namespace aa

#endif  // NF_AA_DAEMON_STATUS_HPP
