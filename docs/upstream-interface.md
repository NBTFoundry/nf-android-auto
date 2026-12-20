<!-- SPDX-License-Identifier: MPL-2.0 -->
# NBT-AAD's daemon, as the adapter sees it

NBT-AAD ships two programs: the daemon (`nbt-aad`, Android Auto itself) and an
iDrive plugin (`libNbtAad.so`) that starts it, feeds it car data and holds
iDrive's focus. Under NBT Manager the plugin is retired: the manager's plugin
and bridge take its place, and this repository's adapter stands between the
manager and the daemon. This page lists everything the adapter
relies on, at the pin (`third_party/nbt-aad`, v1.9.133 plus the seams below).

## How the facts are kept

Each fact is written once, in [src/protocol.hpp](../src/protocol.hpp) (words,
files, the port) or [src/settings.def](../src/settings.def) (settings).
`make check-protocol`, part of `make test`, finds every one of them in the
pinned sources: moving the pin to a release that renamed one fails the build.
The adapter ignores what it does not know (a state it has no label for, a
newer field), so a newer daemon behind this adapter loses features, never
the start.

## S26. Projection capabilities

The SDK supplies projection limits and window availability. The daemon
uses them for video negotiation, display sizing, optional windows, capture
and cluster video. The adapter checks the Manager panel and USB grants.
See [original NBT](original-nbt.md) for the validation boundary.

## Start and stop

