// SPDX-License-Identifier: MPL-2.0
// Unit tests: the settings table as the daemon receives it, the status and
// state records, the daemon log's copy, bridge 1.6's words and hold rules,
// the watch for a taken Android Auto port.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "daemon_bridge.hpp"
#include "daemon_log.hpp"
#include "daemon_settings.hpp"
#include "daemon_status.hpp"
#include "listener_watch.hpp"
#include "phone_page.hpp"
#include "nbt/app/projection.hpp"
#include "nbt/app/settings.hpp"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                                   \
    }                                                                 \
  } while (0)

bool has_env(const aa::DaemonSettings& s, const char* entry) {
  for (unsigned i = 0; i < s.env_count; ++i) {
    if (strcmp(s.env[i], entry) == 0) return true;
  }
  return false;
}

bool has_var(const aa::DaemonSettings& s, const char* name) {
  const size_t n = strlen(name);
  for (unsigned i = 0; i < s.env_count; ++i) {
    if (strncmp(s.env[i], name, n) == 0 && s.env[i][n] == '=') return true;
  }
  return false;
}

int flag(const aa::DaemonSettings& s, const char* name) {
  for (unsigned i = 0; i < s.flag_count; ++i) {
    if (strcmp(s.flags[i].name, name) == 0) return s.flags[i].present ? 1 : 0;
  }
  return -1;
}

/* NBT_TEST_ORIGINAL_NBT (make's adapter-test-nbt): as on the original NBT. */
const bool kEvo = nbt::app::projection.wireless;

void test_defaults() {
  nbt::app::Settings none;
  aa::DaemonSettings s;
  CHECK(aa::daemon_settings(none, &s));
  CHECK(has_env(s, "NBT_AUDIO_MODE=bt"));
  CHECK(has_env(s, "NBT_ALT_WIFI=DIRECT"));
  CHECK(has_env(s, kEvo ? "NBT_USB=0" : "NBT_USB=1")); /* the original NBT: USB */
  CHECK(!has_var(s, "NBT_VEHICLE"));                   /* auto: the daemon reads carplay.ini */
  CHECK(flag(s, "show-drivemode") == 0);
  CHECK(flag(s, "favourite-bar.disabled") == 0); /* bar on */
  CHECK(s.env[s.env_count] == NULL);
}

void test_choices() {
  nbt::app::Settings chosen;
  CHECK(chosen.set("audio", "native"));
  CHECK(chosen.set("connection", "wifi-hotspot"));
  CHECK(chosen.set("vehicle", "toyota"));
  CHECK(chosen.set("turn_timing", "time"));
  CHECK(chosen.set("drive_mode", "on"));
  CHECK(chosen.set("favourites", "off"));
  aa::DaemonSettings s;
  CHECK(aa::daemon_settings(chosen, &s));
  CHECK(has_env(s, "NBT_AUDIO_MODE=browser"));
  CHECK(has_env(s, "NBT_ALT_WIFI=CARPLAY"));
  CHECK(has_env(s, "NBT_VEHICLE=toyota"));
  CHECK(has_env(s, "NBT_KOMBI_NAV_APPROACH=time"));
  CHECK(has_env(s, "NBT_USB=0"));
  CHECK(flag(s, "show-drivemode") == 1);
  CHECK(flag(s, "favourite-bar.disabled") == 1);
}

/* Connection: one way at a time, both daemon variables set (USB keeps the
 * Wi-Fi Direct group, as the two settings it replaces did by default). */
