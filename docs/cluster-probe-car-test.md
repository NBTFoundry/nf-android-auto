<!-- SPDX-License-Identifier: MPL-2.0 -->
# Android Auto 0.11.0-test: cluster and HUD probe

Text of our own in the instrument cluster and the HUD, through the
cluster's navigation panel. It is a first step towards showing RPM and gear there.
Test build, not a release. No phone needed.

Once started, Android Auto loops through steps **P1 to P6** (3 min 18 s).
The step's name is the panel's street line.

## You need

- G-series car (G31, G01) or Supra. Parked, **engine running** (the HUD
  may stay off with only the ignition on).
- **No route in iDrive's navigation.** An iDrive route takes the panel.
- On the phone: `android-auto-0.11.0-test1.nbt` and `-test2.nbt` from the
  kit folder `aa-cluster-probe`.
- Settings of android-auto: **Cluster probe (test)** `on` (default),
  **Turns in cluster/HUD** `on` (default).

## A. Install and start

| # | Do | Look for |
| --- | --- | --- |
| A1 | Phone app › Downloads › **Add file**: test1, then **Update**; approve on the car | Health check passes |
| A2 | On the car: App Manager › **android-auto** | Starts; label *Waiting for phone* is fine |
| A3 | Go back to any iDrive screen; look at the cluster | Within a few seconds: a navigation panel reading **P1 no arrow** |

## B. One cycle (times from P1)

| Time | Step | Panel shows |
| --- | --- | --- |
| 0:00 | P1 | **P1 no arrow**: no arrow, no distance |
| 0:20 | P2 | **P2 3500 no arrow**, distance 3500 ft asked |
| 0:40 | P3 | **P3 3500 arrow**: straight arrow, 3500 ft |
| 1:00 | P4 1/s | Street line counts: **P4 1/s 1**, **2**, … then **P4 1/s end 12** (4 s) |
| 1:16 | P4 2/s | Same, to **end 24** |
| 1:32 | P4 5/s | Same, to **end 60** |
| 1:48 | P4 10/s | Same, to **end 120** |
| 2:04 | P5 1/s | Arrow, **P5 1/s**; the **distance** counts 1, 2, … to 12 |
| 2:20 | P5 2/s | Distance to 24 |
| 2:36 | P5 5/s | Distance to 60 |
| 2:52 | P5 10/s | Distance to 120 |
| 3:08 | P6 | Panel gone, 10 s; then P1 again |

Watch the **cluster** for a full cycle, then the **HUD** for one.

## C. The four questions

| # | Look at | Note |
| --- | --- | --- |
| Q1 | P1, cluster and HUD | Panel shown with no arrow? Where? Whole text? |
| Q2 | P2, P3 | Is **3500** shown with no arrow (P2)? With the arrow (P3)? Which unit? |
| Q3 | P4, P5, each rate | Does the number follow smoothly, jump, lag, flicker, freeze? Last number before "end"? Cluster and HUD the same? |
| Q4 | During P1-P3: iDrive's HUD menu (CAR › Settings › Head-Up Display › displayed information) | Which items hide or show the panel (Navigation first)? Brightness or height matter? |

Also try the driving modes (Comfort, Sport, Eco Pro) and the cluster's
display settings: does the panel move or vanish?

## D. Clear and update

| # | Do | Look for |
| --- | --- | --- |
| D1 | While it runs: Downloads › **Add file**: test2, then **Update**; approve | Panel gone while it updates; P1 again once it starts |
| D2 | On the car: App Manager › hold the push on **android-auto** › **Stop** | Panel gone within a few seconds |

## Log

After D2 (stopped: the cluster lines are copied in then), phone app ›
Apps › **Android Auto** › **Troubleshoot** › **Show log** › **Share**.
Lines `[ClusterProbe]`: per step, updates sent, refused, send times.

## Back

Setting **Cluster probe (test)** `off` stops the probe. To go back:
Apps › Android Auto › **Versions** › 0.10.1; on the car **Install, even if
older**.

## Results

| Item | Cluster | HUD |
| --- | --- | --- |
| Q1 P1 shown, no arrow | | |
| Q2 P2 distance without arrow | | |
| Q2 P3 distance with arrow, unit | | |
| Q3 P4 1/2/5/10 per s (last number) | | |
| Q3 P5 1/2/5/10 per s (last number) | | |
| Q4 HUD menu items that matter | | |
| P6 / D1 / D2 cleared | | |

With the car model and the cluster type (analogue dials or fully digital).