| What | How |
| --- | --- |
| Program | Appended to the adapter (`nbt/app/payload.h`), copied to `NBT_DATA_DIR/nbt-aad` at every start |
| Folders | `NBT_DATA_DIR` makes it a managed install (seam S1): its settings flags, `nbt-aad.env` and boot guard live there; nothing under `/opt/aa` or `/var/opt/aa` is read |
| Environment | The manager's (iDrive's `PATH`, `LD_LIBRARY_PATH`, `LD_PRELOAD`, `GRAPHICS_ROOT`, `TZ`, and its audio variables `NBT_AUDIO_MIXER`, `NBT_AUDIO_CONN`, `NBT_AUDIO_A2I`, `NBT_AUDIO_ROUTE_NOTE`), the settings' `NBT_*` variables first; `NBT_PF_AUTO=0` (the daemon never writes the car's `/etc/pf.conf`) |
| Native audio | The SDK's `nbt-asound.so`, appended to the daemon and copied next to it, is the libasound the daemon loads (`NBT_BROWSER_ASOUND`): what it plays goes through the SDK's audio output, so through NBT Manager's mixer, which builds the connection the manager's Native audio setting names and keeps iDrive from switching to its screen (manager `docs/audio-mixer.md`). `NBT_BROWSER_CONN=0`: the daemon builds no connection itself; `NBT_BROWSER_ENT=0`: not its own Entertainment output. A package whose daemon carries no library: the daemon's browser source (0xb8) |
| Descriptors | `/dev/null` for all three, nothing of the bridge: the daemon then keeps its own log, 5 MB in `/dev/shmem/nbt-aad.log` (or on a USB stick with the flag `usblog` in the data folder); the manager's 64 KiB application log holds the adapter's lines and, once the daemon ends, the first 8 KiB and last 16 KiB of its RAM log (the Wi-Fi source and Bluetooth set-up, then its last lines) |
| Health check | `nbt-aad --license`: the program and the libraries it links (libsocket, libscreen, libm, libc) load; nothing else is touched |
| Ready | The first `pong` on the control port, within 4.5 s |
| Alive | A `pong` every 2 s; three missed answers stop it as hung |
| Stop | `quit`, then SIGTERM after 3 s and SIGKILL after 10 s (iDrive's Force Stop) |
| Restart | From the phone page, or when the daemon logs `[TcpServer] could not bind … (Address already in use)` (its Android Auto port held by a listener a child of an earlier one kept: the phone connects to nothing; NBT-AAD car log #341), at most 3 times a run: stopped as above, then every process left in the application's process group is killed, then started again |
| Another daemon | One answering on the port whose state record names a process running our copy is a leftover and is stopped; any other (a hand or NBTApps install) is left alone and the start fails with "Another install runs" |

## Control port

UDP `127.0.0.1:52790` (`NBT_CTL_PORT` moves it; host tests only). Words the
adapter sends: `ping` (answered `pong`), `show` (the manager's
bring-to-front), `quit`, and what the retired plugin sent, from bridge 1.6
(below): `gear <n>`, `pdc <n>`, `daynight <n>`, `drivemode <prop> <n> <prev>`,
`dsc <n> <prev>`, `camera <ctx>`, `hide`. The last gear, park-assist and
day/night words also go to `nbt-aad-gear`, `nbt-aad-pdc` and
`nbt-aad-daynight`, which a daemon reads at its start.

## Records in `/dev/shmem`

| File | Content | Used for |
| --- | --- | --- |
| `nbt-aad-state` | `<state> <pid> <overlay> <preview> <mask>` | which process is the daemon; `overlay` 1-5 while Android Auto is on screen (the focus hold, bridge 1.6) |
| `nbt-aad-status` | `<waiting-phone\|connecting\|connected>\|<carplay>\|<wfd>\|<usb>\|<wifi\|usb\|->` | the menu's status label |
| `nbt-aad-hint` | `<wfd\|cp\|->\|<coding\|nojoin\|bt\|nowifi\|nossid\|nophone\|->` | why a waiting phone is stuck (menu status label and phone page detail) |
| `nbt-aad-surface`, `nbt-aad-lm1280` | the LayerManager surface and saved geometry | clean-up after a SIGKILL (seam S3) |

## Settings

The manager shows eleven choices (`src/settings.def`); each becomes an
`NBT_*` variable, which wins over NBT-AAD's flag files, or a flag file in the
data folder where the daemon has no variable. Not offered: NBT-AAD's options
for developers (logging, probes, timings), its "Prompts on car radio (BT)"
beta (the manager takes at most twelve settings), and the plugin's own
checkboxes (autostart, USB logs, MENU opens iDrive, iDrive warnings), which
the manager provides or the adapter decides (bridge 1.6, below). NBT-AAD's
newer choices keep its defaults: navigation prompts on the car's own prompt
channel in native audio, the Google Assistant on a long press of the wheel's
voice button, the two-finger gesture as next track, the cluster's track
list following **LCI wheel media keys**, the extended character set on the
6WA HUD, and the now-playing list on the cluster only on a J29 Supra
(`NBT_KOMBI_LIST`, NBT-AAD's default since v1.9.128). **LCI wheel media keys** is `auto` (NBT-AAD's: on with native audio,
where iDrive's own keys would be lost; off with Bluetooth) or `on`.

## Seams (changes kept on our fork, `NBTFoundry/Supra-iDrive6-Android-Auto`)

One branch per NBT-AAD release, `nbtfoundry-v<version>` (pinned), one commit
per seam. So that moving to the next release is a rebase with few conflicts,
a seam lives in **files of its own** (NBTFoundry's, MPL-2.0, under
`milestone-7/src`) and touches NBT-AAD's files only with hook lines: a friend
declaration, a call under `#ifdef NBT_<SEAM>`, a leading `managed() ? ... :` in
a one-line function. NBT-AAD's files include none of our headers:
`src/nbtfoundry_seams.hpp` includes them all, and our Makefile puts it before
every NBT-AAD source (`-include`, `AAD_SEAMS`; its own host tests through
`tools/aad_host_cxx.sh`). The one exception is `aa_cryptor.hpp`'s choice
between the SDK's TLS header and OpenSSL's. Its tests live here (`tests/`),
not in NBT-AAD's test folder, and our Makefile builds the new files
(`AAD_SRCS`), so NBT-AAD's own Makefile and tests stay untouched; our host
stubs of `UsbDirect` are `tests/usb_direct_host.cpp`, not NBT-AAD's. At
v1.9.133: 361 lines in 31 NBT-AAD files.

### Moving to NBT-AAD's next release

1. `git -C third_party/nbt-aad fetch upstream --tags`, then a branch
   `nbtfoundry-v<new>` from the last one, `git rebase <tag>` (with
   `git config rerere.enabled true`: a resolution is remembered).
2. A conflict is a hook next to a line NBT-AAD changed: keep NBT-AAD's line,
   put the hook back beside it. A seam header a hook needs goes in
   `src/nbtfoundry_seams.hpp`, never in NBT-AAD's file; one NBT-AAD's own
   headers use goes near its top.
3. `make package-args`, `make test test-asan test-upstream`,
   `make qnx qnx-check` (with `TMPDIR` on disk: NBT-AAD's tests are large).
4. Read NBT-AAD's release notes for what reaches the car without NBT Manager:
   under S17 it must stay off or go through a seam.

### NBT-AAD v1.9.132 and v1.9.133 here

- The microphone's gain control and soft limiter (#386) run on what NBT
  Manager's microphone gives (S10); `NBT_MIC_*` keep NBT-AAD's defaults.
- The 6WA HUD shows the route's own 0 m departure (#275); the cluster's turn
  arrows go to a map profile only while its player can run (#448).
- Every log starts with `[Settings]` lines: what the run was configured with.
- Plugin only, so not here: the driving-mode and DSC display wait (#400), the
  Bluetooth notice (#418), the media screen after our audio source (#466), the
  Settings pages (Display density, Controller buttons, Show directions). Their
  options (`NBT_VID_DPI`, `NBT_KEY_*`, `NBT_KOMBI_NAV_APPROACH`) are not offered yet.
- Not built: the cluster media card and temperatures page (`kombi-player`).
  The temperatures' MOST reader stays idle: nothing ticks its page.

### NBT-AAD v1.9.126 to v1.9.131 here

- Calls over Bluetooth on USB (#385): the daemon reads the head unit's
  Bluetooth address from the Connectivity stack's own file
  (`/var/opt/conn/pss_config.cfg`, `bdaddr.txt`), read only.
- Night Vision (#412): context 835 is a camera view for the adapter too.
- The guarded MOST send of the 6WA HUD (#420) goes through S6's bridge.
- Not here yet: the cluster and HUD map (#232, the `kombi-player` program
  over the KOMBI's picture-in-picture link: not built) and the radio tile
  (#366, opt-in, not offered): each needs a way through NBT Manager first.

| Seam | State | What |
| --- | --- | --- |
| S1 | `nbtfoundry-v1.9.133`, `src/nbt_paths_managed.hpp`; hooks in `nbt_paths.hpp` | `NBT_DATA_DIR` is a managed install's only folder (its favourites, picker and vehicle files moved to the data folder upstream in v1.9.117). Host-tested by `tests/managed_paths_test.cpp` |
| S2 | to do | one header naming the control words and records, which the adapter includes instead of `src/protocol.hpp`'s copies (with NBT-AAD's draft #104, `car_state.hpp`) |
| S3 | to do | `nbt-aad --recover-screen`: the plugin's clean-up after a SIGKILL, in the daemon, for the adapter to run |
| S4 | to do | a start mode for the health check: the control port without Bluetooth, Wi-Fi, firewall or screen |
| S6 | `nbtfoundry-v1.9.133`, `src/most/bridge.{hpp,cpp}`; hooks in `most/client.{hpp,cpp}` | Built with `NBT_MOST_BRIDGE`, the daemon's MOST client runs over NBT Manager's `most` socket (`NBT_MOST_FD`) instead of its own DSI client: the manager registers it and its device controls, joins segments and checks its sends against the package's policy; without the socket, DSI as before. Host-tested by `tests/most_bridge_test.cpp` |
| S7 | `nbtfoundry-v1.9.133`, `src/video_sdk.{hpp,cpp}`; hooks in `video_manager.{hpp,cpp}` | Built with `NBT_SDK_VIDEO`, the daemon's H.264 goes to the SDK's `VideoDecoder` (`docs/video.md` in the SDK) instead of its own mm-renderer context on CarPlay's shared `mdev`: an input of its own, so CarPlay's context is never detached or rebuilt. The video manager keeps its window, group, volume pill and visibility; the decoder joins that group (`VideoPlacement::group`) and scales the canvas as NBT-AAD does (`kVideoCover`: the margins cut). A lost frame drops pictures up to the next keyframe, which the main loop asks the phone for (`keyframe_ask.hpp`); a pipeline that went away opens again from the main loop. The **Video decoder** setting (`NBT_VIDEO_DECODER=aad`) brings back NBT-AAD's own. Host-tested by `tests/sdk_video_test.cpp` |
| S8 | `nbtfoundry-v1.9.133`, `src/car/controller_feed.{hpp,cpp}`; hooks in `car/ccs_input.cpp`, `car/input_activity.cpp`, a second descriptor in S6's `most/bridge.{hpp,cpp}` | Built with `NBT_CONTROLLER_FEED`, the knob input (CcsInput) and the driver-input check (InputActivity) take NBT Manager's decoded controller (`NBT_CONTROLLER_FD`, bridge 1.15) instead of the controller's MOST messages: read on S6's thread, so the events reach the daemon where they did, as CcsDecoder's (the same keycodes, `NBT_KEY_<SLOT>`, `NBT_KNOB_INVERT`, one tilt at a time, made-up releases with `cancel`). No E5 route or device control then; the steering wheel stays on MOST. Host-tested by `tests/controller_feed_test.cpp` |
| S9 | `nbtfoundry-v1.9.133`, `src/audio/speech_mix.{hpp,cpp}`; hooks in `audio/speech_out.cpp` | Built with `NBT_SPEECH_MIX`, the guidance channel (ch 8) goes to NBT Manager's mixer (`NBT_AUDIO_MIXER`, the SDK's `MixPrompts`) instead of the daemon's own A2I endpoint and nav prompt focus: the mixer plays each prompt on the navigation prompter with that focus, or in its mix, and lowers the rest meanwhile. The mixer's focus reports ('F', SDK 0.8) feed NBT-AAD's volume pill (`focusVolumeQuiet()`): no pill while the focus is asked for or given back, the knob shown as the navigation volume while it is held; an older mixer: quiet from the prompt's start until it has played. A queue and a thread of its own, so the session thread never waits; a lost connection is made again at once, then every 5 s, and meanwhile browser mode keeps guidance in its own mix. Only where NBT-AAD speaks prompts at all (`NBT_SPEECH`); `NBT_SPEECH_MIX=0` or a mixer refusing prompts: its own path. Host-tested by `tests/audio_seams_test.cpp` |
| S10 | `nbtfoundry-v1.9.133`, `src/audio/mic_feed.{hpp,cpp}`; hooks in `audio/mic_uplink.{hpp,cpp}` | Built with `NBT_MIC_FEED`, the standalone uplink (Bluetooth and browser audio modes) asks NBT Manager for the microphone on `NBT_MIC_FD` (capability `mic`, bridge 1.16) and passes its 16 kHz samples on as the A2I capture did, read with the SDK's `nbt::mic::Input` on a thread of its own; it opens no A2I endpoint then. A2I audio mode keeps its own capture. Host-tested by `tests/audio_seams_test.cpp` |
| S11 | `nbtfoundry-v1.9.133`, `src/panel_managed.hpp`; hooks in `video_manager.cpp`, `volume_osd.cpp` | Built with `NBT_MANAGED_PANEL` and given `NBT_PANEL=1282,1281,1283` (capability `panel`, bridge 1.17), the daemon runs no LayerManagerControl for its picture, its volume pill or surface 256: it sets only its Screen windows' own properties, and NBT Manager composes layer 0x80000000 as its hold requests say. The favourites strip keeps its own visibility and capture. Host-tested by `tests/panel_managed_test.cpp` |
| S12 | `nbtfoundry-v1.9.133`, `src/cluster/someip_link.hpp`; hooks in `cluster/j29_client.cpp`, `cluster/ric_list_client.cpp`, `cluster/ric_media.cpp` | Built with `NBT_SOMEIP_LINK` and given `NBT_SOMEIP_FD` (capability `someip`, bridge 1.18), the daemon's TCP connections to the KOMBI (160.48.199.96:30502: J29 route guidance, the RIC media list) are links NBT Manager opens with the SDK's `nbt::app::Someip`, under the package's policy; the J29 emergency cancel goes as last words the manager delivers after the daemon ended. The media list's `/dev/bpf` sniff stays the daemon's. Host-tested by `tests/someip_link_test.cpp` |
| S13 | `nbtfoundry-v1.9.133`, `src/cluster/cluster_auto.{hpp,cpp}`, `src/most/bridge.cpp` (S6's file); hook in `nbt_env.hpp` (`clusterProfile()`) | Built with `NBT_CLUSTER_AUTO`, `NBT_CLUSTER=auto` (the adapter always sets it) picks the cluster driver from the car's MOST registry, read from NBT Manager's bridge before the MOST client starts: the F-series HUD terminal 82/00 on a ring node gives `6wa`, anything else `j29` (the KOMBI over SOME/IP). The records read for it reach the client once it starts. Host-tested by `tests/cluster_auto_test.cpp` |
| S14 | `nbtfoundry-v1.9.133`, `src/aa_cryptor_sdk.cpp`; hooks in `aa_cryptor.{hpp,cpp}` | Built with `NBT_SDK_TLS`, the session's TLS runs on the SDK's `nbt::app::TlsClient` (mbedTLS, `libnbt-tls`) instead of the car's OpenSSL: same head unit certificate and key, sent byte for byte (its dates carry UTC offsets, which the SDK takes). The daemon no longer links libssl or libcrypto. Host-tested by `tests/tls_seam_test.cpp` |
| S15 | `nbtfoundry-v1.9.133`, `src/dsi_bridge.{hpp,cpp}`; hooks in `dsi_client.{hpp,cpp}` | Built with `NBT_DSI_BRIDGE` and given `NBT_DSI_FD` (capability `dsi`, bridge 1.19), the daemon's DSI clients (Bluetooth GAP, the hands-free audio service) are clients NBT Manager opens with the SDK's `nbt::app::Dsi`, under the package's policy: open, requests and notifications go to the manager, attach, detach and data come back. Not granted, `NBT_DSI_FD=`, and the daemon registers with iDrive's DSI itself. Host-tested by `tests/dsi_bridge_test.cpp` |
| S16 | `nbtfoundry-v1.9.133`, `src/usb_managed.{hpp,cpp}`; hooks in `usb_direct.{hpp,cpp}`, `usb_accessory.cpp` | Built with `NBT_USB_MANAGED` and given `NBT_ACCESSORY_FD` (capability `accessory`, bridge 1.19), `UsbDirect` and its links go through NBT Manager with the SDK's `nbt::app::Accessory`: the manager switches phones with the daemon's identity, keeps iDrive's accessory driver away and carries each accessory's transfers; no `/dev/android*` or `/dev/oap*` node is used. A restarted daemon starts a new session on the same descriptor. Not granted, `NBT_ACCESSORY_FD=`, and the daemon uses io-usb itself. Host-tested by `tests/usb_managed_test.cpp` |
| S17 | `nbtfoundry-v1.9.133`, `src/nbt_manager_only.hpp`, `src/audio/a2i_off.cpp`; hooks in `main.cpp`, `usb_direct.cpp`, `video_manager.cpp` and the seams S6-S16 | Built with `NBT_MANAGER_ONLY`, each seam's managed path is its only one: a channel the manager did not grant leaves that part off, said once in the log ("NBT Manager did not grant ...: off"), never NBT-AAD's own way to the car. `a2i_off.cpp` replaces `a2i_stream.cpp` (no A2I endpoint of its own); the firewall is the manager's (`NBT_PF_ALLOWED`: no `pfctl -d`, rules or `--pf-*` commands built); touches only from the adapter's relay; the picture only through the SDK's decoder, which starts the car's mm-renderer when none runs; the status line's USB fact is the `accessory` grant, not `/dev/io-usb`. Built with `-ffunction-sections` and `--gc-sections`, the daemon needs only libsocket, libscreen, libm and libc (`make qnx-check`, `tools/check_needed.py`) |
| S18 | `nbtfoundry-v1.9.133`, `src/car_link_managed.{hpp,cpp}`, `src/car_link_wifi.hpp`; hooks in `main.cpp`, `alt_wifi.hpp` | Built with `NBT_CAR_LINK_MANAGED` and given `NBT_WIFI_FD` (capability `wifi`, bridge 1.21), the network a phone is told (name, passphrases, BSSID, the head unit's address) and whether an interface has an address come from NBT Manager, read with the SDK's `nbt::app::Wifi`: no CarPlay configs, `WFDPass.conf`, `ifconfig` or `arp`, and no passphrase of the daemon's own on the Wi-Fi Direct group (`--wfd-own`, its watch) |
| S19 | the same files; hooks in `main.cpp` | Given `NBT_SPP_FD` (capability `spp`), the Bluetooth serial links are listed and opened by NBT Manager (`nbt::app::Spp`), which hands the open link over; the daemon's choice of link (direction, holds, foreign links) is unchanged |
| S20 | the same files; hooks in `gesture_sniff.cpp`, `cluster/ric_media.cpp` | Given `NBT_TAP_FD` (capability `tap`, policy `udp:30567@vlan73,tcp:30502@vlan73`), the gesture camera's datagrams and iDrive's requests to the KOMBI (the media list) are copies NBT Manager takes (`nbt::app::Tap`): no `/dev/bpf` of the daemon's own. Host-tested by `tests/test_adapter.py` (the three descriptors reach the daemon) |
| S21 | `nbtfoundry-v1.9.133`, `src/car_profile_sdk.{hpp,cpp}`; hooks in `car_config.hpp` | Built with `NBT_CAR_PROFILE_SDK`, the vehicle profile (coding, make, model, logo, screen) comes from the SDK's `read_car_profile()` and the panel size from QNX Screen's display: no reads of `carplay.ini` of its own, no `LayerManagerControl get screen 0`. Tested in the SDK (`tests/car_link_test.cpp`) |
| S22 | `nbtfoundry-v1.9.133`, `src/route_managed.hpp`; hooks in `cluster/nav_core.cpp`, `main.cpp` | Built with `NBT_ROUTE_MANAGED`, whether iDrive guides a route comes from NBT Manager's car data (`navigation.guidanceStatus`, through the adapter: `route <n>` on the control port, `/dev/shmem/nbt-aad-route` at start) instead of the `sloginfo` watch; its values are logged. Host-tested by `tests/adapter_test.cpp` |
| S23 | `nbtfoundry-v1.9.133`, `src/audio/audio_route_sdk.{hpp,cpp}`; hooks in `audio/audio_route.cpp` | Built with `NBT_AUDIO_ROUTE_SDK`, the audio connections' `audioconn` runs go through the SDK's `nbt::app::AudioRoute` (no shell, no `LD_PRELOAD`, 5 s at most); the route's jobs, retries and cancellation are unchanged, `NBT_AUDIOCONN_SUFFIX` is ignored. Host-tested by `tests/audio_seams_test.cpp` |
| S24 | `nbtfoundry-v1.9.133`, `src/favourite_capture.{hpp,cpp}`; hooks in `tools/favourite_overlay.cpp` | Built with `NBT_FAVOURITE_CAPTURE` and given `NBT_CAPTURE_FD` (capability `capture`, bridge 1.22, with `panel`), the favourites strip's copies of iDrive's bar (surface 256's top band) and its own surface's visibility come from NBT Manager (`nbt::app::Capture`), the panel size from QNX Screen (S21): no LayerManagerControl, no probe-v3 composition. With S17 the daemon holds no LayerManagerControl path at all. Host-tested by `tests/favourite_capture_test.cpp` (the commands over a fake manager) and `tests/test_adapter.py` (the descriptor reaches the daemon) |
| S25 | `nbtfoundry-v1.9.133`, `src/wifi_retry.{hpp,cpp}`; hooks in `main.cpp`, `bluetooth_manager.cpp`, `wireless_setup.cpp` | Built with `NBT_WIFI_RETRY`, the wireless start keeps up with a phone that starts over: the wait for its TCP connection after it accepted the Wi-Fi start (`NBT_WIFI_JOIN_WAIT_S`) ends when it asks for the Bluetooth link again (the listener is then not re-created: the phone may be joining), the handshake variant after which a phone last connected is tried first (`<data dir>/wpp-mode`), and a failed handshake leaves the Bluetooth service registered while the phone is asking, except when the phone started the setup itself (its own WifiStartRequest, as a phone does that was projecting when the link went away) and did not go on to ask for the Wi-Fi details, or after 60 s of such holds: it is registered again then, as NBT-AAD does after every failed handshake, so that the phone starts over (0.10.1 never did for such a phone: one session, then no reconnect, issue 2). Host-tested by `tests/wifi_retry_test.cpp` and `tests/wifi_reconnect_test.cpp` (a fake phone that comes back after a session with its own start) |
| S5 | retired with v1.9.125 | `NBT_BROWSER_A2I` (native audio into an io-amp input through A2I): NBT-AAD has its own since v1.9.124 (`NBT_BROWSER_ENT`), and native audio now goes through the SDK's library instead |

## MOST: through the manager

The package declares `most` optional with NBT-AAD's MOST functions as its
policy (`release/package.base`, every number checked against the pin by
`make check-protocol`). Granted, the adapter hands the manager's socket to
the daemon at the same descriptor (`NBT_MOST_FD`); not granted, the daemon
gets `NBT_MOST_FD=` and has no MOST (seam S17). Over the bridge: the
steering wheel (keys, favourites touch, the thumb wheel), speed, gear,
driving condition and parking brake, the car's
GNSS position and heading, the volume, and the HUD/cluster navigation
terminal (82/00), the only function block it sends to. The KOMBI's TCP
services (track lists, J29 graphics) are not MOST: see "SOME/IP".

## Controller: through the manager

The package declares `controller` optional with `hold` and `most` (bridge
1.15), and its MOST policy has no rule for the controller (E5). Granted, the
manager decodes the controller and sends its states while iDrive is held
for Android Auto; the adapter hands the descriptor to the daemon as its
descriptor 7 (`NBT_CONTROLLER_FD=7`; the SDK's spawn maps 0 to 7), and the
daemon reads it on its MOST client's thread (seam S8). When iDrive takes the
screen, the manager sends a released state: a key held then is let go with
`cancel` (a BACK held is no short press). Not granted, `NBT_CONTROLLER_FD=`,
and the daemon would need the E5 rules the package no longer has: no knob.

## Touch: through the manager

The package declares `touch` optional with `hold` (bridge 1.14). Granted, the
manager takes the car's touch port (UDP 30567) while iDrive is held for
Android Auto and sends each sample as a frame on `NBT_TOUCH_FD`; the adapter
(`src/touch_relay.cpp`) writes each one back as the touch controller's
12-record message and sends it to a loopback port the daemon's own touch
forwarder binds instead of the car's (`NBT_TOUCH_PORT`, with
`NBT_TOUCH_CONNECT=0` so it takes them from the loopback). The daemon's
scaling, gestures and favourites taps are unchanged, and no NBT-AAD file is.
Not granted: no touch; the daemon never takes the car's port (seam S17).

## Voice prompts and microphone: through the manager

The package declares `mic` optional (bridge 1.16). Granted, the adapter
hands the manager's descriptor to the daemon as its descriptor 5
(`NBT_MIC_FD=5`): when the phone opens the microphone, the daemon asks for it
there and the manager records the car's microphone only while Android Auto
is on screen (iDrive held for it); seam S10. Not granted, `NBT_MIC_FD=`, and
no microphone. Voice prompts need no capability: the daemon finds the mixer
in `NBT_AUDIO_MIXER` (seam S9). The daemon has no A2I endpoint of its own
(seam S17).

## Display: composed by the manager

The package declares `panel` optional with `hold` (bridge 1.17). Granted the
daemon's own surfaces (`NBT_PANEL=1282,1281,1283`: the picture, the volume
pill, the favourites strip), the adapter passes them on with
`NBT_AA_SURFACE=1282`, and the daemon runs no LayerManagerControl for them
(seam S11). NBT Manager then composes layer 0x80000000 from the hold
requests the adapter already writes: `hold` the pill over the picture with
iDrive's surface 256 hidden, `peek` the strip over both with 256 behind it,
`release` 256 alone. Not granted (other surfaces), `NBT_PANEL=`, and
nothing places them (seam S17). The panel size comes from QNX Screen (seam
S21); the CarPlay check and the `NBT_DIAG` dump are not built. The
favourites strip takes its copies of iDrive's bar and shows or hides its
surface through `capture` (bridge 1.22, descriptor 12, `NBT_CAPTURE_FD`;
seam S24): not granted, no strip.

## SOME/IP: through the manager

The package declares `someip` optional (bridge 1.18) with the KOMBI's
route guidance (`b006`: methods 0002-0004, 0009-000c, 000e, 0010) and lists
(`b00e`: 0001-0005, 0007-000b) as its policy (`release/package.base`, the
services checked against the pin by `make check-protocol`). Granted, the
adapter hands the manager's channel to the daemon as its descriptor 4
(`NBT_SOMEIP_FD=4`): each KOMBI connection is a link the manager opens and
whose requests it checks (seam S12). Not granted, `NBT_SOMEIP_FD=`, and no
cluster connection (seam S17). The media list's copies of iDrive's own
requests come from the manager's `tap` (seam S20). Whether iDrive guides a
route comes from the manager's car data (`navigation.guidanceStatus`, seam
S22), not `sloginfo`.

## DSI: through the manager

The package declares `dsi` optional (bridge 1.19) with the Bluetooth GAP
client (`BSS_GAP.SGBluetoothGap` 35.0: requests 13, 18, 2e-2f;
notifications 80000000-80000001, 80000007-8000000b) and the hands-free audio
service (`Nuance_ATP_Audio_Service.DSCPSpeechHandsfreeAudio` 1.0: requests
3-4) as its policy (`release/package.base`, checked against the pin by
`make check-protocol`). Granted, the adapter hands the manager's channel to
the daemon as its descriptor 3 (`NBT_DSI_FD=3`): each DSI client is one the
manager opens and whose requests and notifications it checks (seam S15).
Not granted, `NBT_DSI_FD=`, and no DSI client (seam S17).

## USB: through the manager

The package declares `accessory` optional (bridge 1.19). Granted, the
adapter hands the manager's channel to the daemon as its descriptor 8
(`NBT_ACCESSORY_FD=8`): the manager switches phones to accessory mode with
the daemon's identity (`NBT_USB_MANUFACTURER`, `NBT_USB_MODEL`), claims
iDrive's accessory driver, and carries each accessory's bulk pair; the
daemon's USB reset and its start-up check for a phone left in an earlier
session go through it too (seam S16). Not granted, `NBT_ACCESSORY_FD=`, and
no phone on USB (seam S17).

## Wi-Fi, Bluetooth links and traffic copies: through the manager

The package declares `wifi`, `spp` and `tap` optional (bridge 1.21), the tap
policy `udp:30567@vlan73,tcp:30502@vlan73` (the gesture camera, iDrive's
requests to the KOMBI). Granted, the adapter hands the channels to the daemon
as its descriptors 9, 10 and 11 (`NBT_WIFI_FD`, `NBT_SPP_FD`, `NBT_TAP_FD`):
the phone is told the network the manager reads, the Bluetooth links are
the ones it opens, the gesture and media-list copies are the ones it takes
(seams S18-S20). Not granted, the variable is empty and that part is off
(seam S17): no wireless start, no gestures or KOMBI track list.

The car's profile (`carplay.ini`) is read by the SDK (seam S21) and the
audio connections are built with the SDK's `audioconn` runs (seam S23).

## Bridge 1.6: what the plugin did

The package requires `hold` and `net` and declares `car-data` optional
(`release/package.base`). [src/daemon_bridge.cpp](../src/daemon_bridge.cpp) follows the
plugin's rules (NBT-AAD's `rhmiapp/nbt_aad_app.cpp`), with its own parsers
(`rhmiapp/cds_parse.hpp`).

- **Focus hold** (`hold`): `hold` while the state record's overlay says
  Android Auto is on screen, `peek` while iDrive's favourites bar is
  previewed over it (iDrive keeps the state, nothing is re-asserted),
  `release` when it leaves; unchanged while BACK is held (overlay 2: the daemon
  may minimize). When the manager answers `aside` (iDrive left the blank
  state): during a call iDrive's call screen is held off and the call shows
  in Android Auto, as on cars with Android Auto built in (three times per
  call; when iDrive keeps opening it, iDrive is held again when the call
  ends); reverse, park assist and a camera view are the daemon's own
  (nothing); a key, a car control or the knob that went to the phone in the
  last 3 s (overlay 3-5) or a driving-mode or DSC change in the last 5 s holds
  iDrive again; otherwise the car opened a screen of its own (camera button,
  safety, Check Control) and the daemon gets `hide`, until the driver chooses
  Android Auto again.
- **Car data** (`bridge-cds`): `driving.gear`, `sensors.PDCStatus`,
  `vehicle.dayNightChangeOver`, `driving.mode`, `driving.mode35up`,
  `driving.DSCActive`, `hmi.graphicalContext` (camera views 692, 1023 and Night Vision 835),
  `communication.callStatus0` and `1`, read every 250 ms; each change becomes
  the word above, as the plugin sent it.
- **Firewall** (`bridge-net=tcp:5277@uap0+wfd0`): the manager opens TCP 5277
  on the CarPlay hotspot and the Wi-Fi Direct group for the run (and keeps the
  group on); the daemon gets `NBT_KEEP_PF=1` and leaves the filter on. No
  port, no start: the daemon never switches the filter off (seam S17).

Not carried over: the plugin's "Show iDrive warnings" (Android Auto coming
back by itself after a warning closes), its `NBT_AA_*` options in
`nbt-aad.env` (camera contexts, hard keys, car screens), and its own
settings page.
