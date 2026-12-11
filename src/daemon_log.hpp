// SPDX-License-Identifier: MPL-2.0
#ifndef NF_AA_DAEMON_LOG_HPP
#define NF_AA_DAEMON_LOG_HPP

#include <stddef.h>
#include <stdio.h>

namespace aa {

/* The daemon keeps its own log in the shared-memory folder (src/protocol.hpp
 * kLogFile), fresh at each start and kept after it ends. When it ends, its
 * beginning (the Wi-Fi source, Bluetooth and settings it started with) and its
 * end (what it was doing last) are copied to `out`, the manager's application
 * log, which the phone app shares. */
const size_t kLogHeadBytes = 8 * 1024;
const size_t kLogTailBytes = 16 * 1024;

/* Copies the head and tail of the file at `path` to `out`, between two marker
 * lines; the cut falls on line ends. Returns false when there is no log. */
bool copy_log_ends(const char* path, FILE* out, size_t head = kLogHeadBytes,
                   size_t tail = kLogTailBytes);

/* What the two ends leave out of a long run, and a sound problem needs: the
 * car's volume as the daemon followed it (level, floor, the source it
 * belongs to), every audio connection built or released, and the last of
 * its ten-second sound counts (gaps, drift, timing). The last
 * kLogSoundBytes of the first kind and kLogCountBytes of the second, whole
 * lines, from anywhere in the file at `path`, between two marker lines.
 * Returns false when there is no log or no such line. */
const size_t kLogSoundBytes = 8 * 1024;
const size_t kLogCountBytes = 3 * 1024;
bool copy_log_sound(const char* path, FILE* out);

/* The cluster's lines (test branch aa-cluster-probe): the cluster probe's
 * steps and the KOMBI driver's own, the last kLogClusterBytes of them, whole
 * lines from anywhere in the file at `path`, between two marker lines.
 * Returns false when there is no log or no such line. */
const size_t kLogClusterBytes = 12 * 1024;
bool copy_log_cluster(const char* path, FILE* out);

/* copy_log_ends, copy_log_sound and copy_log_cluster of the daemon's log, to
 * standard output. */
void copy_daemon_log();

}  // namespace aa

#endif  // NF_AA_DAEMON_LOG_HPP