void test_connection() {
  nbt::app::Settings chosen;
  aa::DaemonSettings s;
  CHECK(chosen.set("connection", "usb"));
  CHECK(aa::daemon_settings(chosen, &s));
  CHECK(has_env(s, "NBT_USB=1") && has_env(s, "NBT_ALT_WIFI=DIRECT"));
  CHECK(chosen.set("connection", "wifi-direct"));
  CHECK(aa::daemon_settings(chosen, &s));
  CHECK(has_env(s, "NBT_USB=0") && has_env(s, "NBT_ALT_WIFI=DIRECT"));
  CHECK(chosen.set("connection", "bogus")); /* not a choice: the default */
  CHECK(aa::daemon_settings(chosen, &s));
  CHECK(has_env(s, "NBT_USB=0") && has_env(s, "NBT_ALT_WIFI=DIRECT"));
  CHECK(setenv("NBT_WIFI_PHONE_COUNT", "0", 1) == 0);
  CHECK(chosen.set("connection", "auto"));
  CHECK(aa::daemon_settings(chosen, &s));
  CHECK(has_env(s, "NBT_USB=1"));
  CHECK(strcmp(aa::connection_text("auto"), "USB") == 0);
  CHECK(chosen.set("connection", "wifi-direct"));
  CHECK(aa::daemon_settings(chosen, &s));
  CHECK(has_env(s, "NBT_USB=0"));
  CHECK(chosen.set("connection", "auto"));
  CHECK(setenv("NBT_WIFI_PHONE_COUNT", "2", 1) == 0);
  CHECK(aa::daemon_settings(chosen, &s));
  CHECK(has_env(s, "NBT_USB=0"));
  CHECK(chosen.set("connection", "usb"));
  CHECK(aa::daemon_settings(chosen, &s));
  CHECK(has_env(s, "NBT_USB=1"));
  CHECK(chosen.set("connection", "auto"));
  CHECK(setenv("NBT_WIFI_PHONE_COUNT", "invalid", 1) == 0);
  CHECK(aa::daemon_settings(chosen, &s));
  CHECK(has_env(s, "NBT_USB=0"));
  CHECK(unsetenv("NBT_WIFI_PHONE_COUNT") == 0);
  CHECK(strcmp(aa::connection_text("usb"), "USB") == 0);
  CHECK(strcmp(aa::connection_text("wifi-hotspot"), "Wi-Fi hotspot (CarPlay)") == 0);
  CHECK(strcmp(aa::connection_text(NULL), "Wi-Fi Direct") == 0);
}

/* The original NBT: no Wi-Fi Direct, its access point only when chosen. */
void test_connection_original_nbt() {
  nbt::app::Settings chosen;
  aa::DaemonSettings s;
  const char* const usb[] = {"auto", "wifi-direct", "usb", "bogus"};
  for (int count = 0; count < 3; ++count) { /* no pairings, two, an old manager */
    if (count < 2)
      CHECK(setenv("NBT_WIFI_PHONE_COUNT", count ? "2" : "0", 1) == 0);
    else
      CHECK(unsetenv("NBT_WIFI_PHONE_COUNT") == 0);
    for (size_t i = 0; i < sizeof(usb) / sizeof(usb[0]); ++i) {
      CHECK(strcmp(aa::connection_mode(usb[i]), "usb") == 0);
      CHECK(chosen.set("connection", usb[i]));
      CHECK(aa::daemon_settings(chosen, &s));
      CHECK(has_env(s, "NBT_USB=1") && has_env(s, "NBT_ALT_WIFI=DIRECT"));
    }
    CHECK(strcmp(aa::connection_mode(NULL), "usb") == 0);
    CHECK(strcmp(aa::connection_mode("wifi-hotspot"), "wifi-hotspot") == 0);
    CHECK(chosen.set("connection", "wifi-hotspot"));
    CHECK(aa::daemon_settings(chosen, &s));
    CHECK(has_env(s, "NBT_USB=0") && has_env(s, "NBT_ALT_WIFI=CARPLAY"));
  }
  CHECK(strcmp(aa::connection_text("auto"), "USB") == 0);
  CHECK(strcmp(aa::connection_text("wifi-direct"), "USB") == 0);
  CHECK(strcmp(aa::connection_text("wifi-hotspot"), "Car Wi-Fi (test)") == 0);
  nbt::ui::set_language(nbt::ui::kGerman);
  CHECK(strcmp(aa::connection_text("wifi-hotspot"), "Fahrzeug-WLAN (Test)") == 0);
  nbt::ui::set_language(nbt::ui::kEnglish);
}

