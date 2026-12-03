// SPDX-License-Identifier: MPL-2.0
#ifndef NF_AA_LISTENER_WATCH_HPP
#define NF_AA_LISTENER_WATCH_HPP

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

namespace aa {

/* The daemon's Android Auto port taken by a socket it no longer owns. When
 * the phone takes the Wi-Fi details but does not connect, the daemon
 * re-creates its listener; if the old one lives on in a process the daemon
 * started, its address stays taken ("could not bind ... Address already in
 * use"), the daemon falls back to every interface, and the phone's
 * connections land on the orphaned socket, which never answers: the phone
 * says it is connected and nothing follows until Android Auto is restarted
 * (car 2026-12-03, and NBT-AAD's car log #341). The adapter follows the
 * daemon's own log (src/protocol.hpp kLogFile) for that line. */
class ListenerWatch {
 public:
  ListenerWatch();
  /* A daemon (re)started: what its log holds so far is not read. */
  void reset();
  /* Reads what the daemon logged since, at most once a second; true once
   * the line came (until reset). */
  bool poll(uint64_t now_ms);

 private:
  void scan(const char* data, size_t length);

  long offset_;
  ino_t inode_;
  uint64_t next_ms_;
  size_t partial_;
  bool skip_; /* the line being read is longer than line_: not the one */
  bool seen_;
  char line_[512];
};

/* The daemon's line for a listener address taken by another socket. */
bool listener_taken_line(const char* line);

/* Sends `sig` to every other process of this process group: what the daemon
 * left once it stopped (NBT Manager starts each application in a process
 * group of its own; nothing is sent when this process does not lead its
 * group). Returns how many processes got it. */
int signal_group_leftovers(int sig);

}  // namespace aa

#endif  // NF_AA_LISTENER_WATCH_HPP
