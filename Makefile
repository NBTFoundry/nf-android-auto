# SPDX-License-Identifier: MPL-2.0
SHELL := /bin/bash

# QNX_CPU=x86: the original NBT (prototype, docs/original-nbt.md), its own folder.
BUILD_DIR ?= $(if $(filter x86,$(QNX_CPU)),build/x86,build)
OBJ_DIR := $(BUILD_DIR)/obj

# Releases: the vX.Y.Z tag gives the version and the sequence (release.yml).
# A local package names both; the sequence must rise with every package
# installed on a car (the manager refuses one that does not).
APP_VERSION ?=
APP_SEQ ?=
APP_KEY ?=
# Sibling NBTFoundry checkouts; override as needed. The SDK is built into
# $(BUILD_DIR)/sdk; the manager is only needed for packaging and its checks.
NBT_SDK_DIR ?= ../sdk
NBT_MGR_DIR ?= ../manager
CXX ?= g++
PYTHON ?= python3

NBT_SDK_BUILD_DIR := $(abspath $(BUILD_DIR))/sdk
include $(NBT_SDK_DIR)/nbt-sdk.mk

# --- NBT-AAD (third_party/nbt-aad: our fork, v1.9.125 + seams S1, S6 and S7) ---
AAD_ROOT := third_party/nbt-aad
AAD_DIR := $(AAD_ROOT)/milestone-7

# --- The adapter ---
LIB_SRC := src/daemon.cpp src/daemon_bridge.cpp src/daemon_log.cpp src/daemon_settings.cpp \
	src/daemon_status.cpp src/listener_watch.cpp src/phone_page.cpp src/touch_relay.cpp src/aa_text.cpp
APP_SRC := $(LIB_SRC) src/main.cpp
GEN_DIR := $(BUILD_DIR)/gen
# The NBT-AAD version the pin builds (its NBT_AAD_BUILD), for the phone page.
AAD_VERSION_H := $(GEN_DIR)/aad_version.h
# NBT-AAD's own car-data reader (rhmiapp/cds_parse.hpp, PolyForm NC like the package).
APP_INC := $(NBT_SDK_INC) -Isrc -I$(GEN_DIR) -I$(AAD_DIR)/rhmiapp
APP_CXXFLAGS := -std=c++11 -O2 -Wall -Wextra -Werror -fno-exceptions -fno-rtti $(CXXFLAGS)
objs = $(patsubst %.cpp,$(OBJ_DIR)/$(1)/%.o,$(2))
# Each kind of object rebuilds when its compile command changes (the SDK's
# nbt-stamp.mk; the stamps are written at the end of this file).
stamp = $(OBJ_DIR)/$(1).stamp
ifeq ($(value nbt_stamp),)
$(error $(NBT_SDK_ROOT) has no nbt-stamp.mk: update that SDK checkout)
endif
HOST_COMPILE = $(CXX) $(APP_INC) $(APP_CXXFLAGS)
ASAN_COMPILE = $(HOST_COMPILE) $(ASAN_FLAGS)

HOST_ADAPTER := $(BUILD_DIR)/adapter-host
HOST_APP := $(BUILD_DIR)/nbt-android-auto-host
ASAN_ADAPTER := $(BUILD_DIR)/adapter-asan
ASAN_APP := $(BUILD_DIR)/nbt-android-auto-asan
UNIT_TEST := $(BUILD_DIR)/adapter-test
# The seams on the host: S1, NBT-AAD's folders under NBT_DATA_DIR; S6, its
# MOST client over a socket pair; S7, its video through the SDK's decoder;
# S8, its knob input from the manager's controller states; S11, the panel
# composed by the manager.
MANAGED_PATHS_TEST := $(BUILD_DIR)/managed-paths-test
MOST_BRIDGE_TEST := $(BUILD_DIR)/most-bridge-test
SDK_VIDEO_TEST := $(BUILD_DIR)/sdk-video-test
CONTROLLER_FEED_TEST := $(BUILD_DIR)/controller-feed-test
AUDIO_SEAMS_TEST := $(BUILD_DIR)/audio-seams-test
PANEL_MANAGED_TEST := $(BUILD_DIR)/panel-managed-test
SOMEIP_LINK_TEST := $(BUILD_DIR)/someip-link-test
CLUSTER_AUTO_TEST := $(BUILD_DIR)/cluster-auto-test
TLS_SEAM_TEST := $(BUILD_DIR)/tls-seam-test
DSI_BRIDGE_TEST := $(BUILD_DIR)/dsi-bridge-test
USB_MANAGED_TEST := $(BUILD_DIR)/usb-managed-test
FAVOURITE_CAPTURE_TEST := $(BUILD_DIR)/favourite-capture-test
WIFI_RETRY_TEST := $(BUILD_DIR)/wifi-retry-test
WIFI_RECONNECT_TEST := $(BUILD_DIR)/wifi-reconnect-test
QNX_ADAPTER := $(BUILD_DIR)/adapter-qnx
QNX_DAEMON := $(BUILD_DIR)/nbt-aad-qnx
QNX_APP := $(BUILD_DIR)/nbt-android-auto-qnx
FAKE_DAEMON := tests/fake_nbt_aad.py
ASAN_FLAGS := -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer

.PHONY: all host test test-asan test-upstream check-protocol check-static-init check-text text \
	format qnx qnx-check package package-args notice clean

all: host test

$(AAD_VERSION_H): $(AAD_DIR)/src/main.cpp tools/aad_version.py
	@mkdir -p $(dir $@)
	$(PYTHON) tools/aad_version.py $< $@

$(foreach kind,host asan qnx,$(OBJ_DIR)/$(kind)/src/phone_page.o): $(AAD_VERSION_H)

