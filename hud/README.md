# Shared HUD renderer

This is a separate headless app for NBT Evo. It reuses the NBT-AAD drivers
pinned here. It runs without a phone or a projection session. Client apps
use the SDK's `nbt::app::Hud` on Manager bridge 1.25. Only this renderer
needs the cluster transport permissions. The packaged renderer includes
NBT-AAD code under PolyForm Noncommercial 1.0.0. See the [license](../third_party/nbt-aad/LICENSE.md)
and [notices](../legal/NOTICE.txt).

## Setup for a parked test

1. Install a matching test build of Manager, HUD and the client app.
2. Select **Cluster profile** in the HUD settings. Use a known matching
   layout. The default is **off**. Restart HUD after changing the profile.
3. Start HUD, then open the client. For Gauges enable **RPM and gear in HUD**
   with a live data source. Stop direct cluster writers such as Android Auto
   first. Keep the vehicle parked throughout the test.

| Profile | Output |
| --- | --- |
| j29, g30 | KOMBI guidance over SOME/IP. Text, instruments and turns with distance |
| 6wa | MOST HUDTerminal. Text, instruments and turns. Choose 6wa, 6wa-f15 or 6wa-f30 under **6WA layout** |
| 6wb | MOST classic HUD navigation bitmap, 250 × 116 terminal |
| 6wb-nbt | MOST NBT-coded 6WB navigation bitmap, 184 × 89 terminal |

The last profile describes the terminal coding. This package targets ARM
NBT Evo. Physical projection depends on the car, coding and display settings.
A guidance panel may appear only in the instrument cluster. No profile is
selected automatically from a missing response.

The 6WB profiles take navigation images from apps. The SDK supplies a
160 × 96 four-color raster. The renderer fits it to the terminal, waits
for each acknowledgement and coalesces updates. This is a low-rate map.
Android Auto's separate projected video stream and the G30 video player
are outside this package. The existing Android Auto app keeps its own
turns and exclusive panel use.

The renderer waits for an explicit idle answer from iDrive. When the car
takes the panel it drops its local drawing state without cancelling the
incoming route. Test route changes, loss of a source, removal of power,
link failure and normal shutdown on each vehicle before enabling autostart.
A display or renderer crash can prevent a final clear.

## Build and verification

With sibling SDK and Manager checkouts on the matching branches, run
`make hud-check` for the ARM executable, QNX import check and simulated
J29 and MOST terminals. After building Manager's host tests, run
`make hud-integration` for the real host, renderer and a loopback cluster.
`make hud-package APP_KEY=... APP_VERSION=... APP_SEQ=...` builds the
separate test package. The Android Auto package stays independent.

To add a layout, keep the application contract stable. Add the renderer
profile, advertise only the features it implements, limit the signed bus
policy to the methods it uses and test takeover and cleanup against a fake
terminal before a parked check.
