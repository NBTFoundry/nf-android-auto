// SPDX-License-Identifier: MPL-2.0
#include "daemon_settings.hpp"
#include "nbt/app/projection.hpp"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "nbt/app/log.hpp"

namespace aa {

namespace {

#define AA_ENV false
#define AA_FLAG true
#define AA_SETTING(key, label, fallback, choices, kind, target, values) \
  {#key, label, fallback, choices, kind, target, values},
/* The original NBT's package choices: connection_mode() applies them. */
#define AA_CHOICES_X86(key, choices)
const SettingRow kRows[] = {
#include "settings.def"
};
#undef AA_CHOICES_X86
#undef AA_SETTING
#undef AA_FLAG
#undef AA_ENV

const unsigned kRowCount = sizeof(kRows) / sizeof(kRows[0]);

/* The position of `word` in the comma list `list`, or -1. */
int position(const char* list, const char* word) {
  const size_t len = strlen(word);
  int index = 0;
  for (const char* p = list;; ++index) {
    const char* end = strchr(p, ',');
    const size_t n = end ? static_cast<size_t>(end - p) : strlen(p);
    if (n == len && strncmp(p, word, n) == 0) return index;
    if (!end) return -1;
    p = end + 1;
  }
}

/* The item at `index` of the comma list `list`, copied to `out`. */
bool item(const char* list, int index, char* out, size_t size) {
  const char* p = list;
  for (int i = 0; i < index; ++i) {
    p = strchr(p, ',');
    if (!p) return false;
    ++p;
  }
  const char* end = strchr(p, ',');
  const size_t n = end ? static_cast<size_t>(end - p) : strlen(p);
  if (n == 0 || n >= size) return false;
  memcpy(out, p, n);
  out[n] = '\0';
  return true;
}

/* Each variable of `targets` ("A+B") with its part of `values` ("1+2"); a
 * part "-" leaves its variable unset. */
bool add_envs(DaemonSettings* out, const char* targets, const char* values) {
  char name[DaemonSettings::kEntryMax], value[DaemonSettings::kEntryMax];
  for (;;) {
    const char* nameEnd = strchr(targets, '+');
    const char* valueEnd = strchr(values, '+');
    const size_t nameLen = nameEnd ? static_cast<size_t>(nameEnd - targets) : strlen(targets);
    const size_t valueLen = valueEnd ? static_cast<size_t>(valueEnd - values) : strlen(values);
    if (!nameLen || !valueLen || nameLen >= sizeof(name) || valueLen >= sizeof(value) ||
        !nameEnd != !valueEnd) {
      return false;
    }
    memcpy(name, targets, nameLen);
    name[nameLen] = '\0';
    memcpy(value, values, valueLen);
    value[valueLen] = '\0';
    if (strcmp(value, "-") != 0 && !add_env(out, name, value)) return false;
    if (!nameEnd) return true;
    targets = nameEnd + 1;
    values = valueEnd + 1;
  }
}

}  // namespace

unsigned setting_rows(const SettingRow** rows) {
  *rows = kRows;
  return kRowCount;
}

const char* connection_mode(const char* choice) {
  using nbt::app::projection;
  // A transport this head unit has is honoured when chosen, an opt-in one
  // (the original NBT's access point) only then; one it lacks is USB.
  if (choice && !strcmp(choice, "usb")) return "usb";
  if (choice && !strcmp(choice, "wifi-direct"))
    return projection.wireless_direct != nbt::app::kWirelessAbsent ? choice : "usb";
  if (choice && !strcmp(choice, "wifi-hotspot"))
    return projection.wireless_hotspot != nbt::app::kWirelessAbsent ? choice : "usb";
  // Automatic: Wi-Fi Direct where it is a default, never an opt-in transport.
  if (projection.wireless_direct != nbt::app::kWirelessDefault) return "usb";
  const char* count = getenv("NBT_WIFI_PHONE_COUNT");
  // An old manager or unreadable metadata keeps the historical Wi-Fi default.
  return count && !strcmp(count, "0") ? "usb" : "wifi-direct";
}

bool daemon_settings(const nbt::app::Settings& chosen, DaemonSettings* out) {
  memset(out, 0, sizeof(*out));
  for (unsigned r = 0; r < kRowCount; ++r) {
    const SettingRow& row = kRows[r];
    const char* value = chosen.get(row.key);
    if (!strcmp(row.key, "connection")) value = connection_mode(value);
    int index = value ? position(row.choices, value) : -1;
    if (index < 0) index = position(row.choices, row.fallback);
    char given[DaemonSettings::kEntryMax];
    if (index < 0 || !item(row.values, index, given, sizeof(given))) return false;
    if (row.flag) {
      if (out->flag_count >= DaemonSettings::kFlagsMax || strchr(row.target, '/')) return false;
      out->flags[out->flag_count].name = row.target;
      out->flags[out->flag_count].present = strcmp(given, "1") == 0;
      ++out->flag_count;
    } else if (!add_envs(out, row.target, given)) {
      return false;
    }
  }
  return true;
}

bool add_env(DaemonSettings* settings, const char* name, const char* value) {
  if (settings->env_count >= DaemonSettings::kEnvMax) return false;
  char* entry = settings->env_text[settings->env_count];
  const int n = snprintf(entry, DaemonSettings::kEntryMax, "%s=%s", name, value);
  if (n < 0 || n >= DaemonSettings::kEntryMax) return false;
  settings->env[settings->env_count++] = entry;
  settings->env[settings->env_count] = NULL;
  return true;
}

bool apply_flags(const DaemonSettings& settings, const char* dir) {
  bool ok = true;
  for (unsigned i = 0; i < settings.flag_count; ++i) {
    char path[512];
    const DaemonSettings::Flag& flag = settings.flags[i];
    if (snprintf(path, sizeof(path), "%s/%s", dir, flag.name) >= static_cast<int>(sizeof(path))) {
      ok = false;
      continue;
    }
    struct stat st;
    const bool exists = lstat(path, &st) == 0;
    if (exists && !S_ISREG(st.st_mode)) { /* a link or a folder: not a flag this adapter made */
      nbt::app::log_info("flag %s: not a regular file", flag.name);
      ok = false;
    } else if (flag.present) {
      if (!exists) { /* QNX 6.5 has no O_NOFOLLOW: a new flag is created exclusively */
        const int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd >= 0) {
          close(fd);
        } else {
          nbt::app::log_info("flag %s: cannot create (errno %d)", flag.name, errno);
          ok = false;
        }
      }
    } else if (unlink(path) != 0 && errno != ENOENT) {
      nbt::app::log_info("flag %s: cannot remove (errno %d)", flag.name, errno);
      ok = false;
    }
  }
  return ok;
}

}  // namespace aa