/* Every choice of every row gives the daemon something. */
void test_every_choice() {
  const aa::SettingRow* rows = NULL;
  const unsigned count = aa::setting_rows(&rows);
  CHECK(count >= 1 && count <= 12);
  for (unsigned r = 0; r < count; ++r) {
    char choices[128];
    snprintf(choices, sizeof(choices), "%s", rows[r].choices);
    for (char* choice = strtok(choices, ","); choice; choice = strtok(NULL, ",")) {
      nbt::app::Settings chosen;
      CHECK(chosen.set(rows[r].key, choice));
      aa::DaemonSettings s;
      CHECK(aa::daemon_settings(chosen, &s));
      CHECK(rows[r].flag ? flag(s, rows[r].target) >= 0 : true);
    }
  }
}

void test_flags_on_disk() {
  char dir[] = "/tmp/nf-aa-flags-XXXXXX";
  CHECK(mkdtemp(dir) != NULL);
  nbt::app::Settings chosen;
  CHECK(chosen.set("drive_mode", "on"));
  aa::DaemonSettings s;
  CHECK(aa::daemon_settings(chosen, &s));
  CHECK(aa::apply_flags(s, dir));
  char path[128];
  snprintf(path, sizeof(path), "%s/show-drivemode", dir);
  CHECK(access(path, F_OK) == 0);
  CHECK(chosen.set("drive_mode", "off"));
  CHECK(aa::daemon_settings(chosen, &s));
  CHECK(aa::apply_flags(s, dir));
  CHECK(access(path, F_OK) != 0);
  CHECK(rmdir(dir) == 0);
}

