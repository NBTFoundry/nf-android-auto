// SPDX-License-Identifier: MPL-2.0
// Copyright (c) 2026 NBTFoundry
// The host's stand-ins for two QNX-only parts of NBT-AAD (Makefile, "Host: the
// adapter and the real daemon"): CarPlay's mm-renderer (src/mmr_launch.cpp:
// QNX spawn and procfs) and the cluster's video (src/cluster/video/bridge.cpp:
// QNX Screen and channels). Neither is on the wireless path; every method a
// newer NBT-AAD adds to their headers needs a line here (the link then fails).
#include "cluster/video/bridge.hpp"
#include "mmr_launch.hpp"

namespace nbt {
namespace mmr {

bool Launcher::adopt() {
  return false;
}
bool Launcher::start() {
  return false;
}
bool Launcher::alive() {
  return false;
}
void Launcher::stop() {}
void Launcher::forget() {
  pid_ = 0;
  child_ = false;
}
int Launcher::findRunning() {
  return 0;
}
int Launcher::findCarPlayHelper() {
  return 0;
}
bool Launcher::pidIsRenderer(int) {
  return false;
}

}  // namespace mmr
}  // namespace nbt

extern "C" {
void idriver_cluster_configure_acks(ClusterAck) {}
void idriver_cluster_drain_acks(void*) {}
void idriver_cluster_tick(void*) {}
unsigned idriver_cluster_ack_window() {
  return 0;
}
void idriver_cluster_init(ClusterSetup, ClusterFocus) {}
int idriver_cluster_receive(void*, unsigned, const uint8_t*, size_t) {
  return 0;
}
void idriver_cluster_end() {}
const uint8_t* idriver_cluster_manifest(const uint8_t*, size_t) {
  return 0;
}
void idriver_cluster_card_media(const char*, const char*, const char*, unsigned, unsigned,
                                unsigned) {}
void idriver_cluster_card_art(const uint8_t*, size_t) {}
void idriver_cluster_card_guidance(bool) {}
void idriver_cluster_card_temps(int, int, int) {}
void idriver_cluster_card_oem(bool) {}
}
