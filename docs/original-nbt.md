<!-- SPDX-License-Identifier: MPL-2.0 -->
# Android Auto on the original NBT (prototype)

Status of the x86 (HU_NBT, `qnx6.5-x86`) work. Nothing here is released; the
original NBT itself: NBT Manager's `docs/original-nbt.md`.

## Priority and architecture

Android Auto is the priority for original NBT app support. Build both packages
from one source revision, with one NBT-AAD pin and one app version. Keep the
session, phone protocol, negotiation, controls and reconnect logic shared.
The app selects features from reported capabilities. CPU and head unit checks
belong in SDK backends and Manager services.

- Manager owns display allocation, focus, camera and video preemption,
  controller routing, USB ownership and wireless service availability.
- The SDK exposes panel geometry, drawing surfaces, H.264 playback, audio
  input and output, and supported modes. It hides window systems, decoder
  selection, pixel conversion and platform libraries from the app.
- A missing optional capability disables only that feature. Preserve Evo's
  existing modes, wireless, overlays and cluster support. If a required
  capability is missing, report it before starting projection.

## Builds and tests

Use the SDK and Manager worktrees for this branch. Initialize the submodules
and install NASM. Both targets build the same adapter and NBT-AAD revision.

```sh
make qnx-check
make qnx-check QNX_CPU=x86
make test
make test-wireless
make vm-test QNX_CPU=x86
make -C ../sdk test-software-video
make -C ../sdk vm-software-video QNX_CPU=x86
```

The x86 daemon imports libc, libm and libsocket. The SDK tries NVIDIA
H.264 decoding by default and falls back to OpenH264. It presents centred
800×480 frames at up to 30 fps.
Manager grants a picture-only panel (1282,0,0) and controls visibility.
Startup requires the new panel grant and the USB accessory channel, unless
Connection is `wifi-hotspot`. Evo keeps its existing Screen windows,
decoder, overlays and transport choices.

Watch for `NVVA first frame read back` and any switch to OpenH264.
For software-only playback set `NBT_VIDEO_NVVA=0` in the adapter environment
before launch. The daemon inherits it. Unset it to restore automatic selection.
See the SDK video guide for the experimental NVIDIA decoder's stream limits.

For local packages use the same APP_VERSION and APP_SEQ with both builds.
The original NBT package has an -x86 suffix. No original NBT release yet.

## Validation still needed

The VM verifies executable loading and missing USB handling. Decoder tests
exercise two sessions with simulated output. Manager tests simulate WAL
and camera notifications. The complete phone session needs a parked unit.

1. Check wired negotiation, controller focus, sound, voice and microphone.
2. Measure decode and presentation latency under navigation and audio load.
   Check idle screens, disconnect, reconnect and return to iDrive.
3. Confirm camera and video priority through repeated transitions and after
   teardown. Check that the normal audio source still works after exit.
4. Compare hardware candidates inside the SDK against this software baseline.
   Select on sustained latency, CPU use and safe display ownership.
5. Screenshots, favourite capture and secondary displays remain unavailable
   on the original NBT; wireless is the opt-in test below. Verify Evo modes
   before publication.

## Wireless feasibility

[Google's wireless requirements](https://support.google.com/androidauto/answer/6348019?hl=en)
call for a phone with 5 GHz Wi-Fi. The [Marvell 88W8688 brief](https://deviwiki.com/files/Marvell/88W8688.pdf)
lists 802.11a at 5 GHz and b/g at 2.4 GHz. Silicon support alone cannot
confirm the fitted RF front end, channel policy or AP firmware on a BMW unit.

The Manager original NBT inventory identifies an AP-only Marvell configuration.
With WLAN enabled, iDrive owns `uap0` and DHCP. The Manager phone service
already reads the AP name and key via uaputl. A phone joining this AP does
not need Wi-Fi Direct. The other half of the connection is Bluetooth.

The pinned NBT-AAD milestone-7 sources describe the required handoff.
`bluetooth_manager.cpp` uses `BSS_GAP.SGBluetoothGap` `35.0` and the Manager
`spp` channel on Evo. `wireless_setup.cpp` sends the start endpoint, then AP
credentials, BSSID and security type. Static analysis shows the original NBT
runs the same Harman WICOME / SCP stack with `BSS_GAP.SGBluetoothGap` `23.1`,
dynamic USPP (`/dev/btspp0-3` via `ServiceConnect`), and no trailing padding on
final DSI strings. Manager now implements both original NBT backends (on branch
`nbt-x86-aa`): `wifi` reads live `uap0` credentials via `uaputl` and reports
Wi-Fi Direct absent; `net` skips `wfd0`; `dsi` adapts `35.0` to `23.1` and
accepts incoming `ServiceRequest` informs for app-registered SPP names while
leaving stock BMW profiles untouched.

The SDK reports each transport (`nbt/app/projection.hpp`):
`wireless_direct` is absent here, `wireless_hotspot` is `kWirelessOptIn`, and
`wireless` (automatic choice) stays off. Connection offers `auto`,
`wifi-hotspot` (phone page: Car Wi-Fi (test)) and `usb` (`AA_CHOICES_X86`,
`release/package-x86.args`). `auto` and a `wifi-direct` left from Evo mean
USB. `wifi-hotspot` runs the daemon's CarPlay-hotspot mode: AP name and key
from the Manager `wifi` bridge, listener on `uap0` (172.16.222.1:5277), the
start over `/dev/btspp0`.

`make test-wireless` runs that path on the host: the real Manager worker
(`managerd-test`, fake GAP 23.1 and `uaputl`), the adapter and the daemon
built as the original NBT, in unprivileged network and mount namespaces. A
fake phone gets the ServiceConnect link (a pseudo-terminal), the start and AP
facts, connects from 172.16.222.100 and stops after the daemon's TLS
ClientHello. Its ServiceRequest names the registered service `AndroidAuto`.
Evo phones name `SPP` (NBT-AAD's `sppRequestHolds`); the Manager matches
registered names only, so `NF_AA_GAP_SERVICE=SPP` fails until it accepts
`SPP` too.

1. With WLAN already enabled, record the operating channel (the driver has
   5 GHz tables, while `uaputl` enforces 2.4 GHz and stock `hostapd.conf` uses
   `hw_mode=b`, `channel=3`), security type, DHCP lease success and local TCP
   reachability to port 5277 through a Manager grant. Keep SSIDs, keys and
   phone addresses out of reports.
2. Verify on a physical unit that `BSS_GAP.SGBluetoothGap` `23.1` accepts AA's
   UUID registration (`type=0`), that Manager's `ServiceConnect` beats
   `Connectivity`'s `ServiceReject` and creates `/dev/btspp0`, and that normal
   HFP/A2DP calls remain unaffected.
3. Exercise the existing wireless handshake and reconnect tests, then verify
   on a phone that joins, starts projection, disconnects and reconnects.
   Measure latency under audio load. Keep the wireless capability off until
   the radio, Bluetooth control path and TCP session all pass.