void test_status() {
  CHECK(strcmp(aa::status_label("waiting-phone|1|0|1|-"), "Waiting for phone") == 0);
  CHECK(strcmp(aa::status_label("waiting-phone|0|1|0|-"), "Waiting for phone") == 0);
  CHECK(strcmp(aa::status_label("waiting-phone|0|0|1|-"), "No Wi-Fi: USB only") == 0);
  CHECK(strcmp(aa::status_label("waiting-phone|0|0|0|-"), "No Wi-Fi or USB") == 0);
  CHECK(strcmp(aa::status_label("connecting|1|0|1|-"), "Connecting") == 0);
  CHECK(strcmp(aa::status_label("connected|1|0|1|wifi"), "Connected (Wi-Fi)") == 0);
  CHECK(strcmp(aa::status_label("connected|1|0|1|usb"), "Connected (USB)") == 0);
  CHECK(strcmp(aa::status_label("connected|1|0|1|-"), "Connected") == 0);
  CHECK(aa::status_label("dreaming|1|0|1|-") == NULL); /* a newer daemon's state */
  CHECK(aa::status_label("connected|1|0") == NULL);    /* torn record */
  CHECK(aa::status_label("") == NULL);
  const char* const longest[] = {"waiting-phone|0|0|1|-", "connected|1|0|1|wifi"};
  for (size_t i = 0; i < sizeof(longest) / sizeof(longest[0]); ++i) {
    CHECK(strlen(aa::status_label(longest[i])) <= 24);
  }
  /* Every status text's English is the car's status line: 1 to 24 printable
   * ASCII characters (src/text/en.txt). The phone page translates them. */
  for (int id = aa::T_STARTING; id <= aa::T_CONNECT_BT; ++id) {
    const char* label = aa::english(static_cast<aa::TextId>(id));
    CHECK(label != NULL && label[0] && strlen(label) <= 24);
    for (const char* p = label; p && *p; ++p) CHECK(*p >= 0x20 && *p < 0x7f);
  }
  CHECK(aa::english(aa::kTextCount) == NULL);
  nbt::ui::set_language(nbt::ui::kGerman);
  CHECK(strcmp(aa::status_label("connected|1|0|1|wifi"), "Connected (Wi-Fi)") == 0);
  CHECK(strcmp(aa::tr(aa::status_of("connected|1|0|1|wifi")), "Verbunden (WLAN)") == 0);
  CHECK(strcmp(aa::connection_text("usb"), "USB") == 0);
  CHECK(strcmp(aa::connection_text("wifi-hotspot"),
               kEvo ? "WLAN-Hotspot (CarPlay)" : "Fahrzeug-WLAN (Test)") == 0);
  nbt::ui::set_language(nbt::ui::kEnglish);
  const struct {
    const char* record;
    const char* hint;
    const char* want_label;
    const char* want_detail;
  } hint_cases[] = {
      {"waiting-phone|1|0|1|-", "wfd|coding", "Check Wi-Fi coding",
       "Car refused Android Auto link (check coding)"},
      {"waiting-phone|0|1|0|-", "wfd|nojoin", "Re-pair phone (Wi-Fi)",
       "Phone did not join car Wi-Fi: forget and re-pair"},
      {"waiting-phone|0|1|0|-", "wfd|bt", "Re-pair phone (BT)",
       "Bluetooth connected, no AA link: forget and re-pair"},
      {"waiting-phone|0|0|1|-", "-|nowifi", "No Wi-Fi: USB only",
       "No car Wi-Fi available: connect over USB"},
      {"waiting-phone|0|0|0|-", "-|nowifi", "No Wi-Fi or USB",
       "No car Wi-Fi available: connect over USB"},
      {"waiting-phone|0|1|0|-", "wfd|nossid", "No Wi-Fi group name",
       "Wi-Fi Direct has no group name"},
      {"waiting-phone|0|1|0|-", "wfd|nophone", "Connect phone (BT)",
       "Connect your phone to the car over Bluetooth"},
      {"waiting-phone|0|1|0|-", "wfd|-", "Waiting for phone", NULL},
      {"waiting-phone|0|1|0|-", "wfd|future", "Waiting for phone", NULL},
      {"waiting-phone|0|1|0|-", "torn", "Waiting for phone", NULL},
      {"waiting-phone|0|1|0|-", NULL, "Waiting for phone", NULL},
      {"connecting|0|1|0|-", "wfd|nojoin", "Re-pair phone (Wi-Fi)",
       "Phone did not join car Wi-Fi: forget and re-pair"},
      {"connecting|0|1|0|-", "wfd|bt", "Connecting", NULL},
      {"connected|0|1|0|wifi", "wfd|bt", "Connected (Wi-Fi)", NULL},
  };
  for (size_t i = 0; i < sizeof(hint_cases) / sizeof(hint_cases[0]); ++i) {
    const char* label = aa::status_label(hint_cases[i].record, hint_cases[i].hint);
    CHECK(label != NULL && strcmp(label, hint_cases[i].want_label) == 0);
    CHECK(strlen(label) <= 24);
    const char* detail = aa::hint_detail(hint_cases[i].record, hint_cases[i].hint);
    if (hint_cases[i].want_detail) {
      CHECK(detail != NULL && strcmp(detail, hint_cases[i].want_detail) == 0);
      CHECK(strlen(detail) <= 120);
    } else {
      CHECK(detail == NULL);
    }
  }

  aa::DaemonState st;
  CHECK(aa::parse_state("connected        4242 1 0 0\n", &st));
  CHECK(strcmp(st.state, "connected") == 0 && st.pid == 4242 && st.overlay == 1);
  CHECK(st.preview == 0);
  CHECK(aa::parse_state("connected        4242 1 1 0\n", &st) && st.preview == 1);
  CHECK(!aa::parse_state("idle 0 0", &st));
  CHECK(!aa::parse_state("idle", &st));
}