# --- Host (Linux): the adapter with a fake daemon appended ---
$(OBJ_DIR)/host/%.o: %.cpp $(call stamp,host)
	@mkdir -p $(dir $@)
	$(HOST_COMPILE) -MMD -MP -c $< -o $@

$(OBJ_DIR)/asan/%.o: %.cpp $(call stamp,asan)
	@mkdir -p $(dir $@)
	$(ASAN_COMPILE) -MMD -MP -c $< -o $@

# The SDK's texts without its UI kit (no LVGL): the phone page's languages.
$(HOST_ADAPTER): $(call objs,host,$(APP_SRC)) $(NBT_SDK_TEXT_HOST_LIBS)
	$(CXX) $^ $(LDFLAGS) $(NBT_SDK_HOST_LDLIBS) -o $@

$(ASAN_ADAPTER): $(call objs,asan,$(APP_SRC)) $(NBT_SDK_TEXT_ASAN_LIBS)
	$(CXX) $(ASAN_FLAGS) $^ $(LDFLAGS) $(NBT_SDK_HOST_LDLIBS) -o $@

# The stand-in as the adapter sees the real daemon: a program carrying the
# audio library (tools/host_daemon.py).
HOST_DAEMON := $(BUILD_DIR)/fake-nbt-aad
$(HOST_DAEMON): $(FAKE_DAEMON) tools/host_daemon.py
	@mkdir -p $(dir $@)
	$(PYTHON) tools/host_daemon.py $(NBT_SDK_ROOT)/tools $(PYTHON) $(FAKE_DAEMON) $@

$(HOST_APP): $(HOST_ADAPTER) $(HOST_DAEMON)
	$(NBT_SDK_APPEND) $(HOST_ADAPTER) $(HOST_DAEMON) $@

$(ASAN_APP): $(ASAN_ADAPTER) $(HOST_DAEMON)
	$(NBT_SDK_APPEND) $(ASAN_ADAPTER) $(HOST_DAEMON) $@

$(UNIT_TEST): $(call objs,host,tests/adapter_test.cpp $(LIB_SRC)) $(NBT_SDK_TEXT_HOST_LIBS)
	$(CXX) $^ $(LDFLAGS) $(NBT_SDK_HOST_LDLIBS) -o $@

# NBT-AAD's files carry no include lines of ours: the seams' headers come first,
# from one header of the fork's (docs/upstream-interface.md).
AAD_SEAMS := -include $(abspath $(AAD_DIR)/src/nbtfoundry_seams.hpp)

$(MOST_BRIDGE_TEST): tests/most_bridge_test.cpp $(AAD_DIR)/src/most/client.cpp $(AAD_DIR)/src/most/bridge.cpp \
		$(AAD_DIR)/src/dsi_client.cpp $(NBT_SDK_ROOT)/src/readers/most_wire.cpp
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++11 -O1 -g -w -DNBT_MOST_BRIDGE $(AAD_SEAMS) -I$(AAD_DIR)/src -I$(AAD_DIR)/include -I$(NBT_SDK_ROOT)/include \
		$^ -ldl -lpthread -o $@

$(MANAGED_PATHS_TEST): tests/managed_paths_test.cpp $(AAD_DIR)/src/nbt_paths.hpp $(AAD_DIR)/src/nbt_paths_managed.hpp
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++11 -O1 -g -Wall $(AAD_SEAMS) -I$(AAD_DIR)/src -I$(AAD_DIR)/include $< -o $@

$(PANEL_MANAGED_TEST): tests/panel_managed_test.cpp $(AAD_DIR)/src/panel_managed.hpp
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++11 -O1 -g -Wall -Wextra -Werror $(AAD_SEAMS) -I$(AAD_DIR)/src $< -o $@

$(SOMEIP_LINK_TEST): tests/someip_link_test.cpp $(AAD_DIR)/src/cluster/someip_link.hpp $(NBT_SDK_HOST_LIBS)
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++11 -O1 -g -Wall -Wextra -Werror $(AAD_SEAMS) -I$(AAD_DIR)/src $(NBT_SDK_INC) tests/someip_link_test.cpp \
		$(NBT_SDK_HOST_LIBS) $(NBT_SDK_HOST_LDLIBS) -o $@

# S14: NBT-AAD's AACryptor on the SDK's TLS client, against an mbedTLS server
# (the SDK's copy and configuration, its test certificate for the phone).
$(TLS_SEAM_TEST): tests/tls_seam_test.cpp $(AAD_DIR)/src/aa_cryptor.cpp $(AAD_DIR)/src/aa_cryptor_sdk.cpp \
		$(NBT_SDK_TLS_HOST_LIBS)
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++11 -O1 -g -w -DNBT_SDK_TLS $(AAD_SEAMS) -I$(AAD_DIR)/src -I$(NBT_SDK_ROOT)/include \
		-I$(NBT_SDK_ROOT)/third_party/mbedtls/include -I$(NBT_SDK_ROOT)/src/tls \
		-DMBEDTLS_CONFIG_FILE='"nbt_mbedtls_config.h"' $^ -o $@

# S15: NBT-AAD's DsiClient over a fake manager's `dsi` channel (the SDK's
# nbt::app::Dsi), and without NBT_DSI_FD.
$(DSI_BRIDGE_TEST): tests/dsi_bridge_test.cpp $(AAD_DIR)/src/dsi_client.cpp $(AAD_DIR)/src/dsi_bridge.cpp \
		$(AAD_DIR)/src/dsi_bridge.hpp $(NBT_SDK_HOST_LIBS)
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++11 -O1 -g -w -DNBT_DSI_BRIDGE $(AAD_SEAMS) -I$(AAD_DIR)/src -I$(AAD_DIR)/include $(NBT_SDK_INC) \
		tests/dsi_bridge_test.cpp $(AAD_DIR)/src/dsi_client.cpp $(AAD_DIR)/src/dsi_bridge.cpp \
		$(NBT_SDK_HOST_LIBS) $(NBT_SDK_HOST_LDLIBS) -ldl -o $@

