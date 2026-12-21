// SPDX-License-Identifier: MPL-2.0
// nbt-android-auto: NBT-AAD's daemon as an NBT Manager application.
//
// The manager starts this adapter; the adapter copies the daemon it carries
// into the application's data folder, starts it with the settings the manager
// keeps, and stands for it on the bridge: readiness and heartbeats while the
// daemon answers its control port, "show" for the manager's bring-to-front,
// the daemon's status as the menu label, and a stop the way iDrive's Force
// Stop did. The daemon itself is NBT-AAD with NBTFoundry's seams
// (docs/upstream-interface.md).
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "daemon.hpp"
#include "daemon_bridge.hpp"
#include "daemon_log.hpp"
#include "daemon_settings.hpp"
#include "nbt/app/projection.hpp"
#include "daemon_status.hpp"
#include "listener_watch.hpp"
#include "nbt/app/clock.hpp"
#include "nbt/app/lifecycle.hpp"
#include "nbt/app/log.hpp"
#include "nbt/app/parse.hpp"
#include "nbt/ui/text.hpp"
#include "phone_page.hpp"
#include "protocol.hpp"
#include "touch_relay.hpp"

using nbt::app::Lifecycle;
using nbt::app::log_info;
using nbt::app::monotonic_ms;

namespace {

const unsigned kStartAnswerMs = 4500; /* the manager wants readiness within 5 s */
const unsigned kPingEveryMs = 2000;
const unsigned kPingTimeoutMs = 500;
const int kPingMissesMax = 3; /* then the daemon is taken as hung */
const unsigned kLoopMs = 100;
/* A restart from the phone: "quit", SIGTERM, SIGKILL as Daemon::stop()
 * does, then the new daemon's first answer, all without missing a
 * heartbeat. */
const unsigned kRestartTermMs = 3000;
const unsigned kRestartKillMs = 10000;
const unsigned kRestartAnswerMs = 10000;
/* Restarts for a taken Android Auto port (src/listener_watch.hpp) in one
 * run: a port held by something the restart does not free stays taken. */
const int kTakenRestartsMax = 3;

/* The manager's health check: the daemon loads here, nothing else is touched
 * (no Bluetooth, Wi-Fi, firewall or screen). */
int run_check(Lifecycle& lc, aa::Daemon& daemon) {
  if (!daemon.loads()) return 1;
  log_info("check: %s loads on this head unit", daemon.path());
  if (!lc.send_ready()) return 1;
  while (!lc.stopping()) {
    lc.tick(monotonic_ms(), "Checked", NULL);
    usleep(kLoopMs * 1000);
  }
  return 0;
}

/* A daemon already on the port: one this adapter left behind is stopped; any
 * other (a hand or NBTApps install) is left alone and this start fails. */
bool claim_port(Lifecycle& lc, aa::Daemon& daemon) {
  if (!daemon.answers(300)) return true;
  if (daemon.answering_is_ours()) {
    log_info("a daemon from an earlier start still runs: stopping it");
    return daemon.quit_answering(10000);
  }
  log_info("another NBT-AAD daemon answers on the control port: stop that install first");
  lc.send_status(monotonic_ms(), "Another install runs");
  return false;
}

/* Waits for the new daemon's first answer. */
bool await_answer(Lifecycle& lc, aa::Daemon& daemon) {
  const uint64_t deadline = monotonic_ms() + kStartAnswerMs;
  while (monotonic_ms() < deadline && !lc.stopping()) {
    int status = 0;
    if (!daemon.running(&status)) {
      log_info("daemon ended while starting, status 0x%x", static_cast<unsigned>(status));
      return false;
    }
    if (daemon.ping(kPingTimeoutMs)) return true;
  }
  log_info("daemon did not answer within %u ms", kStartAnswerMs);
  return false;
}

/* The state record when this daemon wrote it, else NULL. */
const aa::DaemonState* own_state(const aa::Daemon& daemon, aa::DaemonState* state) {
  return aa::read_state(state) && state->pid == daemon.pid() ? state : NULL;
}

/* A restart the phone asked for, step by step from the main loop. */
struct Restart {
  enum Step { kNone, kStopping, kStarting } step;
  uint64_t since_ms;
  bool termed, killed;
};

void begin_restart(Restart& r, Lifecycle& lc, aa::DaemonBridge& bridge, aa::Daemon& daemon) {
  bridge.poll(lc, daemon, NULL, monotonic_ms()); /* releases the hold */
  daemon.send(aa::kQuit);
  r.step = Restart::kStopping;
  r.since_ms = monotonic_ms();
  r.termed = r.killed = false;
}

/* One step of a restart; false when the new daemon cannot start or answer. */
bool restart_step(Restart& r, aa::Daemon& daemon, aa::ListenerWatch& listener, char* const* env,
                  uint64_t now) {
  int status = 0;
  if (r.step == Restart::kStopping) {
    if (daemon.running(&status)) {
      if (!r.termed && now - r.since_ms >= kRestartTermMs) r.termed = daemon.signal(SIGTERM);
      if (!r.killed && now - r.since_ms >= kRestartKillMs) r.killed = daemon.signal(SIGKILL);
      return true;
    }
    log_info("restart: daemon stopped, status 0x%x", static_cast<unsigned>(status));
    /* What it started and left (a child holding its old listener) goes too. */
    const int left = aa::signal_group_leftovers(SIGKILL);
    if (left) log_info("restart: %d process(es) the daemon left stopped", left);
    listener.reset();
    if (!daemon.start(env)) return false;
    r.step = Restart::kStarting;
    r.since_ms = now;
    return true;
  }
  if (!daemon.running(&status)) {
    log_info("restart: daemon ended while starting, status 0x%x", static_cast<unsigned>(status));
    return false;
  }
  if (daemon.ping(kPingTimeoutMs)) {
    log_info("restart: daemon answers");
    r.step = Restart::kNone;
    return true;
  }
  if (now - r.since_ms >= kRestartAnswerMs) {
    log_info("restart: daemon did not answer within %u ms", kRestartAnswerMs);
    return false;
  }
  return true;
}

/* The started daemon, until it ends or the manager stops the application. */
int watch(Lifecycle& lc, aa::Daemon& daemon, aa::ListenerWatch& listener, char* const* env) {
  if (!await_answer(lc, daemon) || !lc.send_ready()) {
    daemon.stop();
    return 1;
  }
  aa::DaemonBridge bridge;
  bridge.init(lc, monotonic_ms());
  aa::PhonePage phone;
  log_info("phone page %s", phone.init() ? "on" : "off");
  Restart restart = {Restart::kNone, 0, false, false};
  int taken_restarts = 0;
  bool taken_reported = false;
  int misses = 0;
  uint64_t last_ping = monotonic_ms();
  while (!lc.stopping()) {
    const bool restarting = restart.step != Restart::kNone;
    phone.show(aa::current_status(aa::T_STARTING), lc.settings(), restarting, aa::current_hint());
    if (phone.restart_requested() && !restarting) {
      log_info("phone: restarting Android Auto");
      begin_restart(restart, lc, bridge, daemon);
      continue;
    }
    if (restarting) {
      const uint64_t now = monotonic_ms();
      lc.tick(now, "Restarting", NULL);
      if (!restart_step(restart, daemon, listener, env, now)) {
        daemon.stop();
        return 1;
      }
      if (restart.step == Restart::kNone) {
        misses = 0;
        last_ping = monotonic_ms();
      } else {
        usleep(kLoopMs * 1000);
      }
      continue;
    }
    int status = 0;
    if (!daemon.running(&status)) {
      log_info("daemon ended, status 0x%x", static_cast<unsigned>(status));
      bridge.poll(lc, daemon, NULL, monotonic_ms()); /* releases the hold */
      return 1;
    }
    if (lc.consume_show_requested()) daemon.send(aa::kShow);
    const uint64_t now = monotonic_ms();
    aa::DaemonState state;
    bridge.poll(lc, daemon, own_state(daemon, &state), now);
    if (listener.poll(now)) {
      if (taken_restarts < kTakenRestartsMax) {
        ++taken_restarts;
        log_info(
            "daemon: its Android Auto port is taken by a socket it no longer owns (\"Address "
            "already in use\"), the phone would connect to nothing: restarting it (%d of %d)",
            taken_restarts, kTakenRestartsMax);
        begin_restart(restart, lc, bridge, daemon);
        continue;
      }
      if (!taken_reported) {
        taken_reported = true;
        log_info("daemon: its Android Auto port is still taken after %d restarts: left as is",
                 kTakenRestartsMax);
      }
    }
    if (now - last_ping >= kPingEveryMs) {
      last_ping = now;
      misses = daemon.ping(kPingTimeoutMs) ? 0 : misses + 1;
      if (misses >= kPingMissesMax) {
        log_info("daemon stopped answering");
        daemon.stop();
        return 1;
      }
    }
    /* The status line is English (NBT Manager shows printable ASCII there). */
    if (misses == 0) lc.tick(now, aa::english(aa::current_status(aa::T_RUNNING)), NULL);
    usleep(kLoopMs * 1000);
  }
  daemon.stop();
  return 0;
}

int run_user(Lifecycle& lc, aa::Daemon& daemon, const char* data_dir) {
  aa::DaemonSettings settings;
  if (!aa::daemon_settings(lc.settings(), &settings)) {
    log_info("settings table does not apply");
    return 1;
  }
  if (!aa::apply_flags(settings, data_dir)) return 1;
  /* Wireless where an automatic choice may go wireless (NBT Evo: Wi-Fi
   * links always, as before), else only when chosen (the original NBT's
   * access point, an experimental opt-in). */
  const char* mode = aa::connection_mode(lc.settings().get("connection"));
  const bool wireless = nbt::app::projection.wireless || strcmp(mode, "usb") != 0;
  if (!nbt::app::projection.wireless) log_info("connection: %s", mode);
  /* The manager opened the daemon's port (capability `net`, required): the
   * daemon leaves the packet filter on and writes nothing into the car's own
   * rules (it forces both itself too, seam S17). */
  if (!lc.net_rules()[0]) {
    log_info("NBT Manager opened no port for the phone (net): not started");
    return 1;
  }
  if (!aa::add_env(&settings, aa::kKeepPfVar, "1") ||
      !aa::add_env(&settings, aa::kPfAutoVar, "0")) {
    return 1;
  }
  /* The cluster's protocol from the car itself (seam S13), never a setting. */
  if (!aa::add_env(&settings, aa::kClusterVar, aa::kClusterAuto)) return 1;
  /* Native audio plays through the SDK's nbt-asound.so, as every
   * application's sound: NBT Manager's mixer, which builds the audio
   * connection the manager's Native audio setting names and keeps iDrive
   * from switching to it; the library finds the manager's variables in the
   * daemon's environment. Without it, no native audio (seam S17). */
  const char* asound = daemon.install_asound();
  if (!aa::add_env(&settings, aa::kBrowserEntVar, "0")) return 1;
  if (asound[0]) {
    if (!aa::add_env(&settings, aa::kBrowserAsoundVar, asound) ||
        !aa::add_env(&settings, aa::kBrowserConnVar, "0")) {
      return 1;
    }
    log_info("native audio: through %s%s", asound,
             getenv("NBT_AUDIO_MIXER") ? ", the manager's mixer" : "");
  }
  /* NBT Manager's MOST socket (capability `most`): the daemon's MOST client
   * runs over it, under the package's policy (seam S6). */
  int most_fd = -1;
  const char* most = getenv(aa::kMostFdVar);
  if (lc.has_cap("most") && most && nbt::app::parse_int_range(most, 3, 7, &most_fd)) {
    daemon.pass_fd(most_fd, most_fd);
    log_info("MOST: through the manager (fd %d)", most_fd);
  } else if (most && !aa::add_env(&settings, aa::kMostFdVar, "")) {
    return 1; /* not passed on: no MOST (seam S17) */
  }
  /* NBT Manager's controller while iDrive is held for Android Auto
   * (capabilities `controller` and `hold`): the daemon reads it on the thread
   * of its MOST client over the manager's socket (seam S8). Without it, no
   * knob: the MOST policy has no controller rule. */
  const int controller_fd = lc.has_cap("controller") && lc.has_cap("hold") && most_fd >= 0 &&
                                    most_fd != aa::kDaemonControllerFd
                                ? lc.controller_fd()
                                : -1;
  if (controller_fd >= 0) {
    char fd[4];
    snprintf(fd, sizeof(fd), "%d", aa::kDaemonControllerFd);
    if (!aa::add_env(&settings, aa::kControllerFdVar, fd)) return 1;
    daemon.pass_fd(aa::kDaemonControllerFd, controller_fd);
    log_info("controller: through the manager (daemon fd %d)", aa::kDaemonControllerFd);
  } else if (getenv(aa::kControllerFdVar) && !aa::add_env(&settings, aa::kControllerFdVar, "")) {
    return 1;
  }
  /* NBT Manager's microphone while Android Auto is on screen (capability
   * `mic`): the daemon asks for it on its descriptor 5 (seam S10). Without
   * it, no microphone (seam S17). Its voice prompts reach the manager's
   * mixer through NBT_AUDIO_MIXER (seam S9). */
  const int mic_fd = most_fd != aa::kDaemonMicFd ? lc.mic_fd() : -1;
  if (mic_fd >= 0) {
    char fd[4];
    snprintf(fd, sizeof(fd), "%d", aa::kDaemonMicFd);
    if (!aa::add_env(&settings, aa::kMicFdVar, fd)) return 1;
    daemon.pass_fd(aa::kDaemonMicFd, mic_fd);
    log_info("microphone: through the manager (daemon fd %d)", aa::kDaemonMicFd);
  } else if (getenv(aa::kMicFdVar) && !aa::add_env(&settings, aa::kMicFdVar, "")) {
    return 1;
  }
  /* NBT Manager's SOME/IP links to the instrument cluster (capability
   * `someip`): the daemon's KOMBI connections open through it on its
   * descriptor 4, under the package's policy (seam S12). Without it, no
   * cluster connection (seam S17). */
  int someip_fd = -1;
  const char* someip = getenv(aa::kSomeipFdVar);
  if (lc.has_cap("someip") && someip && nbt::app::parse_int_range(someip, 3, 1023, &someip_fd)) {
    char fd[4];
    snprintf(fd, sizeof(fd), "%d", aa::kDaemonSomeipFd);
    if (!aa::add_env(&settings, aa::kSomeipFdVar, fd)) return 1;
    daemon.pass_fd(aa::kDaemonSomeipFd, someip_fd);
    log_info("SOME/IP: through the manager (daemon fd %d)", aa::kDaemonSomeipFd);
  } else if (someip && !aa::add_env(&settings, aa::kSomeipFdVar, "")) {
    return 1;
  }
  /* NBT Manager's DSI clients (capability `dsi`): the daemon's clients of
   * iDrive's services (Bluetooth, the speech scenario) are held by the
   * manager on its descriptor 3, under the package's policy (seam S15).
   * Without it, none (seam S17). */
  int dsi_fd = -1;
  const char* dsi = getenv(aa::kDsiFdVar);
  if (lc.has_cap("dsi") && dsi && nbt::app::parse_int_range(dsi, 3, 1023, &dsi_fd)) {
    char fd[4];
    snprintf(fd, sizeof(fd), "%d", aa::kDaemonDsiFd);
    if (!aa::add_env(&settings, aa::kDsiFdVar, fd)) return 1;
    daemon.pass_fd(aa::kDaemonDsiFd, dsi_fd);
    log_info("DSI: through the manager (daemon fd %d)", aa::kDaemonDsiFd);
  } else if (dsi && !aa::add_env(&settings, aa::kDsiFdVar, "")) {
    return 1;
  }
  /* NBT Manager's phones on USB (capability `accessory`): the manager
   * switches the phone and carries its accessory's transfers, on the
   * daemon's descriptor 8 (seam S16). Without it, no phone on USB (seam
   * S17). */
  int accessory_fd = -1;
  const char* accessory = getenv(aa::kAccessoryFdVar);
  const bool usb_granted = lc.has_cap("accessory") && accessory &&
                           nbt::app::parse_int_range(accessory, 3, 1023, &accessory_fd);
  int picture = 0, overlay = 0, bar = 0;
  const bool panel_granted = lc.panel_surfaces(&picture, &overlay, &bar);
  if (!nbt::app::projection.screen_windows) {
    log_info("wired preflight: USB=%s panel=%d,%d,%d audio=%s mixer=%s mic=%s",
             usb_granted ? "granted" : "missing", panel_granted ? picture : 0, overlay, bar,
             asound[0] ? "available" : "missing",
             getenv("NBT_AUDIO_MIXER") ? "configured" : "missing",
             mic_fd >= 0 ? "granted" : "missing");
  }
  if (usb_granted) {
    char fd[4];
    snprintf(fd, sizeof(fd), "%d", aa::kDaemonAccessoryFd);
    if (!aa::add_env(&settings, aa::kAccessoryFdVar, fd)) return 1;
    daemon.pass_fd(aa::kDaemonAccessoryFd, accessory_fd);
    log_info("USB: through the manager (daemon fd %d)", aa::kDaemonAccessoryFd);
  } else if (!wireless) {
    log_info("wired projection requires the Manager USB accessory channel");
    return 1;
  } else if (accessory && !aa::add_env(&settings, aa::kAccessoryFdVar, "")) {
    return 1;
  }
  /* NBT Manager's Wi-Fi facts, Bluetooth serial links, traffic copies and
   * copies of iDrive's favourites bar (capabilities `wifi`, `spp`, `tap`,
   * `capture`): the daemon's wireless start, its captures and its favourites
   * strip go through them (seams S18-S20, S24). Without one, that part is off
   * (seam S17). */
  const struct {
    const char *cap, *var;
    int fd;
    const char* what;
    bool enabled;
  } links[] = {{"wifi", aa::kWifiFdVar, aa::kDaemonWifiFd, "Wi-Fi", wireless},
               {"spp", aa::kSppFdVar, aa::kDaemonSppFd, "Bluetooth serial links", wireless},
               {"tap", aa::kTapFdVar, aa::kDaemonTapFd, "traffic copies", true},
               {"capture", aa::kCaptureFdVar, aa::kDaemonCaptureFd, "favourites bar",
                nbt::app::projection.screen_windows}};
  for (size_t i = 0; i < sizeof(links) / sizeof(links[0]); ++i) {
    int link_fd = -1;
    const char* given = getenv(links[i].var);
    if (links[i].enabled && lc.has_cap(links[i].cap) && given &&
        nbt::app::parse_int_range(given, 3, 1023, &link_fd)) {
      char fd[4];
      snprintf(fd, sizeof(fd), "%d", links[i].fd);
      if (!aa::add_env(&settings, links[i].var, fd)) return 1;
      daemon.pass_fd(links[i].fd, link_fd);
      log_info("%s: through the manager (daemon fd %d)", links[i].what, links[i].fd);
    } else if (given && !aa::add_env(&settings, links[i].var, "")) {
      return 1;
    }
  }
  /* NBT Manager composes the panel (capabilities `hold` and `panel`): granted
   * the daemon's own surfaces, it runs no LayerManagerControl for them (seam
   * S11). Otherwise (another application has them) nothing places them
   * (seam S17). */
  if (panel_granted && picture == static_cast<int>(aa::kPanelPicture) &&
      (nbt::app::projection.screen_windows ? overlay == static_cast<int>(aa::kPanelOverlay) &&
                                                 bar == static_cast<int>(aa::kPanelBar)
                                           : overlay == 0 && bar == 0)) {
    char panel[40], surface[8];
    snprintf(panel, sizeof(panel), "%d,%d,%d", picture, overlay, bar);
    snprintf(surface, sizeof(surface), "%d", picture);
    if (!aa::add_env(&settings, aa::kPanelVar, panel) ||
        !aa::add_env(&settings, aa::kAaSurfaceVar, surface)) {
      return 1;
    }
    log_info("panel: composed by the manager (surfaces %s)", panel);
  } else if (!nbt::app::projection.screen_windows) {
    log_info("projection requires a Manager panel grant");
    return 1;
  } else if (getenv(aa::kPanelVar) && !aa::add_env(&settings, aa::kPanelVar, "")) {
    return 1;
  }
  /* NBT Manager's touch frames while iDrive is held for Android Auto
   * (capabilities `hold` and `touch`): relayed to the daemon's own touch
   * forwarder on a loopback port it binds instead of the car's. Without them
   * no touch: the daemon never takes the car's port (seam S17). */
  aa::TouchRelay touch;
  const uint16_t touch_port = lc.has_cap("touch") && lc.has_cap("hold") && lc.touch_fd() >= 0
                                  ? aa::TouchRelay::pick_port()
                                  : 0;
  if (touch_port) {
    char port[8];
    snprintf(port, sizeof(port), "%u", static_cast<unsigned>(touch_port));
    if (!aa::add_env(&settings, aa::kTouchPortVar, port) ||
        !aa::add_env(&settings, aa::kTouchConnectVar, "0") ||
        !touch.start(lc.touch_fd(), touch_port)) {
      return 1;
    }
    log_info("touch: through the manager (loopback port %u)", static_cast<unsigned>(touch_port));
  }
  /* What the daemon logged before this start is not read. */
  aa::ListenerWatch listener;
  listener.reset();
  if (!claim_port(lc, daemon) || !daemon.start(settings.env)) return 1;
  const int rc = watch(lc, daemon, listener, settings.env);
  aa::copy_daemon_log(); /* what it did, for the log the phone app shares */
  return rc;
}

}  // namespace

int main(int argc, char** argv) {
  nbt::app::log_init("android-auto");
  Lifecycle lc;
  if (const int rc = lc.init(argc, argv)) return rc;
  /* The phone page in the language set in NBT Manager. */
  nbt::ui::set_language(nbt::ui::language_from_code(lc.language()));
  nbt::app::log_install_crash_handlers();
  const char* data_dir = lc.data_dir();
  if (!data_dir[0]) {
    log_info("no data folder (NBT_DATA_DIR)");
    return 1;
  }
  aa::Daemon daemon;
  if (!daemon.install(data_dir)) return 1;
  const int rc = lc.is_check_mode() ? run_check(lc, daemon) : run_user(lc, daemon, data_dir);
  lc.close_fds();
  return rc;
}