/* copy_log_ends of `text` (as a file), into a string. */
bool copied(const char* text, size_t head, size_t tail, char* out, size_t size) {
  char path[] = "/tmp/nf-aa-log-XXXXXX";
  const int fd = mkstemp(path);
  if (fd < 0) return false;
  const bool wrote = write(fd, text, strlen(text)) == static_cast<ssize_t>(strlen(text));
  close(fd);
  FILE* mem = fmemopen(out, size, "w");
  const bool ok = wrote && mem && aa::copy_log_ends(path, mem, head, tail);
  if (mem) fclose(mem);
  unlink(path);
  return ok;
}

void test_log_copy() {
  char out[512];
  CHECK(copied("one\ntwo\n", 64, 64, out, sizeof(out)));
  CHECK(strstr(out, "(8 bytes) ----\none\ntwo\n---- end of ") != NULL);
  /* Cut on line ends: the head keeps whole lines, the tail starts on one. */
  CHECK(copied("aaaa\nbbbb\ncccc\ndddd\neeee\n", 7, 8, out, sizeof(out)));
  CHECK(
      strstr(
          out,
          "(25 bytes): the first 7 and the last 8 ----\naaaa\n---- ... ----\neeee\n---- end of ") !=
      NULL);
  CHECK(strstr(out, "bbbb") == NULL && strstr(out, "dddd") == NULL);
  /* No newline at the end: the end marker still starts a line. */
  CHECK(copied("last words", 64, 64, out, sizeof(out)));
  CHECK(strstr(out, "last words\n---- end of ") != NULL);
  FILE* devnull = fopen("/dev/null", "w");
  CHECK(!aa::copy_log_ends("/nonexistent/nbt-aad.log", devnull));
  CHECK(!aa::copy_log_sound("/nonexistent/nbt-aad.log", devnull));
  if (devnull) fclose(devnull);

  /* The sound and volume lines from anywhere in a long log, the newest kept. */
  char path[] = "/tmp/nf-aa-sound-XXXXXX";
  const int fd = mkstemp(path);
  CHECK(fd >= 0);
  FILE* log = fdopen(fd, "w");
  CHECK(log != NULL);
  fprintf(log, "[Main] audio mode: browser\n[Browser] connection 0x1d0, release after 10 s\n");
  for (int i = 0; i < 4000; ++i) {
    fprintf(log, "[Media] track %d\n[Knob] ROTARY delta=1\n", i);
    if (i % 4 == 0) fprintf(log, "[Knob] VOLUME level %d/100 min 25 (AudioMaster)\n", i);
    if (i % 100 == 0) fprintf(log, "[Browser] gaps media/guidance/system: short %d/0/0\n", i);
  }
  fprintf(log, "[AudioRoute]   | releaseFocus(0x1a,0x1)\n[GPS] fix\n");
  fclose(log);
  static char sound[16 * 1024];
  FILE* mem = fmemopen(sound, sizeof(sound), "w");
  CHECK(mem && aa::copy_log_sound(path, mem));
  if (mem) fclose(mem);
  unlink(path);
  CHECK(
      strstr(sound,
             "[Knob] VOLUME level 3996/100 min 25 (AudioMaster)\n[AudioRoute]   | releaseFocus") !=
      NULL);
  CHECK(strstr(sound, "---- its last sound counts ----\n") != NULL &&
        strstr(sound, "short 3900/0/0\n---- end of sound and volume ----\n") != NULL);
  CHECK(strstr(sound, "[Media]") == NULL && strstr(sound, "ROTARY") == NULL &&
        strstr(sound, "[GPS]") == NULL);
  CHECK(strstr(sound, "VOLUME level 0/100") == NULL);  // the oldest made room
  CHECK(strlen(sound) < aa::kLogSoundBytes + aa::kLogCountBytes + 256);
}

void test_add_env() {
  nbt::app::Settings none;
  aa::DaemonSettings s;
  CHECK(aa::daemon_settings(none, &s));
  const unsigned before = s.env_count;
  CHECK(aa::add_env(&s, "NBT_KEEP_PF", "1"));
  CHECK(has_env(s, "NBT_KEEP_PF=1") && s.env_count == before + 1 && s.env[s.env_count] == NULL);
  while (s.env_count < aa::DaemonSettings::kEnvMax) CHECK(aa::add_env(&s, "X", "1"));
  CHECK(!aa::add_env(&s, "Y", "1"));
}