# S16: NBT-AAD's UsbDirect over a fake manager's `accessory` channel (the SDK's
# nbt::app::Accessory), and without NBT_ACCESSORY_FD.
$(USB_MANAGED_TEST): tests/usb_managed_test.cpp tests/usb_direct_host.cpp $(AAD_DIR)/src/usb_managed.cpp \
		$(AAD_DIR)/src/usb_managed.hpp $(NBT_SDK_HOST_LIBS)
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++11 -O1 -g -w -DNBT_USB_MANAGED $(AAD_SEAMS) -I$(AAD_DIR)/src -I$(AAD_DIR)/include $(NBT_SDK_INC) \
		tests/usb_managed_test.cpp tests/usb_direct_host.cpp $(AAD_DIR)/src/usb_managed.cpp \
		$(NBT_SDK_HOST_LIBS) $(NBT_SDK_HOST_LDLIBS) -o $@

$(CLUSTER_AUTO_TEST): tests/cluster_auto_test.cpp $(AAD_DIR)/src/cluster/cluster_auto.cpp $(AAD_DIR)/src/most/client.cpp \
		$(AAD_DIR)/src/most/bridge.cpp $(AAD_DIR)/src/dsi_client.cpp $(NBT_SDK_ROOT)/src/readers/most_wire.cpp
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++11 -O1 -g -w -DNBT_MOST_BRIDGE -DNBT_CLUSTER_AUTO $(AAD_SEAMS) -I$(AAD_DIR)/src -I$(AAD_DIR)/include \
		-I$(NBT_SDK_ROOT)/include $^ -ldl -lpthread -o $@

$(SDK_VIDEO_TEST): tests/sdk_video_test.cpp $(AAD_DIR)/src/video_sdk.cpp $(AAD_DIR)/src/video_sdk.hpp \
		$(AAD_DIR)/src/nbt_env.hpp $(NBT_SDK_HOST_LIBS)
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++11 -O1 -g -Wall -Wextra -Werror -DNBT_SDK_VIDEO_HOST_TEST $(AAD_SEAMS) -I$(AAD_DIR)/src -I$(AAD_DIR)/include \
		$(NBT_SDK_INC) -I$(NBT_SDK_ROOT)/src tests/sdk_video_test.cpp $(AAD_DIR)/src/video_sdk.cpp \
		$(NBT_SDK_HOST_LIBS) $(NBT_SDK_HOST_LDLIBS) -o $@

FEED_SRCS := $(addprefix $(AAD_DIR)/src/,car/controller_feed.cpp car/ccs_input.cpp car/input_activity.cpp \
	most/client.cpp most/bridge.cpp dsi_client.cpp) $(addprefix $(NBT_SDK_ROOT)/src/readers/,most_wire.cpp \
	controller_wire.cpp controller_input.cpp)
$(CONTROLLER_FEED_TEST): tests/controller_feed_test.cpp $(FEED_SRCS) $(AAD_DIR)/src/car/controller_feed.hpp
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++11 -O1 -g -w -DNBT_MOST_BRIDGE -DNBT_CONTROLLER_FEED $(AAD_SEAMS) -I$(AAD_DIR)/src -I$(AAD_DIR)/include \
		-I$(NBT_SDK_ROOT)/include tests/controller_feed_test.cpp $(FEED_SRCS) -ldl -lpthread -o $@

# S24: the favourites strip's LayerManagerControl commands over a fake
# manager's `capture` channel (the SDK's nbt::app::Capture).
$(FAVOURITE_CAPTURE_TEST): tests/favourite_capture_test.cpp $(AAD_DIR)/src/favourite_capture.cpp \
		$(AAD_DIR)/src/favourite_capture.hpp $(NBT_SDK_HOST_LIBS)
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++11 -O1 -g -Wall -Wextra -Werror -DNBT_FAVOURITE_CAPTURE $(AAD_SEAMS) -I$(AAD_DIR)/src $(NBT_SDK_INC) \
		tests/favourite_capture_test.cpp $(AAD_DIR)/src/favourite_capture.cpp $(NBT_SDK_HOST_LIBS) $(NBT_SDK_HOST_LDLIBS) -o $@

# S25: the wireless start's handshake variant, its wait and its re-registration
# (bluetooth_manager.cpp's sppPhoneAsking stands in the test).
$(WIFI_RETRY_TEST): tests/wifi_retry_test.cpp $(AAD_DIR)/src/wifi_retry.cpp $(AAD_DIR)/src/wifi_retry.hpp
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++11 -O1 -g -Wall -Wextra -Werror -DNBT_WIFI_RETRY $(AAD_SEAMS) -I$(AAD_DIR)/src -I$(AAD_DIR)/include \
		$(NBT_SDK_INC) tests/wifi_retry_test.cpp $(AAD_DIR)/src/wifi_retry.cpp -lpthread -o $@

# S25 with NBT-AAD's wireless start: a fake phone that comes back after a
# session with its own start (issue #2), link after link as the wireless thread.
$(WIFI_RECONNECT_TEST): tests/wifi_reconnect_test.cpp $(AAD_DIR)/src/wifi_retry.cpp $(AAD_DIR)/src/wifi_retry.hpp \
		$(AAD_DIR)/src/wireless_setup.cpp $(AAD_DIR)/src/wireless_setup.hpp
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++11 -O1 -g -Wall -Wextra -Werror -DNBT_WIFI_RETRY $(AAD_SEAMS) -I$(AAD_DIR)/src -I$(AAD_DIR)/include \
		$(NBT_SDK_INC) tests/wifi_reconnect_test.cpp $(AAD_DIR)/src/wifi_retry.cpp $(AAD_DIR)/src/wireless_setup.cpp \
		-lpthread -o $@

