// SPDX-License-Identifier: MPL-2.0
#include "daemon_status.hpp"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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

const char* waiting_hint_label(const char* hint, const char* usb) {
  if (!hint) return NULL;
  if (strcmp(hint, kHintCoding) == 0) return "Check Wi-Fi coding";
  if (strcmp(hint, kHintNoJoin) == 0) return "Re-pair phone (Wi-Fi)";
  if (strcmp(hint, kHintBt) == 0) return "Re-pair phone (BT)";
  if (strcmp(hint, kHintNoWifi) == 0) {
    return strcmp(usb, "1") == 0 ? "No Wi-Fi: USB only" : "No Wi-Fi or USB";
  }
  if (strcmp(hint, kHintNoSsid) == 0) return "No Wi-Fi group name";
  if (strcmp(hint, kHintNoPhone) == 0) return "Connect phone (BT)";
  return NULL;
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

const char* status_label(const char* record, const char* hint_record) {
  char state[24], carplay[4], wfd[4], usb[4], transport[12], hint_buf[24];
  if (!parse_status_fields(record, state, sizeof(state), carplay, sizeof(carplay), wfd, sizeof(wfd),
                           usb, sizeof(usb), transport, sizeof(transport))) {
    return NULL;
  }
  if (strcmp(state, kStateConnected) == 0) {
    if (strcmp(transport, kTransportWifi) == 0) return "Connected (Wi-Fi)";
    if (strcmp(transport, kTransportUsb) == 0) return "Connected (USB)";
    return "Connected";
  }
  const char* hint = parse_hint(hint_record, hint_buf, sizeof(hint_buf));
  if (strcmp(state, kStateConnecting) == 0) {
    return hint && strcmp(hint, kHintNoJoin) == 0 ? "Re-pair phone (Wi-Fi)" : "Connecting";
  }
  if (strcmp(state, kStateWaiting) == 0) {
    const char* hinted = waiting_hint_label(hint, usb);
    if (hinted) return hinted;
    /* No CarPlay hotspot and no Wi-Fi Direct group: no phone can join. */
    if (strcmp(carplay, "1") != 0 && strcmp(wfd, "1") != 0) {
      return strcmp(usb, "1") == 0 ? "No Wi-Fi: USB only" : "No Wi-Fi or USB";
    }
    return "Waiting for phone";
  }
  return NULL; /* a state this adapter does not know */
}

const char* current_status_label(const char* fallback) {
  char record[80], hint[48];
  if (!read_record(kStatusFile, record, sizeof(record))) return fallback;
  const char* hint_ptr = read_record(kHintFile, hint, sizeof(hint)) ? hint : NULL;
  const char* label = status_label(record, hint_ptr);
  return label ? label : fallback;
}

const char* hint_detail(const char* record, const char* hint_record) {
  char state[24], carplay[4], wfd[4], usb[4], transport[12], hint_buf[24];
  if (!parse_status_fields(record, state, sizeof(state), carplay, sizeof(carplay), wfd, sizeof(wfd),
                           usb, sizeof(usb), transport, sizeof(transport))) {
    return NULL;
  }
  const char* hint = parse_hint(hint_record, hint_buf, sizeof(hint_buf));
  if (!hint) return NULL;
  if (strcmp(state, kStateConnecting) == 0) {
    return strcmp(hint, kHintNoJoin) == 0 ? "Phone did not join car Wi-Fi: forget and re-pair"
                                          : NULL;
  }
  if (strcmp(state, kStateWaiting) != 0) return NULL;
  if (strcmp(hint, kHintCoding) == 0) return "Car refused Android Auto link (check coding)";
  if (strcmp(hint, kHintNoJoin) == 0) return "Phone did not join car Wi-Fi: forget and re-pair";
  if (strcmp(hint, kHintBt) == 0) return "Bluetooth connected, no AA link: forget and re-pair";
  if (strcmp(hint, kHintNoWifi) == 0) return "No car Wi-Fi available: connect over USB";
  if (strcmp(hint, kHintNoSsid) == 0) return "Wi-Fi Direct has no group name";
  if (strcmp(hint, kHintNoPhone) == 0) return "Connect your phone to the car over Bluetooth";
  return NULL;
}

const char* current_hint_detail() {
  char record[80], hint[48];
  if (!read_record(kStatusFile, record, sizeof(record)) ||
      !read_record(kHintFile, hint, sizeof(hint))) {
    return NULL;
  }
  return hint_detail(record, hint);
}

}  // namespace aa