bool word_is(aa::DaemonBridge& b, unsigned field, const char* value, uint64_t now,
             const char* want) {
  const char* got = b.word_for(field, value, now);
  if (strcmp(got, want) != 0) fprintf(stderr, "  %s: \"%s\", wanted \"%s\"\n", value, got, want);
  return strcmp(got, want) == 0;
}

/* The words NBT-AAD's plugin sent for the same values. */
void test_bridge_words() {
  char dir[] = "/tmp/nf-aa-shmem-XXXXXX";
  CHECK(mkdtemp(dir) != NULL);
  setenv("NF_AA_SHMEM_DIR", dir, 1);
  aa::DaemonBridge b;
  typedef aa::DaemonBridge B;
  CHECK(strcmp(B::car_name(B::kGear), "driving.gear") == 0 && B::car_name(B::kFields)[0] == 0);
  CHECK(word_is(b, B::kGear, "{\"gear\":2}", 0, "gear 2"));
  CHECK(word_is(b, B::kGear, "{\"gear\":2}", 0, "")); /* no change */
  CHECK(b.car_view());                                /* reverse */
  char path[128], text[32] = "";
  snprintf(path, sizeof(path), "%s/nbt-aad-gear", dir);
  FILE* f = fopen(path, "r");
  CHECK(f && fgets(text, sizeof(text), f) && strcmp(text, "gear 2\n") == 0);
  if (f) fclose(f);
  CHECK(word_is(b, B::kGear, "{\"gear\":1}", 0, "gear 1"));
  CHECK(!b.car_view());
  CHECK(word_is(b, B::kPdc, "1", 0, "pdc 1") && b.car_view());
  CHECK(word_is(b, B::kPdc, "0", 0, "pdc 0") && !b.car_view());
  CHECK(word_is(b, B::kDayNight, "{\"dayNightChangeOver\":2}", 0, "daynight 2"));
  /* Driving mode: the first value is the baseline (-1); then the value before. */
  CHECK(word_is(b, B::kMode, "{\"mode\":3}", 1000, "drivemode 0 3 -1"));
  CHECK(word_is(b, B::kMode, "{\"mode\":4}", 2000, "drivemode 0 4 3"));
  aa::DaemonState st;
  CHECK(aa::parse_state("connected 1 1 0 0\n", &st));
  CHECK(b.driver_input(st, 2000 + 4999) && !b.driver_input(st, 2000 + 5000));
  /* A first mode long after the start is a change (-2). */
  CHECK(word_is(b, B::kMode35up, "{\"mode\":9}", 8000, "drivemode 1 9 -2"));
  /* DSC: not the first value, not to or from 15. */
  CHECK(word_is(b, B::kDsc, "{\"DSCActive\":0}", 0, ""));
  CHECK(word_is(b, B::kDsc, "{\"DSCActive\":2}", 0, "dsc 2 0"));
  CHECK(word_is(b, B::kDsc, "15", 0, ""));
  CHECK(word_is(b, B::kDsc, "2", 0, ""));
  /* Camera views and back. */
  CHECK(word_is(b, B::kContext, "{\"graphicalContext\":{\"visibleContext\":13}}", 0, ""));
  CHECK(
      word_is(b, B::kContext, "{\"graphicalContext\":{\"visibleContext\":692}}", 0, "camera 692"));
  CHECK(b.car_view());
  CHECK(word_is(b, B::kContext, "{\"graphicalContext\":{\"visibleContext\":1023}}", 0,
                "camera 1023"));
  CHECK(word_is(b, B::kContext, "{\"graphicalContext\":{\"visibleContext\":13}}", 0, "camera 0"));
  CHECK(
      word_is(b, B::kContext, "{\"graphicalContext\":{\"visibleContext\":835}}", 0, "camera 835"));
  CHECK(b.car_view());
  CHECK(word_is(b, B::kContext, "{\"graphicalContext\":{\"visibleContext\":13}}", 0, "camera 0"));
  CHECK(!b.car_view());
  /* Calls give no word. */
  CHECK(word_is(b, B::kCall1, "{\"callStatus\":{\"id\":1,\"state\":0}}", 0, "") &&
        !b.call_active());
  CHECK(word_is(b, B::kCall1, "{\"callStatus\":{\"id\":1,\"state\":3}}", 0, "") && b.call_active());
  /* iDrive's route guidance (seam S22), kept for a daemon that starts later. */
  CHECK(word_is(b, B::kGuidance, "{\"guidanceStatus\":1}", 0, "route 1"));
  CHECK(word_is(b, B::kGuidance, "{\"guidanceStatus\":1}", 0, ""));
  CHECK(word_is(b, B::kGuidance, "{\"guidanceStatus\":0}", 0, "route 0"));
  CHECK(word_is(b, B::kGuidance, "{}", 0, ""));
  char route[96];
  snprintf(route, sizeof(route), "%s/nbt-aad-route", dir);
  FILE* rf = fopen(route, "r");
  char saved[16] = "";
  CHECK(rf && fgets(saved, sizeof(saved), rf) && strcmp(saved, "route 0\n") == 0);
  if (rf) fclose(rf);
  unlink(route);
  unlink(path);
  snprintf(path, sizeof(path), "%s/nbt-aad-pdc", dir);
  unlink(path);
  snprintf(path, sizeof(path), "%s/nbt-aad-daynight", dir);
  unlink(path);
  CHECK(rmdir(dir) == 0);
  unsetenv("NF_AA_SHMEM_DIR");
}