AUDIO_SEAMS_SRCS := $(addprefix $(AAD_DIR)/src/audio/,speech_mix.cpp mic_feed.cpp mic_uplink.cpp mic_gain.cpp a2i_stream.cpp \
	pcm_ring.cpp audio_route.cpp audio_route_sdk.cpp)
$(AUDIO_SEAMS_TEST): tests/audio_seams_test.cpp $(AUDIO_SEAMS_SRCS) $(AAD_DIR)/src/audio/speech_mix.hpp \
		$(AAD_DIR)/src/audio/mic_feed.hpp $(AAD_DIR)/src/audio/mic_uplink.hpp $(AAD_DIR)/src/audio/audio_route_sdk.hpp \
		$(NBT_SDK_HOST_LIBS)
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++11 -O1 -g -w -DNBT_SPEECH_MIX -DNBT_MIC_FEED -DNBT_AUDIO_ROUTE_SDK $(AAD_SEAMS) -I$(AAD_DIR)/src -I$(AAD_DIR)/include \
		$(NBT_SDK_INC) tests/audio_seams_test.cpp $(AUDIO_SEAMS_SRCS) $(NBT_SDK_HOST_LIBS) $(NBT_SDK_HOST_LDLIBS) -o $@

host: $(HOST_APP) $(UNIT_TEST) $(MANAGED_PATHS_TEST) $(MOST_BRIDGE_TEST) $(SDK_VIDEO_TEST) $(CONTROLLER_FEED_TEST) \
	$(AUDIO_SEAMS_TEST) $(PANEL_MANAGED_TEST) $(SOMEIP_LINK_TEST) $(CLUSTER_AUTO_TEST) $(TLS_SEAM_TEST) \
	$(DSI_BRIDGE_TEST) $(USB_MANAGED_TEST) $(FAVOURITE_CAPTURE_TEST) $(WIFI_RETRY_TEST) $(WIFI_RECONNECT_TEST)

test: host check-protocol check-text
	$(UNIT_TEST)
	$(MANAGED_PATHS_TEST)
	$(MOST_BRIDGE_TEST)
	$(SDK_VIDEO_TEST)
	$(CONTROLLER_FEED_TEST)
	$(AUDIO_SEAMS_TEST)
	$(PANEL_MANAGED_TEST)
	$(SOMEIP_LINK_TEST)
	$(CLUSTER_AUTO_TEST)
	NBT_TLS_TEST_DATA=$(NBT_SDK_ROOT)/tests/data/tls $(TLS_SEAM_TEST)
	$(DSI_BRIDGE_TEST)
	$(USB_MANAGED_TEST)
	$(FAVOURITE_CAPTURE_TEST)
	$(WIFI_RETRY_TEST)
	$(WIFI_RECONNECT_TEST)
	$(UNIT_TEST_NBT)
	NF_AA_APP=$(abspath $(HOST_APP)) NBT_MGR_DIR=$(abspath $(NBT_MGR_DIR)) \
		$(PYTHON) -m unittest discover -s tests -v

test-asan: $(ASAN_APP)
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
		NF_AA_APP=$(abspath $(ASAN_APP)) $(PYTHON) -m unittest discover -s tests -v -k Adapter

# NBT-AAD's own host tests, at the pin.
test-upstream:
	AAD_HOST_CXX="$(CXX)" AAD_SEAMS_HEADER=$(abspath $(AAD_DIR)/src/nbtfoundry_seams.hpp) \
		$(MAKE) -C $(AAD_DIR)/tests check HOST_CXX=$(abspath tools/aad_host_cxx.sh)

# Every fact src/protocol.hpp and src/settings.def hold about the daemon is
# still in the pinned sources.
check-protocol:
	$(PYTHON) tools/check_protocol.py --upstream $(AAD_DIR)
	$(PYTHON) tools/package_args.py --check release/package.base src/settings.def $(AAD_DIR) release/package.args
	$(PYTHON) tools/package_args.py --check --x86 release/package.base src/settings.def $(AAD_DIR) \
		release/package-x86.args

# The phone page's texts (src/text/*.txt, seven languages) into src/aa_text.hpp
# and src/aa_text.cpp, with the SDK's generator (its docs/ui.md, "Texts"):
# make text after changing one; make check-text (in make test) fails when stale.
TEXT_ARGS := --catalog src/text --header src/aa_text.hpp --source src/aa_text.cpp \
	--include aa_text.hpp --namespace aa --guard NF_AA_TEXT_HPP
text:
	$(PYTHON) $(NBT_SDK_ROOT)/tools/ui_text.py $(TEXT_ARGS)
check-text:
	$(PYTHON) $(NBT_SDK_ROOT)/tools/ui_text.py $(TEXT_ARGS) --check

check-static-init: $(call objs,host,$(APP_SRC))
	@set -e; \
	for obj in $^; do \
		ctors="$$(readelf -S "$$obj" | awk '/\.init_array|\.ctors/ {print $$2}')"; \
		if test -n "$$ctors"; then echo "ERROR: static constructor section in $$obj: $$ctors"; exit 1; fi; \
	done; \
	echo "OK: no .init_array/.ctors in the adapter's objects"

