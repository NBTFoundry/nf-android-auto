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
make vm-test QNX_CPU=x86
make -C ../sdk test-software-video
make -C ../sdk vm-software-video QNX_CPU=x86
```

The x86 daemon imports libc, libm and libsocket. Its SDK backend decodes
H.264 with OpenH264 and presents centred 800×480 frames at up to 30 fps.
Manager grants a picture-only panel (1282,0,0) and controls visibility.
Startup requires the USB accessory channel and the new panel grant. Evo
keeps its existing Screen windows, decoder, overlays and transport choices.

For a bench comparison set `NBT_VIDEO_NVVA=1` in the adapter environment
before launch. The daemon inherits it. Watch for `NVVA first frame read back`
and any switch to OpenH264. The SDK owns the experimental NVIDIA decoder,
reference surfaces and CPU readback. See the SDK video guide for stream
limits. Leave the variable unset for the software baseline.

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
5. Wireless, screenshots, favourite capture and secondary displays remain
   unavailable on the original NBT. Verify Evo modes before publication.