/* What the manager's `aside` becomes, as the plugin decided. */
void test_aside_rules() {
  aa::DaemonBridge b;
  typedef aa::DaemonBridge B;
  aa::DaemonState shown, back, key, knob, hidden;
  CHECK(aa::parse_state("connected 1 1 0 0\n", &shown));
  CHECK(aa::parse_state("connected 1 2 0 0\n", &back));
  CHECK(aa::parse_state("connected 1 3 0 0\n", &key));
  CHECK(aa::parse_state("connected 1 5 0 0\n", &knob));
  CHECK(aa::parse_state("connected 1 0 0 0\n", &hidden));
  CHECK(b.aside_action(&shown, 0) == 'h'); /* the car opened a screen of its own */
  CHECK(b.aside_action(&key, 0) == 'k');   /* a key went to Android Auto */
  CHECK(b.aside_action(&knob, 0) == 'k');
  CHECK(b.aside_action(&back, 0) == '-'); /* BACK held: the daemon may minimize */
  CHECK(b.aside_action(&hidden, 0) == '-');
  CHECK(b.aside_action(NULL, 0) == '-');
  setenv("NF_AA_SHMEM_DIR", "/nonexistent", 1); /* the start files are not written */
  b.word_for(B::kGear, "2", 0);
  CHECK(b.aside_action(&shown, 0) == '-'); /* reverse: the daemon's */
  b.word_for(B::kGear, "1", 0);
  b.word_for(B::kCall0, "{\"callStatus\":{\"id\":0,\"state\":1}}", 0);
  CHECK(b.aside_action(&shown, 0) == 'c');
  /* iDrive's call screen is held off three times per call, then left. */
  CHECK(b.call_take_back() && b.call_take_back() && b.call_take_back());
  CHECK(!b.call_take_back());
  b.word_for(B::kCall1, "{\"callStatus\":{\"id\":1,\"state\":0}}", 0); /* the other line */
  CHECK(!b.call_take_back());
  b.word_for(B::kCall0, "{\"callStatus\":{\"id\":0,\"state\":0}}", 0);
  b.word_for(B::kCall0, "{\"callStatus\":{\"id\":0,\"state\":1}}", 0); /* the next call */
  CHECK(b.call_take_back());
  b.word_for(B::kCall0, "{\"callStatus\":{\"id\":0,\"state\":0}}", 0);
  b.word_for(B::kDsc, "0", 100000);
  b.word_for(B::kDsc, "2", 100000); /* the driver pressed DSC */
  CHECK(b.aside_action(&shown, 100000 + 1000) == 'k');
  CHECK(b.aside_action(&shown, 100000 + 6000) == 'h');
  unsetenv("NF_AA_SHMEM_DIR");
}

