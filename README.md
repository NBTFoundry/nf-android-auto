<!-- SPDX-License-Identifier: MPL-2.0 -->
<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/logo-dark.svg">
    <img src="docs/assets/logo-light.svg" alt="NBTFoundry" height="44">
  </picture>
</p>

<h1 align="center">Android Auto for NBT Manager</h1>

> **Warning: installing or modifying this software can brick your head unit. Recovery may require professional service or replacement, at your expense. Provided AS IS; use at your own risk, subject to applicable law.** [Read the risk and liability disclaimer](DISCLAIMER.md).

[NBT-AAD](https://github.com/Sq00ky/Supra-iDrive6-Android-Auto), native
Android Auto for BMW NBT EVO (iDrive 6) and the Toyota GR Supra, as an
application of [NBT Manager](https://github.com/NBTFoundry/manager): installed
and updated from the phone, signed, health-checked and rolled back like every
other application, with its settings in the manager.

NBT-AAD is by nanaisu and its contributors. This repository pins it as a
submodule from NBTFoundry's fork: NBT-AAD v1.9.133 with twenty-one changes kept on
our fork ([seams S1, S6 to
S25](docs/upstream-interface.md#seams-changes-kept-on-our-fork-nbtfoundrysupra-idrive6-android-auto)):
its files under `NBT_DATA_DIR`, its MOST client over NBT Manager's
`most` socket, its picture through the SDK's video decoder, the iDrive
controller as the manager decodes it, its voice prompts through the
manager's mixer, the car's microphone from the manager, its display composed
through the manager, its SOME/IP cluster links and automatic cluster protocol
selection, TLS through the SDK's mbedTLS library, iDrive Bluetooth/speech DSI
services through the manager, phones on USB through the manager, the car's
Wi-Fi details, Bluetooth links and traffic copies from the manager, the car's
profile, route guidance and audio routes through the SDK and the manager, and
iDrive's favourites bar copied by the manager; and none of NBT-AAD's own ways
to the car left in the build (S17): a part the manager does not grant stays
off. The touch screen comes from the manager too, relayed by the
adapter to the daemon's own touch forwarder. It adds an adapter, an
[SDK](https://github.com/NBTFoundry/sdk) application that starts NBT-AAD's
daemon and stands for it on the manager's bridge, and gives the daemon the
SDK's audio library for its native audio.

Part of [NBTFoundry](https://github.com/NBTFoundry):
[manager](https://github.com/NBTFoundry/manager) ·
[sdk](https://github.com/NBTFoundry/sdk) ·
[mobile-app](https://github.com/NBTFoundry/mobile-app) ·
[installer](https://github.com/NBTFoundry/installer) ·
[toolchains](https://github.com/NBTFoundry/toolchains)

Not affiliated with or endorsed by BMW AG, BlackBerry Limited, Toyota, Google or
NBT-AAD's authors. QNX is a trademark of BlackBerry Limited; Android Auto is a
trademark of Google LLC.

## What it adds to NBT-AAD

- **Installed and updated from the phone:** signed packages, a health check
  after each update, and a rollback when a version does not start.
- **Native audio through NBT Manager's mixer:** Android Auto's sound plays
  with every other application's at once, on the source NBT Manager's Native
  audio setting picks. On Media source the volume goes down to 0 like the
  radio's (the default input stops at 25), and iDrive does not switch to its
  Media screen when Android Auto's sound starts.
- **Android Auto's picture through the SDK's video decoder:** an input of
  its own on the head unit's decoder, so CarPlay's is never taken over, and
  a lost frame waits for the next keyframe instead of showing a damaged
  picture.
- **The phone app beside Android Auto:** it reuses Android Auto's car Wi-Fi,
  so managing the car never drops Android Auto's connection (confirmed over
  Wi-Fi Direct).
- **Settings, logs and crash reports in the phone app.** One **Connection**
  setting picks how the phone connects: `wifi-direct` (the car's Wi-Fi
  Direct group, the default), `wifi-hotspot` (the CarPlay hotspot, cars with
  the CarPlay licence) or `usb` (beta).
- **A page in the phone app** (Car › Android Auto › Phone page): the
  connection, the Connection setting, the NBT-AAD version, and Restart Android
  Auto, in the language set in NBT Manager (`src/text`, `make text`). The
  car's status line stays English.

## Controls

- **Knob, push, tilts, BACK:** Android Auto.
- **MENU, MEDIA, NAV, COM, MAP:** go to Android Auto, which keeps the screen.
  **MENU opens iDrive** (setting) gives MENU back to iDrive's main menu.
- **OPTION:** does nothing (NBT Manager 0.40.2 or later; restart the head unit
  after updating).
- **Back to iDrive:** hold BACK about 2.5 s. NBT Manager opens; BACK again for
  iDrive.

## Status

**A test build, not for use while driving.** With NBT Manager's bridge 1.6
the adapter does what NBT-AAD's own iDrive plugin did: it holds iDrive's focus
under Android Auto, steps aside for the reverse camera, park assist, camera
views and screens the car opens, keeps Android Auto during calls, feeds the
daemon its car data and has the manager open its port in the packet filter;
see [docs/upstream-interface.md](docs/upstream-interface.md). The package
declares bridge 1.22 (the touch screen, the iDrive controller, the
microphone, the display composition, SOME/IP cluster links, iDrive DSI
services, USB accessory mode, Wi-Fi details, Bluetooth links, traffic copies
and iDrive's favourites bar through the manager) and carries what the phone
app shows before an install (the NBT-AAD version, its licence and notice), so
it needs NBT Manager 0.28.2 or later. The car test is [docs/car-test.md](docs/car-test.md). The adapter refuses to start while
another install's daemon runs.

```mermaid
flowchart LR
  MGR["NBT Manager<br/>(host)"] <-->|"bridge: ready · heartbeat<br/>status · show · stop<br/>hold · car data · net · phone page"| AD["adapter<br/>nbt-android-auto"]
  AD -->|"spawn · settings as NBT_* · flags<br/>MOST socket · SOME/IP · DSI · USB"| AAD["NBT-AAD daemon<br/>(v1.9.133 + S1, S6 to S25)"]
  AD <-->|"UDP 52790: ping · show · quit<br/>car words · hide<br/>/dev/shmem records"| AAD
  AAD -->|"native audio<br/>(nbt-asound.so)<br/>voice prompts"| MIX["NBT Manager's<br/>audio mixer"]
  AAD <-->|"MOST records<br/>(NBT_MOST_FD)<br/>controller states<br/>microphone"| MGR
  MGR -->|"touch frames<br/>(NBT_TOUCH_FD)"| AD
  AD -->|"touch messages<br/>(loopback UDP)"| AAD
```

## Build and test

Linux host: gcc, Python 3, and the sibling checkouts `../sdk` and `../manager`.

```sh
git submodule update --init
make test           # protocol check against the pin, unit tests, the adapter with a fake daemon
make test-asan      # the same under AddressSanitizer/UBSan
make test-upstream  # NBT-AAD's own host tests, at the pin
```

Head unit (QNX 6.5 ARMv7), without the QNX SDP: the NBT toolchain's QNX
target builds both programs (the SDK's `docs/native-apps.md`):

```sh
make -C ../sdk toolchain   # once
make qnx qnx-check
make vm-test               # QNX 6.5 SP1 under QEMU (the SDK's VM; needs the SP1 tools locally)
make package APP_KEY=<key> APP_VERSION=<x.y.z> APP_SEQ=<n>
```

`qnx` builds the adapter on the SDK, and the daemon from NBT-AAD's sources as
its Makefile lists them, linked against libsocket, libscreen, libm and libc
only (`qnx-check` fails on any other); then appends
the daemon to the adapter: `build/nbt-android-auto-qnx` is the package's one
executable.

## Releases

`.github/workflows/ci.yml` runs the protocol check, the tests, the same under
ASan/UBSan, NBT-AAD's own tests and the head-unit build on every push and pull
request. A `vX.Y.Z` tag runs `.github/workflows/release.yml`: NBT Manager's application
release workflow builds the package with the NBT toolchain (no QNX SDP, no
private image), signs it with the apps
key after approval (the `release` environment, secret `APPS_SIGNING_KEY`, tags
`v*` only) and publishes `android-auto-X.Y.Z.nbt`. The tag is this
repository's own version (the sequence is X·10⁶ + Y·10³ + Z); each release
names the NBT-AAD commit it carries. `release/sdk.ref` is the SDK commit that
both the release and `ci.yml` build against:
[SDK 0.19.0](https://github.com/NBTFoundry/sdk/releases/tag/v0.19.0). A local test package takes
`APP_VERSION` and `APP_SEQ`.

## Settings

`src/settings.def` is the one table: the manager's choices, and the `NBT_*`
variable or flag file each gives the daemon. `make package-args` writes
`release/package.args` from it; `make test` fails when either is stale or
names something the pinned daemon does not have.

## Moving the pin

```sh
git -C third_party/nbt-aad fetch origin && git -C third_party/nbt-aad checkout <tag or seam branch>
make test test-upstream && make qnx-check vm-test
make notice         # when NBT-AAD's notices changed
```

Changes NBT-AAD needs stay on branches of our fork,
`NBTFoundry/Supra-iDrive6-Android-Auto`, rebased onto each NBT-AAD release
the pin moves to.

## License

Copyright (c) 2026 Fabien Poussin. This repository's original code, tests,
build scripts and documentation are licensed under **MPL-2.0**; see
[LICENSE](LICENSE).

NBT-AAD is licensed under the **PolyForm Noncommercial License 1.0.0**
([LICENSES/PolyForm-Noncommercial-1.0.0.txt](LICENSES/PolyForm-Noncommercial-1.0.0.txt)).
The package contains it, so the package is for noncommercial use only and
carries its Required Notice:

Required Notice: Copyright (c) 2026 nanaisu - NBT-AAD (https://github.com/Sq00ky/Supra-iDrive6-Android-Auto)

The NBT App SDK's TLS client links mbedTLS (**Apache-2.0**,
[LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt)). See
[legal/README.md](legal/README.md) for all notices.

### Automatic connection

Connection defaults to `auto`: USB when App Manager has no Wi-Fi phone pairings,
Wi-Fi Direct otherwise. The count is read when Android Auto starts; restart it
after adding or forgetting a pairing. On Managers before 0.30.0, or if the count
cannot be read, Automatic keeps the historical Wi-Fi Direct default. Explicit
`wifi-direct`, `wifi-hotspot` and `usb` choices are preserved on updates and never
changed by pairing another phone. Manager's listeners remain independent of this
application setting. Release Manager USB before starting wired Android Auto.

## Shared HUD for other apps

The [optional HUD renderer](hud/README.md) builds separately and uses
the same cluster drivers. It can run without Android Auto or a phone.