format:
	clang-format -i $(filter-out src/aa_text.%,$(wildcard src/*.cpp src/*.hpp)) tests/*.cpp

# --- QNX (head unit, ARMv7): the adapter with the real daemon appended, both
# ordinary QNX programs built with the NBT toolchain's QNX target: no QNX SDP
# (module/flags.mk in the SDK; "make -C ../sdk toolchain" once). ---
QNX_APP_CXXFLAGS = $(NBT_QNX_CXXFLAGS) $(NBT_QNX_SDK_INC) -O2 -std=c++11 -Wall -Wextra -Werror \
	-fno-exceptions -fno-rtti $(APP_INC)
QNX_COMPILE = $(NBT_QNX_CXX) $(QNX_APP_CXXFLAGS)

$(OBJ_DIR)/qnx/%.o: %.cpp $(call stamp,qnx)
	@mkdir -p $(dir $@)
	$(QNX_COMPILE) -MMD -MP -c $< -o $@

$(QNX_ADAPTER)-unstripped: $(call objs,qnx,$(APP_SRC)) $(NBT_SDK_TEXT_QNX_LIBS)
	$(call nbt_qnx_link,$@,$(filter %.o %.a,$^),$(if $(NBT_SDK_SCREEN),$(NBT_SDK_QNX_LDLIBS),$(NBT_SDK_PROJECTION_LDLIBS)))

$(QNX_ADAPTER): $(QNX_ADAPTER)-unstripped
	$(NBT_LLVM_BIN)/llvm-strip -o $@ $<

# The daemon: NBT-AAD's sources as its Makefile lists them, with its include
# directories and libraries (its own flags are QNX compiler options). Its
# objects stay in this build directory.
aad_var = $(shell $(MAKE) -s --no-print-directory -C $(AAD_DIR) -f Makefile -f $(abspath tools/print_var.mk) print-$(1))
# Plus our fork's own files, which NBT-AAD's Makefile does not list (seams
# kept in new files: docs/upstream-interface.md).
# NBT_MANAGER_ONLY (seam S17): src/audio/a2i_off.cpp in place of its A2I streams.
AAD_SRCS := $(filter-out src/audio/a2i_stream.cpp,$(call aad_var,SRCS)) src/most/bridge.cpp src/video_sdk.cpp \
	src/car/controller_feed.cpp src/audio/speech_mix.cpp src/audio/mic_feed.cpp src/cluster/cluster_auto.cpp \
	src/aa_cryptor_sdk.cpp src/dsi_bridge.cpp src/usb_managed.cpp src/audio/a2i_off.cpp src/car_link_managed.cpp \
	src/car_profile_sdk.cpp src/audio/audio_route_sdk.cpp src/favourite_capture.cpp src/wifi_retry.cpp
AAD_CSRCS := $(call aad_var,CSRCS)
AAD_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/qnx-aad/%.o,$(AAD_SRCS)) $(patsubst %.c,$(OBJ_DIR)/qnx-aad/%.o,$(AAD_CSRCS))
# src/compat: QNX headers the NBT toolchain lacks (net/bpf.h, ifaddrs.h).
AAD_INC := -I$(AAD_DIR)/include -I$(AAD_DIR)/src -Isrc/compat
AAD_LDLIBS := --gc-sections -rpath /opt/mm/lib:/lib:/usr/lib $(NBT_SDK_PROJECTION_LDLIBS)
# NBT_MOST_BRIDGE: its MOST client over the manager's socket when granted
# (seam S6), with the SDK's copy of the record codec (nbt/most_wire.h, linked
# from the SDK's library). NBT_SDK_VIDEO: its video through the SDK's decoder
# (seam S7; NBT_VIDEO_DECODER=aad, the "Video decoder" setting, its own).
# NBT_CONTROLLER_FEED: its knob input from the manager's controller states
# when granted (seam S8), read on the S6 client's thread. NBT_SPEECH_MIX: its
# voice prompts through the manager's mixer (seam S9). NBT_MIC_FEED: the car's
# microphone from the manager when granted (seam S10). NBT_MANAGED_PANEL: no
# LayerManagerControl for its surfaces when the manager composes them (S11).
# NBT_SOMEIP_LINK: its KOMBI connections through the manager when granted
# (seam S12, the SDK's nbt::app::Someip). NBT_CLUSTER_AUTO: NBT_CLUSTER=auto
# picks the cluster driver from the MOST registry (seam S13). NBT_SDK_TLS: its
# TLS on the SDK's client (libnbt-tls) instead of the car's OpenSSL (S14).
# NBT_DSI_BRIDGE: its DSI clients (Bluetooth, the speech scenario) held by the
# manager when granted (seam S15, the SDK's nbt::app::Dsi). NBT_USB_MANAGED:
# phones on USB through the manager when granted (seam S16, the SDK's
# nbt::app::Accessory). NBT_CAR_LINK_MANAGED: the wireless start's Wi-Fi
# facts and Bluetooth serial links, and the gesture camera's and the KOMBI's
# packet copies through the manager (seams S18-S20: nbt::app::Wifi, Spp, Tap).
# NBT_CAR_PROFILE_SDK: carplay.ini through the SDK, the panel size from QNX
# Screen, no LayerManagerControl (seam S21). NBT_ROUTE_MANAGED: iDrive's route
# guidance from the manager's car data, no sloginfo (seam S22).
# NBT_AUDIO_ROUTE_SDK: its audioconn runs through the SDK (seam S23).
# NBT_FAVOURITE_CAPTURE: its favourites strip from the manager's copies of
# iDrive's bar, no LayerManagerControl (seam S24, nbt::app::Capture).
# NBT_WIFI_RETRY: the wireless start answers a phone that starts over at once,
# tries first the handshake variant that last connected, and registers the
# Bluetooth service again for a phone stuck on a start of its own (seam S25).
AAD_SEAM_DEFS := -DNBT_MOST_BRIDGE \
	-DNBT_SDK_VIDEO -DNBT_CONTROLLER_FEED -DNBT_SPEECH_MIX -DNBT_MIC_FEED -DNBT_MANAGED_PANEL \
	-DNBT_SOMEIP_LINK -DNBT_CLUSTER_AUTO -DNBT_SDK_TLS -DNBT_DSI_BRIDGE -DNBT_USB_MANAGED -DNBT_CAR_LINK_MANAGED \
	-DNBT_CAR_PROFILE_SDK -DNBT_ROUTE_MANAGED -DNBT_AUDIO_ROUTE_SDK -DNBT_FAVOURITE_CAPTURE -DNBT_WIFI_RETRY -DNBT_MANAGER_ONLY
AAD_CXX_COMPILE = $(NBT_QNX_CXX) $(NBT_QNX_CXXFLAGS) -O2 -std=gnu++11 -w $(AAD_INC) -include nbt/app/projection.hpp $(AAD_SEAMS) \
	$(AAD_SEAM_DEFS) -ffunction-sections -fdata-sections -idirafter $(NBT_SDK_ROOT)/include
AAD_C_COMPILE = $(NBT_QNX_CC) $(NBT_QNX_CFLAGS) -O2 -std=gnu99 -w -ffunction-sections -fdata-sections $(AAD_INC)

$(OBJ_DIR)/qnx-aad/%.o: $(AAD_DIR)/%.cpp $(call stamp,qnx-aad)
	@mkdir -p $(dir $@)
	$(AAD_CXX_COMPILE) -MMD -MP -c $< -o $@

$(OBJ_DIR)/qnx-aad/%.o: $(AAD_DIR)/%.c $(call stamp,qnx-aad)
	@mkdir -p $(dir $@)
	$(AAD_C_COMPILE) -MMD -MP -c $< -o $@

$(QNX_DAEMON)-unstripped: $(AAD_OBJS) $(NBT_SDK_QNX_LIBS) $(NBT_SDK_H264_QNX_LIBS)
	$(call nbt_qnx_link,$@,$(AAD_OBJS) $(NBT_SDK_TLS_QNX_LIBS) $(NBT_SDK_LIB_DIR)/libnbt-sdk-qnx.a $(NBT_SDK_H264_QNX_LIBS),$(AAD_LDLIBS))

$(QNX_DAEMON): $(QNX_DAEMON)-unstripped
	$(NBT_LLVM_BIN)/llvm-strip -o $@ $<

# The SDK's nbt-asound.so, the libasound the daemon loads for native audio
# (src/protocol.hpp): appended to the daemon, which the adapter carries.
QNX_ASOUND := $(BUILD_DIR)/nbt-asound.so
QNX_DAEMON_ASOUND := $(BUILD_DIR)/nbt-aad-asound-qnx

$(QNX_ASOUND): $(NBT_SDK_ASOUND)
	$(NBT_LLVM_BIN)/llvm-strip -o $@ $<

$(QNX_DAEMON_ASOUND): $(QNX_DAEMON) $(QNX_ASOUND)
	$(NBT_SDK_APPEND) $(QNX_DAEMON) $(QNX_ASOUND) $@

$(QNX_APP): $(QNX_ADAPTER) $(QNX_DAEMON_ASOUND)
	$(NBT_SDK_APPEND) $(QNX_ADAPTER) $(QNX_DAEMON_ASOUND) $@

qnx: $(QNX_APP)

# The car runs QNX 6.5.0 SP1: the adapter's and the daemon's imports must
# exist there. The daemon reaches the car only through NBT Manager (seam S17):
# it needs no library beyond these (no io-usb, A2I or OpenSSL).
QNX65_SP1_SYSROOT ?= $(HOME)/src/tools/qnx-6.5sp1-tools/sdk/target/qnx6
QNX_DAEMON_NEEDED := libsocket.so.3 $(if $(NBT_SDK_SCREEN),libscreen.so.1) libm.so.2 libc.so.3
qnx-check: qnx
	@$(PYTHON) tools/check_needed.py --readelf $(NBT_MOD_READELF) $(QNX_DAEMON)-unstripped $(QNX_DAEMON_NEEDED)
	@if test -d "$(QNX65_SP1_SYSROOT)"; then \
		$(PYTHON) $(NBT_SDK_ROOT)/tools/check_qnx_imports.py --sysroot "$(QNX65_SP1_SYSROOT)" \
			--readelf $(NBT_MOD_READELF) $(QNX_ADAPTER)-unstripped $(QNX_ASOUND) $(QNX_DAEMON)-unstripped; \
	else echo "skipped: no QNX 6.5.0 SP1 sysroot at $(QNX65_SP1_SYSROOT)"; fi

# --- QNX 6.5 SP1 VM (the SDK's tools/qnx65-vm): the real daemon under the
# adapter, with the car's libraries NBT-AAD links and the SP1 ones it needs.
# The VM has no Bluetooth, Wi-Fi, display or network stack (io-pkt-v4 does not
# come up under its QEMU board), so it checks that the health check loads the
# daemon on SP1 and that a user start runs the daemon's own start-up (its own
# log, /dev/shmem/nbt-aad.log), which then ends without sockets. The control port is the host tests' and the car's. ---
VM_DIR := $(BUILD_DIR)/vm
VM_SP1_LIB := $(QNX65_SP1_SYSROOT)/$(QNX_CPU)/lib
VM_RUN := $(NBT_SDK_ROOT)/tools/qnx65-vm/run.sh
# mkifs rewrites executables, which would drop the appended daemon; run.sh
# keeps "*-bundle" files byte for byte, as the manager installs them.
VM_APP := nbt-android-auto-bundle
VM_ENV := NBT_DATA_DIR=/dev/shmem
# A user start has the manager's port for the phone (capability net, seam S17).
VM_USER_ENV := NBT_BRIDGE=1.9 NBT_BRIDGE_CAPS=net NBT_NET=tcp:5277@uap0+wfd0
# vm_background(command, seconds, stop wait): run it, then stop it as the manager would.
vm_background = -c "$(1) &" -c "waitfor /none $(2)" -c "slay -s TERM $(VM_APP)" -c "waitfor /none $(3)"

.PHONY: vm-test
vm-test: $(QNX_APP)
	@mkdir -p $(VM_DIR)
	cp $(QNX_APP) $(VM_DIR)/$(VM_APP)
ifeq ($(QNX_CPU),x86)
	QNX_CPU=x86 QEMU_RUN_SECS=60 $(VM_RUN) \
		$(call vm_background,NBT_LAUNCH=check $(VM_ENV) $(VM_APP),5,1) \
		-c "NBT_LAUNCH=user $(VM_ENV) $(VM_USER_ENV) $(VM_APP)" \
		-x 'check: /dev/shmem/nbt-aad loads on this head unit' \
		-x 'wired preflight: USB=missing panel=.* audio=.* mixer=.* mic=' \
		-x 'wired projection requires the Manager USB accessory channel' $(VM_DIR)/$(VM_APP)
else
	cp $(AAD_DIR)/lib/liba2i_client.so $(VM_DIR)/liba2i_client.so
	cp $(AAD_DIR)/lib/libssl.so $(VM_DIR)/libssl.so.2
	cp $(AAD_DIR)/lib/libcrypto.so $(VM_DIR)/libcrypto.so.2
	QEMU_RUN_SECS=60 $(VM_RUN) \
		$(call vm_background,NBT_LAUNCH=check $(VM_ENV) $(VM_APP),8,2) \
		$(call vm_background,NBT_LAUNCH=user $(VM_ENV) $(VM_USER_ENV) $(VM_APP),15,2) \
		-c "cat /dev/shmem/nbt-aad.log" \
		-x 'check: /dev/shmem/nbt-aad loads on this head unit' \
		-x 'daemon: started /dev/shmem/nbt-aad' -x '\[Ctl\] socket failed' \
		-x 'daemon ended while starting' \
		$(VM_DIR)/$(VM_APP) $(VM_DIR)/liba2i_client.so $(VM_DIR)/libssl.so.2 $(VM_DIR)/libcrypto.so.2 \
		$(VM_SP1_LIB)/libusbdi.so.2 $(QNX65_SP1_SYSROOT)/armle-v7/bin/cat

endif

# --- Host: the adapter and the real daemon as on the original NBT
# (NBT_TEST_ORIGINAL_NBT, nbt/app/projection.hpp), for the unit tests of that
# flavour and the wireless end-to-end test (tests/test_wireless_e2e.py) under
# the real NBT Manager (NBT_MGR_DIR's test worker). The daemon is NBT-AAD's
# sources as the QNX build lists them; tests/host_daemon stands in for what
# only QNX has (mdev, Screen, process control) and usb_direct_host.cpp for
# io-usb: none of it is on the wireless path. ---
NBT_COMPILE = $(HOST_COMPILE) -DNBT_TEST_ORIGINAL_NBT
UNIT_TEST_NBT := $(BUILD_DIR)/adapter-test-nbt
HOST_ADAPTER_NBT := $(BUILD_DIR)/adapter-host-nbt
HOST_AAD_NBT := $(BUILD_DIR)/nbt-aad-host-nbt
HOST_APP_NBT := $(BUILD_DIR)/nbt-android-auto-host-nbt
HOST_AAD_INC := $(BUILD_DIR)/host-aad-inc
HOST_AAD_SRCS := $(filter-out src/mmr_launch.cpp src/cluster/video/bridge.cpp src/usb_direct.cpp,$(AAD_SRCS))
HOST_AAD_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/host-aad/%.o,$(HOST_AAD_SRCS)) \
	$(patsubst %.c,$(OBJ_DIR)/host-aad/%.o,$(AAD_CSRCS)) \
	$(addprefix $(OBJ_DIR)/host-aad/tests/,usb_direct_host.o host_daemon/stand_ins.o host_daemon/screen.o)
HOST_AAD_CXX_COMPILE = $(CXX) -O1 -g -std=gnu++11 -w -DNBT_TEST_ORIGINAL_NBT $(AAD_INC) -Itests/host_daemon \
	-I$(HOST_AAD_INC) -include nbt/app/projection.hpp $(AAD_SEAMS) $(AAD_SEAM_DEFS) \
	-idirafter $(NBT_SDK_ROOT)/include
HOST_AAD_C_COMPILE = $(CC) -O1 -g -std=gnu99 -w $(AAD_INC)

$(OBJ_DIR)/host-nbt/%.o: %.cpp $(call stamp,host-nbt)
	@mkdir -p $(dir $@)
	$(NBT_COMPILE) -MMD -MP -c $< -o $@

$(UNIT_TEST_NBT): $(call objs,host-nbt,tests/adapter_test.cpp $(LIB_SRC)) $(NBT_SDK_TEXT_HOST_LIBS)
	$(CXX) $^ $(LDFLAGS) $(NBT_SDK_HOST_LDLIBS) -o $@

$(HOST_ADAPTER_NBT): $(call objs,host-nbt,$(APP_SRC)) $(NBT_SDK_TEXT_HOST_LIBS)
	$(CXX) $^ $(LDFLAGS) $(NBT_SDK_HOST_LDLIBS) -o $@

# QNX's sound header, for the types of src/audio/asound_device.cpp (the SDK's
# host build does the same).
$(HOST_AAD_INC)/sys/asoundlib.h: $(NBT_QNX)/include/sys/asoundlib.h
	@mkdir -p $(dir $@)
	cp $< $@

$(OBJ_DIR)/host-aad/%.o: $(AAD_DIR)/%.cpp $(HOST_AAD_INC)/sys/asoundlib.h $(call stamp,host-aad)
	@mkdir -p $(dir $@)
	$(HOST_AAD_CXX_COMPILE) -MMD -MP -c $< -o $@

$(OBJ_DIR)/host-aad/%.o: $(AAD_DIR)/%.c $(call stamp,host-aad)
	@mkdir -p $(dir $@)
	$(HOST_AAD_C_COMPILE) -MMD -MP -c $< -o $@

$(OBJ_DIR)/host-aad/tests/%.o: tests/%.cpp $(call stamp,host-aad)
	@mkdir -p $(dir $@)
	$(HOST_AAD_CXX_COMPILE) -MMD -MP -c $< -o $@

$(OBJ_DIR)/host-aad/tests/%.o: tests/%.c $(call stamp,host-aad)
	@mkdir -p $(dir $@)
	$(HOST_AAD_C_COMPILE) -MMD -MP -c $< -o $@

$(HOST_AAD_NBT): $(HOST_AAD_OBJS) $(NBT_SDK_HOST_LIBS) $(NBT_SDK_TLS_HOST_LIBS)
	$(CXX) $(HOST_AAD_OBJS) $(NBT_SDK_TLS_HOST_LIBS) $(NBT_SDK_LIB_DIR)/libnbt-sdk-host.a -ldl -lpthread -lm -o $@

# The daemon carries its sound library as on the car; native audio is not
# what this build is for, so a placeholder.
$(HOST_AAD_NBT)-asound: $(HOST_AAD_NBT)
	printf 'host placeholder for nbt-asound.so\n' >$@.so
	$(NBT_SDK_APPEND) $< $@.so $@

$(HOST_APP_NBT): $(HOST_ADAPTER_NBT) $(HOST_AAD_NBT)-asound
	$(NBT_SDK_APPEND) $(HOST_ADAPTER_NBT) $(HOST_AAD_NBT)-asound $@

host: $(UNIT_TEST_NBT)

.PHONY: test-original-nbt test-wireless
test-original-nbt: $(UNIT_TEST_NBT)
	$(UNIT_TEST_NBT)

# The manager's test worker, built into a folder of ours; the test builds its
# fake DSI services itself. Needs unprivileged network and mount namespaces
# (unshare -rnm), else it skips.
NBT_MGR_BUILD ?= $(abspath $(BUILD_DIR))/manager-host
test-wireless: $(HOST_APP_NBT)
	$(MAKE) -C $(NBT_MGR_DIR) BUILD_DIR=$(NBT_MGR_BUILD) NBT_SDK_DIR=$(abspath $(NBT_SDK_ROOT)) \
		$(NBT_MGR_BUILD)/managerd-test
	NF_AA_WIRELESS_APP=$(abspath $(HOST_APP_NBT)) NBT_MGR_DIR=$(abspath $(NBT_MGR_DIR)) \
		NBT_MGR_BUILD=$(NBT_MGR_BUILD) $(PYTHON) -m unittest -v tests/test_wireless_e2e.py

# --- The signed package ---
PACKAGE_INPUT ?= $(QNX_APP)
PACKAGE := $(BUILD_DIR)/android-auto-$(APP_VERSION)$(if $(filter x86,$(QNX_CPU)),-x86).nbt
PACKAGE_PLATFORM := $(if $(filter x86,$(QNX_CPU)),--platform qnx6.5-x86)
# The original NBT's: the same, its settings' x86 choices (src/settings.def).
PACKAGE_ARGS := release/package$(if $(filter x86,$(QNX_CPU)),-x86).args

package-args:
	$(PYTHON) tools/package_args.py release/package.base src/settings.def $(AAD_DIR) release/package.args
	$(PYTHON) tools/package_args.py --x86 release/package.base src/settings.def $(AAD_DIR) \
		release/package-x86.args

package: $(PACKAGE_INPUT) check-protocol
	@test -f "$(APP_KEY)" || { echo "APP_KEY must name the RSA signing key"; exit 1; }
	@test -f "$(NBT_MGR_DIR)/tools/package.py" || { echo "NBT_MGR_DIR=$(NBT_MGR_DIR) has no tools/package.py"; exit 1; }
	@test -n "$(APP_VERSION)" -a -n "$(APP_SEQ)" || { echo "APP_VERSION and APP_SEQ must be given"; exit 1; }
	rm -f $(PACKAGE)
	$(PYTHON) $(NBT_MGR_DIR)/tools/package.py @$(PACKAGE_ARGS) $(PACKAGE_PLATFORM) \
		--version "$(APP_VERSION)" --sequence "$(APP_SEQ)" --key "$(APP_KEY)" \
		--output $(PACKAGE) $(PACKAGE_INPUT)

notice:
	NBT_SDK_DIR=$(NBT_SDK_ROOT) $(PYTHON) tools/make_notice.py

clean:
	rm -rf $(BUILD_DIR)

DEPS := $(shell find $(OBJ_DIR) -name '*.d' 2>/dev/null)
-include $(DEPS)

$(call nbt_stamp,$(call stamp,host),$(HOST_COMPILE),$(CXX))
$(call nbt_stamp,$(call stamp,asan),$(ASAN_COMPILE),$(CXX))
$(call nbt_stamp,$(call stamp,host-nbt),$(NBT_COMPILE),$(CXX))
$(call nbt_stamp,$(call stamp,host-aad),$(HOST_AAD_CXX_COMPILE) | $(HOST_AAD_C_COMPILE),$(CXX) $(CC))
$(call nbt_stamp,$(call stamp,qnx),$(QNX_COMPILE),,$(NBT_TOOLCHAIN)/VERSION)
$(call nbt_stamp,$(call stamp,qnx-aad),$(AAD_CXX_COMPILE) | $(AAD_C_COMPILE),,$(NBT_TOOLCHAIN)/VERSION)
