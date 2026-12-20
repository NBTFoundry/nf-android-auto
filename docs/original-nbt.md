<!-- SPDX-License-Identifier: MPL-2.0 -->
# Android Auto on the original NBT (prototype)

Status of the x86 (HU_NBT, `qnx6.5-x86`) work. Nothing here is released; the
original NBT itself: NBT Manager's `docs/original-nbt.md`.

## Builds

With the SDK branch `nbt-x86-aa` (QNX programs on the NBT toolchain's i686
target):

```sh
make qnx qnx-check QNX_CPU=x86      # into build/x86
```

The adapter, NBT-AAD's daemon and the audio library build unchanged and
import only what QNX 6.5.0 SP1 (x86) provides. What does not work yet:

- The daemon's windows use QNX Screen (`video_manager`, `volume_osd`,
  `usb_offer_osd`, `screenshot`, the panel size in `car_profile_sdk`, the
  cluster video): the original NBT shows programs through KD/EGL windows on
  WAL, not Screen. 30 `screen_*` imports.
- The adapter names `libscreen`, `libEGL` and `libGLESv2` without using them
  (the SDK's QNX link flags): they must go on x86.
- The SDK's `VideoDecoder` (S7) uses Evo's decoder pipeline: no x86 backend.

## Pieces

| Piece | Verdict | Why |
| --- | --- | --- |
| Video | Software decoding, 800x480 at 30 fps, borderline | Host measurements scaled to the Atom: about half of one hardware thread for typical pictures, too slow for noisy pictures or 720p. Only the unit can tell (`h264-probe-qnx`, below) |
| Picture on screen | Yes | A KD/EGL window on WAL drawn by the CPU, as the manager and Doom do (`present_pixels`); 800x480 unscaled, centred |
| Panel, overlay, favourites | Not at first | `panel`, `capture` and touch's panel size are LayerManager-only in the manager; without them the daemon's own picture window is enough |
| Controller | Yes | S8 (the manager's decoded controller), checked in the emulator for the manager |
| Touch | No | The original NBT has no touch screen; the controller drives Android Auto |
| USB (wired) | Likely | The manager's `accessory` uses the same driver paths on this unit; unchecked on a unit |
| Wireless | Not yet | The car's Wi-Fi (`uap0`, access point) fits Android Auto's wireless mode; the Bluetooth service it needs is not worked out on this unit's stack |
| Audio, voice prompts | Likely, open | The mixer's pieces exist; the audio connection's tool and the inputs' names are unchecked |
| Microphone | Open | Follows the mixer's capture |

## Plan

1. SDK: QNX programs for x86 (branch `nbt-x86-aa`: target, NEON flags);
   link flags without Screen/EGL/GLES on x86; the SDK's own Screen code
   (video, lifecycle) on the KD seam as for modules. Small.
2. Unit: `h264-probe-qnx` with iDrive running (parked): decode time, late
   pictures at 30 fps. Decides the next steps. Needs only SSH.
3. SDK: an x86 `VideoDecoder` backend: openh264 (BSD-2-Clause) on its own
   thread, I420 to XRGB/RGB565 with SSE2, presented in a KD window on the
   surface's WAL id; the same `decode()`/`kBusy`/IDR contract. Medium.
4. NBT-AAD seam S26: on x86, no Screen windows (picture by the SDK's
   decoder, no volume pill, no USB offer, no screenshot), panel size from the
   SDK, cluster video off. Medium.
5. Android Auto's video configuration on x86: 800x480, 30 fps only. Small.
6. Package and release for `qnx6.5-x86` as Doom does; wired only. Small.
7. Later: wireless (Bluetooth service), the volume pill and favourites on
   WAL, a hardware decoder path.

## Tests without a car

- `make h264-probe-host` in the SDK branch: openh264 and the probe.
- `make vm-h264 QNX_CPU=x86`: the probe under QNX 6.5's x86 kernel (the VM
  runs at the host's speed: no timing).
- This repository's host tests are unchanged.

## Only a unit can tell

Decode speed with iDrive running; KD window over the Android Auto hold;
USB accessory switching; the audio connection and inputs; whether the
microphone opens.
