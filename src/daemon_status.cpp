// SPDX-License-Identifier: MPL-2.0
#include "daemon_status.hpp"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "nbt/ui/text.hpp"
#include "protocol.hpp"

namespace aa {

namespace {

/* A small record written in place: read once, bounded. */
bool read_record(const char* name, char* out, size_t size) {
  char path[256];
  if (snprintf(path, sizeof(path), "%s/%s", shmem_dir(), name) >= static_cast<int>(sizeof(path))) {
    return false;
  }
  const int fd = open(path, O_RDONLY);
  if (fd < 0) return false;
  struct stat st;
  const ssize_t n = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) ? read(fd, out, size - 1) : -1;
  close(fd);
  if (n <= 0) return false;
  out[n] = '\0';
  out[strcspn(out, "\r\n")] = '\0';
  return true;
}

/* Field `index` of a '|'-separated record, copied to `out`. */
bool field(const char* record, int index, char* out, size_t size) {
  const char* p = record;
  for (int i = 0; i < index; ++i) {
    p = strchr(p, '|');
    if (!p) return false;
    ++p;
  }
  const size_t n = strcspn(p, "|");
  if (n >= size) return false;
  memcpy(out, p, n);
  out[n] = '\0';
  return true;
}

const char* parse_hint(const char* hint_record, char* out, size_t size) {
  if (!hint_record || !field(hint_record, 1, out, size) || !out[0]) return NULL;
  return out;
}

TextId waiting_hint_status(const char* hint, const char* usb) {
  if (!hint) return kTextCount;
  if (strcmp(hint, kHintCoding) == 0) return T_CHECK_CODING;
  if (strcmp(hint, kHintNoJoin) == 0) return T_REPAIR_WIFI;
  if (strcmp(hint, kHintBt) == 0) return T_REPAIR_BT;
  if (strcmp(hint, kHintNoWifi) == 0) {
    return strcmp(usb, "1") == 0 ? T_NO_WIFI_USB_ONLY : T_NO_WIFI_OR_USB;
  }
  if (strcmp(hint, kHintNoSsid) == 0) return T_NO_GROUP_NAME;
  if (strcmp(hint, kHintNoPhone) == 0) return T_CONNECT_BT;
  return kTextCount;
}

bool parse_status_fields(const char* record, char* state, size_t state_size, char* carplay,
                         size_t carplay_size, char* wfd, size_t wfd_size, char* usb,
                         size_t usb_size, char* transport, size_t transport_size) {
  return record && field(record, 0, state, state_size) && field(record, 1, carplay, carplay_size) &&
         field(record, 2, wfd, wfd_size) && field(record, 3, usb, usb_size) &&
         field(record, 4, transport, transport_size);
}

}  // namespace

const char* shmem_dir() {
#ifdef __QNXNTO__
  return "/dev/shmem";
#else
  const char* dir = getenv("NF_AA_SHMEM_DIR");
  return dir && dir[0] ? dir : "/dev/shm";
#endif
}

bool parse_state(const char* text, DaemonState* out) {
  int pid = 0, overlay = 0, preview = 0;
  char state[sizeof(out->state)];
  const int fields = sscanf(text, "%23s %d %d %d", state, &pid, &overlay, &preview);
  if (fields < 3 || pid <= 0) return false;
  memcpy(out->state, state, sizeof(state));
  out->pid = static_cast<pid_t>(pid);
  out->overlay = overlay;
  out->preview = fields == 4 && preview == 1 ? 1 : 0; /* an older daemon writes three */
  return true;
}

bool read_state(DaemonState* out) {
  char text[64];
  return read_record(kStateFile, text, sizeof(text)) && parse_state(text, out);
}

const char* english(TextId id) {
  return id < kTextCount ? nbt::ui::text_in(kTexts, id, nbt::ui::kEnglish) : NULL;
}

TextId status_of(const char* record, const char* hint_record) {
  char state[24], carplay[4], wfd[4], usb[4], transport[12], hint_buf[24];
  if (!parse_status_fields(record, state, sizeof(state), carplay, sizeof(carplay), wfd, sizeof(wfd),
                           usb, sizeof(usb), transport, sizeof(transport))) {
    return kTextCount;
  }
  if (strcmp(state, kStateConnected) == 0) {
    if (strcmp(transport, kTransportWifi) == 0) return T_CONNECTED_WIFI;
    if (strcmp(transport, kTransportUsb) == 0) return T_CONNECTED_USB;
    return T_CONNECTED;
  }
  const char* hint = parse_hint(hint_record, hint_buf, sizeof(hint_buf));
  if (strcmp(state, kStateConnecting) == 0) {
    return hint && strcmp(hint, kHintNoJoin) == 0 ? T_REPAIR_WIFI : T_CONNECTING;
  }
  if (strcmp(state, kStateWaiting) == 0) {
    const TextId hinted = waiting_hint_status(hint, usb);
    if (hinted < kTextCount) return hinted;
    /* No CarPlay hotspot and no Wi-Fi Direct group: no phone can join. */
    if (strcmp(carplay, "1") != 0 && strcmp(wfd, "1") != 0) {
      return strcmp(usb, "1") == 0 ? T_NO_WIFI_USB_ONLY : T_NO_WIFI_OR_USB;
    }
    return T_WAITING;
  }
  return kTextCount; /* a state this adapter does not know */
}

const char* status_label(const char* record, const char* hint_record) {
  return english(status_of(record, hint_record));
}

TextId current_status(TextId fallback) {
  char record[80], hint[48];
  if (!read_record(kStatusFile, record, sizeof(record))) return fallback;
  const char* hint_ptr = read_record(kHintFile, hint, sizeof(hint)) ? hint : NULL;
  const TextId status = status_of(record, hint_ptr);
  return status < kTextCount ? status : fallback;
}

TextId hint_of(const char* record, const char* hint_record) {
  char state[24], carplay[4], wfd[4], usb[4], transport[12], hint_buf[24];
  if (!parse_status_fields(record, state, sizeof(state), carplay, sizeof(carplay), wfd, sizeof(wfd),
                           usb, sizeof(usb), transport, sizeof(transport))) {
    return kTextCount;
  }
  const char* hint = parse_hint(hint_record, hint_buf, sizeof(hint_buf));
  if (!hint) return kTextCount;
  if (strcmp(state, kStateConnecting) == 0) {
    return strcmp(hint, kHintNoJoin) == 0 ? T_HINT_NO_JOIN : kTextCount;
  }
  if (strcmp(state, kStateWaiting) != 0) return kTextCount;
  if (strcmp(hint, kHintCoding) == 0) return T_HINT_CODING;
  if (strcmp(hint, kHintNoJoin) == 0) return T_HINT_NO_JOIN;
  if (strcmp(hint, kHintBt) == 0) return T_HINT_BT;
  if (strcmp(hint, kHintNoWifi) == 0) return T_HINT_NO_WIFI;
  if (strcmp(hint, kHintNoSsid) == 0) return T_HINT_NO_SSID;
  if (strcmp(hint, kHintNoPhone) == 0) return T_HINT_NO_PHONE;
  return kTextCount;
}

const char* hint_detail(const char* record, const char* hint_record) {
  return english(hint_of(record, hint_record));
}

TextId current_hint() {
  char record[80], hint[48];
  if (!read_record(kStatusFile, record, sizeof(record)) ||
      !read_record(kHintFile, hint, sizeof(hint))) {
    return kTextCount;
  }
  return hint_of(record, hint);
}

}  // namespace aa
