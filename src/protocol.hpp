// SPDX-License-Identifier: MPL-2.0
#ifndef NF_AA_PROTOCOL_HPP
#define NF_AA_PROTOCOL_HPP

// What this adapter knows of NBT-AAD's daemon (third_party/nbt-aad): its
// control port and words, its status record and its command line. Each value
// is written here once; tools/check_protocol.py finds every one in the
// upstream file its "upstream:" note names, so a pin that changes one fails
// the build (docs/upstream-interface.md).

namespace aa {

// The program appended to the adapter, copied into the data folder.
const char kDaemonName[] = "nbt-aad";  // upstream: milestone-7/src/nbt_paths.hpp

// Prints the licence and exits: proves the program loads on this head unit.
const char kLicenseArg[] = "--license";  // upstream: milestone-7/src/main.cpp

// UDP on 127.0.0.1. The first daemon owns the port; a second one sends
// "show" to it and exits, which is how a running daemon is found.
const unsigned kControlPort = 52790;  // upstream: milestone-7/src/main.cpp
// Another port, for host tests only (the manager passes no such variable).
const char kControlPortVar[] = "NBT_CTL_PORT";  // upstream: milestone-7/src/main.cpp
const char kPing[] = "ping";                    // upstream: milestone-7/src/main.cpp
const char kPong[] = "pong";                    // upstream: milestone-7/src/main.cpp
const char kShow[] = "show";                    // upstream: milestone-7/src/main.cpp
const char kQuit[] = "quit";                    // upstream: milestone-7/src/main.cpp

// The state record, "<state> <pid> <overlay> ...", rewritten in place in the
// shared-memory folder: which daemon runs, and whether it is on screen.
const char kStateFile[] = "nbt-aad-state";  // upstream: milestone-7/src/main.cpp

// The status record, "<state>|<carplay>|<wfd>|<usb>|<transport>", the same way.
const char kStatusFile[] = "nbt-aad-status";   // upstream: milestone-7/src/main.cpp
const char kStateWaiting[] = "waiting-phone";  // upstream: milestone-7/src/main.cpp
const char kStateConnecting[] = "connecting";  // upstream: milestone-7/src/main.cpp
const char kStateConnected[] = "connected";    // upstream: milestone-7/src/main.cpp
const char kTransportWifi[] = "wifi";          // upstream: milestone-7/src/main.cpp
const char kTransportUsb[] = "usb";            // upstream: milestone-7/src/main.cpp

// The hint record, "<net>|<hint>", why a waiting phone is stuck (v1.9.113+).
const char kHintFile[] = "nbt-aad-hint";  // upstream: milestone-7/src/main.cpp
const char kHintCoding[] = "coding";      // upstream: milestone-7/src/status_hint.hpp
const char kHintNoJoin[] = "nojoin";      // upstream: milestone-7/src/status_hint.hpp
const char kHintBt[] = "bt";              // upstream: milestone-7/src/status_hint.hpp
const char kHintNoWifi[] = "nowifi";      // upstream: milestone-7/src/status_hint.hpp
const char kHintNoSsid[] = "nossid";      // upstream: milestone-7/src/status_hint.hpp
const char kHintNoPhone[] = "nophone";    // upstream: milestone-7/src/status_hint.hpp

// Its own log in the same folder, fresh at each start (unless it logs to a
// USB stick): copied into the application log when it ends.
const char kLogFile[] = "nbt-aad.log";  // upstream: milestone-7/src/usb_log.hpp

// The daemon's own settings environment: its settings folder (seam S1).
const char kDataDirVar[] = "NBT_DATA_DIR";  // upstream: milestone-7/src/nbt_paths_managed.hpp

// Left to the packet filter's own rules (NBT Manager opens the daemon's port,
// capability `net`); without it the daemon switches the filter off.
const char kKeepPfVar[] = "NBT_KEEP_PF";  // upstream: milestone-7/src/main.cpp
// "0": the daemon never writes its rules into the car's /etc/pf.conf (it does
// at a start without NBT_KEEP_PF since v1.9.123).
const char kPfAutoVar[] = "NBT_PF_AUTO";  // upstream: milestone-7/src/main.cpp

// Its native (browser) audio: the libasound it loads, here the SDK's
// nbt-asound.so, which plays through NBT Manager's mixer or the output the
// manager's Native audio setting gives (NBT_AUDIO_MIXER, NBT_AUDIO_CONN,
// NBT_AUDIO_A2I, NBT_AUDIO_ROUTE_NOTE, read there); the connection it would
// build itself, "0" as the library's output builds it; and its own
// Entertainment-source output, "0" so that it uses the library.
const char kBrowserAsoundVar[] =
    "NBT_BROWSER_ASOUND";                           // upstream: milestone-7/src/audio/config.cpp
const char kBrowserConnVar[] = "NBT_BROWSER_CONN";  // upstream: milestone-7/src/audio/config.cpp
const char kBrowserEntVar[] = "NBT_BROWSER_ENT";    // upstream: milestone-7/src/audio/config.cpp
// NBT Manager's MOST socket (capability `most`), handed on to the daemon: its
// MOST client runs over it instead of its own DSI client (seam S6).
const char kMostFdVar[] = "NBT_MOST_FD";  // upstream: milestone-7/src/most/bridge.cpp
// NBT Manager's controller states while iDrive is held for Android Auto
// (capabilities `controller` and `hold`, bridge 1.15), handed on to the daemon
// as its descriptor 7: read on its MOST thread
// instead of the controller's MOST messages (seam S8).
const char kControllerFdVar[] =
    "NBT_CONTROLLER_FD";  // upstream: milestone-7/src/car/controller_feed.cpp
const int kDaemonControllerFd = 7;
// NBT Manager's microphone while Android Auto is on screen (capability `mic`,
// bridge 1.16), handed on to the daemon as its descriptor 5: it asks for it
// there and reads it instead of opening the car's microphone (seam S10).
const char kMicFdVar[] = "NBT_MIC_FD";  // upstream: milestone-7/src/audio/mic_feed.cpp
const int kDaemonMicFd = 5;
// NBT Manager's SOME/IP links to the instrument cluster (capability `someip`,
// bridge 1.18), handed on to the daemon as its descriptor 4: its KOMBI
// connections (route guidance, the media list) open through it (seam S12).
const char kSomeipFdVar[] = "NBT_SOMEIP_FD";  // upstream: milestone-7/src/cluster/someip_link.hpp
const int kDaemonSomeipFd = 4;
// NBT Manager's DSI clients (capability `dsi`, bridge 1.19), handed on to the
// daemon as its descriptor 3: its clients of iDrive's services (Bluetooth GAP,
// the speech scenario) are held by the manager (seam S15).
const char kDsiFdVar[] = "NBT_DSI_FD";  // upstream: milestone-7/src/dsi_bridge.cpp
const int kDaemonDsiFd = 3;
// NBT Manager's phones on USB (capability `accessory`, bridge 1.19), handed on
// to the daemon as its descriptor 8: the manager switches the phone and
// carries its accessory's bulk pair (seam S16).
const char kAccessoryFdVar[] = "NBT_ACCESSORY_FD";  // upstream: milestone-7/src/usb_managed.cpp
const int kDaemonAccessoryFd = 8;
// NBT Manager's Wi-Fi facts, Bluetooth serial links and traffic copies
// (capabilities `wifi`, `spp`, `tap`, bridge 1.21), handed on to the daemon as
// its descriptors 9-11: its wireless start (the network a phone is told, the
// SPP link) and its captures (the gesture camera, iDrive's requests to the
// KOMBI) go through them (seams S18-S20).
const char kWifiFdVar[] = "NBT_WIFI_FD";  // upstream: milestone-7/src/car_link_managed.cpp
const char kSppFdVar[] = "NBT_SPP_FD";    // upstream: milestone-7/src/car_link_managed.cpp
const char kTapFdVar[] = "NBT_TAP_FD";    // upstream: milestone-7/src/car_link_managed.cpp
const int kDaemonWifiFd = 9;
const int kDaemonSppFd = 10;
const int kDaemonTapFd = 11;
// NBT Manager's copies of iDrive's favourites bar and the strip's surface shown
// or hidden (capability `capture`, bridge 1.22, with `panel`), handed on to the
// daemon as its descriptor 12: its favourites strip runs no LayerManagerControl
// (seam S24).
const char kCaptureFdVar[] = "NBT_CAPTURE_FD";  // upstream: milestone-7/src/favourite_capture.cpp
const int kDaemonCaptureFd = 12;
// The cluster driver, always worked out by the daemon from the car's MOST
// registry: the F-series HUD terminal (82/00) or else the KOMBI over SOME/IP
// (seam S13).
const char kClusterVar[] = "NBT_CLUSTER";  // upstream: milestone-7/src/nbt_env.hpp
const char kClusterAuto[] = "auto";        // upstream: milestone-7/src/cluster/cluster_auto.cpp
// The panel composed by NBT Manager (capabilities `hold` and `panel`, bridge
// 1.17): the surfaces granted, passed on when they are the daemon's own (its
// picture, volume pill and favourites strip), with the picture's surface; it
// then runs no LayerManagerControl for them (seam S11).
const char kPanelVar[] = "NBT_PANEL";           // upstream: milestone-7/src/panel_managed.hpp
const char kAaSurfaceVar[] = "NBT_AA_SURFACE";  // upstream: milestone-7/src/video_manager.cpp
const unsigned kPanelPicture = 1282;            // upstream: milestone-7/src/video_manager.cpp
const unsigned kPanelOverlay = 1281;            // upstream: milestone-7/src/volume_osd.hpp
const unsigned kPanelBar = 1283;  // upstream: milestone-7/src/favourite_composition.hpp
// The touch screen through NBT Manager (capabilities `hold` and `touch`): the
// port the daemon's touch forwarder binds, here a loopback one the adapter
// relays the manager's frames to (src/touch_relay.cpp), and "0" so that it
// takes datagrams from any sender, not the touch controller's address alone.
const char kTouchPortVar[] = "NBT_TOUCH_PORT";        // upstream: milestone-7/src/main.cpp
const char kTouchConnectVar[] = "NBT_TOUCH_CONNECT";  // upstream: milestone-7/src/touch_probe.cpp

// The library, appended to the daemon (the adapter carries the daemon, the
// daemon the library), copied next to it.
const char kAsoundName[] = "nbt-asound.so";

// What NBT-AAD's iDrive plugin told the daemon, which the adapter now does
// from NBT Manager's bridge 1.6 (src/daemon_bridge.cpp). Words on the control
// port, each followed by its numbers:
const char kHide[] = "hide";                 // upstream: milestone-7/src/main.cpp
const char kWordGear[] = "gear ";            // upstream: milestone-7/src/main.cpp
const char kWordPdc[] = "pdc ";              // upstream: milestone-7/src/main.cpp
const char kWordDayNight[] = "daynight ";    // upstream: milestone-7/src/main.cpp
const char kWordDriveMode[] = "drivemode ";  // upstream: milestone-7/src/main.cpp
const char kWordDsc[] = "dsc ";              // upstream: milestone-7/src/main.cpp
const char kWordCamera[] = "camera ";        // upstream: milestone-7/src/main.cpp
// iDrive's own route guidance, for the cluster's yield (seam S22: not the plugin's).
const char kWordRoute[] = "route ";  // upstream: milestone-7/src/route_managed.hpp
// The last gear, park-assist and day/night words, read by a daemon at start.
const char kGearFile[] = "nbt-aad-gear";          // upstream: milestone-7/src/main.cpp
const char kPdcFile[] = "nbt-aad-pdc";            // upstream: milestone-7/src/main.cpp
const char kDayNightFile[] = "nbt-aad-daynight";  // upstream: milestone-7/src/main.cpp
const char kRouteFile[] = "nbt-aad-route";        // upstream: milestone-7/src/route_managed.hpp
// The iDrive car data the plugin read (CDS names); release/package.base signs
// the same list as the package's `bridge-cds`.
// clang-format off
const char kCdsGear[] = "driving.gear";                    // upstream: milestone-7/rhmiapp/nbt_aad_app.cpp
const char kCdsPdc[] = "sensors.PDCStatus";                // upstream: milestone-7/rhmiapp/nbt_aad_app.cpp
const char kCdsDayNight[] = "vehicle.dayNightChangeOver";  // upstream: milestone-7/rhmiapp/nbt_aad_app.cpp
const char kCdsMode[] = "driving.mode";                    // upstream: milestone-7/rhmiapp/nbt_aad_app.cpp
const char kCdsMode35up[] = "driving.mode35up";            // upstream: milestone-7/rhmiapp/nbt_aad_app.cpp
const char kCdsDsc[] = "driving.DSCActive";                // upstream: milestone-7/rhmiapp/nbt_aad_app.cpp
const char kCdsContext[] = "hmi.graphicalContext";         // upstream: milestone-7/rhmiapp/nbt_aad_app.cpp
const char kCdsCall0[] = "communication.callStatus0";      // upstream: milestone-7/rhmiapp/nbt_aad_app.cpp
const char kCdsCall1[] = "communication.callStatus1";      // upstream: milestone-7/rhmiapp/nbt_aad_app.cpp
// Not the plugin's: iDrive's own route guidance (seam S22), instead of the daemon's sloginfo watch.
const char kCdsGuidance[] = "navigation.guidanceStatus";
// clang-format on

}  // namespace aa

#endif  // NF_AA_PROTOCOL_HPP