void append(const char* path, const char* text, const char* mode = "a") {
  FILE* f = fopen(path, mode);
  CHECK(f != NULL);
  if (!f) return;
  fputs(text, f);
  fclose(f);
}

void test_listener_watch() {
  const char kTaken[] =
      "[TcpServer] could not bind 172.16.222.1:5277 (Address already in use) nor wfd0; listening "
      "on all interfaces";
  CHECK(aa::listener_taken_line(kTaken));
  CHECK(!aa::listener_taken_line(
      "[TcpServer] could not bind 172.16.222.1:5277 (Can't assign requested address) nor wfd0; "
      "listening on all interfaces"));
  CHECK(
      !aa::listener_taken_line("[TcpServer] listening on 172.16.222.1:5277 (NBT_ALT_WIFI=DIRECT)"));

  char dir[] = "/tmp/nf-aa-listener-XXXXXX";
  CHECK(mkdtemp(dir) != NULL);
  setenv("NF_AA_SHMEM_DIR", dir, 1);
  char path[256];
  snprintf(path, sizeof(path), "%s/nbt-aad.log", dir);
  char line[256];
  snprintf(line, sizeof(line), "%s\n", kTaken);

  aa::ListenerWatch w;
  w.reset(); /* no log yet */
  CHECK(!w.poll(1000));
  append(path, "[Main] started\n", "w");
  CHECK(!w.poll(2000));
  append(path, "[TcpServer] could not bind 172.16.222.1:5277 (Address ");
  CHECK(!w.poll(3000)); /* half a line */
  append(path, "already in use) nor wfd0; listening on all interfaces\n");
  CHECK(!w.poll(3500)); /* at most once a second */
  CHECK(w.poll(4000));
  CHECK(w.poll(4001)); /* until reset */

  /* A start: what the last daemon logged is not read again. */
  w.reset();
  CHECK(!w.poll(5000));
  append(path, "[Main] more\n");
  CHECK(!w.poll(6000));
  /* The next daemon's fresh log (shorter than before), then the line. */
  append(path, "[Main] started\n", "w");
  CHECK(!w.poll(7000));
  append(path, line);
  CHECK(w.poll(8000));

  /* A line too long for the watch is not the one, the next is. */
  w.reset();
  append(path, "", "w");
  CHECK(!w.poll(9000));
  char longline[2048];
  memset(longline, 'x', sizeof(longline));
  memcpy(longline + 1024, kTaken, strlen(kTaken));
  longline[sizeof(longline) - 2] = '\n';
  longline[sizeof(longline) - 1] = '\0';
  append(path, longline);
  CHECK(!w.poll(10000));
  append(path, line);
  CHECK(w.poll(11000));

  unlink(path);
  rmdir(dir);
  unsetenv("NF_AA_SHMEM_DIR");
}

}  // namespace

int main() {
  test_defaults();
  test_choices();
  if (kEvo) {
    test_connection();
  } else {
    test_connection_original_nbt();
  }
  test_every_choice();
  test_flags_on_disk();
  test_status();
  test_log_copy();
  test_add_env();
  test_bridge_words();
  test_aside_rules();
  test_listener_watch();
  if (g_failures) {
    fprintf(stderr, "%d adapter checks failed\n", g_failures);
    return 1;
  }
  printf("adapter unit tests passed (%s)\n", kEvo ? "NBT Evo" : "original NBT");
  return 0;
}
