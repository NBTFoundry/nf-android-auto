// SPDX-License-Identifier: MPL-2.0
// A phone that comes back after a wireless session (issue #2: F36, Wi-Fi
// Direct): NBT-AAD's wireless start (third_party/nbt-aad, wireless_setup.cpp)
// with seam S25 (src/wifi_retry.{hpp,cpp}) against a fake phone on a socket
// pair, one link per Bluetooth connection, in the order main.cpp's wireless
// thread runs them. (This file is ours; it builds NBT-AAD's PolyForm NC
// sources only into this test program.)
//
// The phone: a first drive connects. When the link goes away while it was
// projecting, it starts the wireless setup itself on its next links (Android
// Auto's phone-initiated start: its own WifiStartRequest, twice) and gives the
// link up without asking for the Wi-Fi details, as in the car's log. A new
// registration of the car's Android Auto Bluetooth service makes it start
// over with the car's start (0.8.0 registered again after every failed try
// and reconnected in about 30 s; 0.10.1 left the service alone while the
// phone was asking, which it always is right after its own link, and never
// reconnected).
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "bluetooth_manager.hpp"
#include "spp_rereg.hpp"
#include "wifi_retry.hpp"
#include "wireless_setup.hpp"

namespace nbt {
// Stands in for bluetooth_manager.cpp's: the phone's last ServiceRequest for
// the link, held for NBT_SPP_REREG_HOLD_S (30 s) as there.
bool g_askSeen = false;
uint32_t g_askAt = 0;
uint32_t monoSecs() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint32_t)ts.tv_sec;
}
bool sppPhoneAsking(unsigned* agoSec) {
  const uint32_t now = monoSecs();
  if (agoSec) *agoSec = g_askSeen ? (unsigned)(now - g_askAt) : 0;
  return sppReregHeld(g_askSeen, g_askAt, now, sppReregHoldSec());
}
}  // namespace nbt

namespace {

int fails = 0;
#define CHECK(c)                                         \
  do {                                                   \
    if (!(c)) {                                          \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
      ++fails;                                           \
    }                                                    \
  } while (0)

const int kOrder[3] = {2, 0, 1};  // NBT-AAD's rotation (main.cpp)
const uint16_t kPort = 5277;

/* ---- the fake phone ---- */

struct Phone {
  bool restarting;   // it was projecting when the link went away
  bool connected;    // this link: it joined the Wi-Fi (WifiConnectStatus 0)
  int ownStarts;     // this link: its own WifiStartRequests
  int startAnswers;  // ... the car's WifiStartResponses to them (SUCCESS, the car's address and
                     // port)
  int fd;
};

void sendFrame(int fd, uint16_t id, const std::vector<uint8_t>& payload) {
  std::vector<uint8_t> f = nbt::wpp::frame(id, payload);
  if (write(fd, &f[0], f.size()) != (ssize_t)f.size())
    printf("phone: write failed: %s\n", strerror(errno));
}

// One frame from the car within timeoutMs: true with its id and payload.
bool readFrame(int fd, int timeoutMs, uint16_t& id, std::vector<uint8_t>& payload) {
  uint8_t head[4];
  size_t have = 0;
  while (have < 4) {
    struct pollfd p = {fd, POLLIN, 0};
    if (poll(&p, 1, timeoutMs) <= 0) return false;
    ssize_t n = read(fd, head + have, 4 - have);
    if (n <= 0) return false;
    have += (size_t)n;
  }
  const size_t len = ((size_t)head[0] << 8) | head[1];
  id = (uint16_t)((head[2] << 8) | head[3]);
  payload.assign(len, 0);
  have = 0;
  while (have < len) {
    struct pollfd p = {fd, POLLIN, 0};
    if (poll(&p, 1, timeoutMs) <= 0) return false;
    ssize_t n = read(fd, &payload[have], len - have);
    if (n <= 0) return false;
    have += (size_t)n;
  }
  return true;
}

// The car's answer to the phone's own WifiStartRequest: ip 1, port 2, status 3.
bool goodStartAnswer(const std::vector<uint8_t>& p) {
  uint64_t port = 0, status = 99;
  return !p.empty() && nbt::wpp::findVarintField(&p[0], p.size(), 2, port) && port == kPort &&
         nbt::wpp::findVarintField(&p[0], p.size(), 3, status) && status == 0;
}

// Reads what the car sends for a while; counts its answers to our own start.
void drain(Phone& ph, int ms) {
  uint16_t id;
  std::vector<uint8_t> p;
  while (readFrame(ph.fd, ms, id, p)) {
    if (id == nbt::wpp::kWifiStartResponse && goodStartAnswer(p)) ++ph.startAnswers;
  }
}

void* phoneLink(void* arg) {
  Phone& ph = *static_cast<Phone*>(arg);
  const std::vector<uint8_t> none;
  if (ph.restarting) {
    // Phone-initiated start: its own WifiStartRequest (empty), asked again,
    // then the link is given up without a WifiInfoRequest.
    drain(ph, 50);
    for (int i = 0; i < 2; ++i) {
      sendFrame(ph.fd, nbt::wpp::kWifiStartRequest, none);
      ++ph.ownStarts;
      drain(ph, 100);
    }
  } else {
    // The car's start: WifiStartResponse (`18 00`, as phones send it) and
    // WifiInfoRequest; the Wi-Fi details; WifiConnectStatus once joined.
    uint16_t id;
    std::vector<uint8_t> p;
    while (!ph.connected && readFrame(ph.fd, 2000, id, p)) {
      if (id == nbt::wpp::kWifiVersionRequest) {
        sendFrame(ph.fd, nbt::wpp::kWifiVersionResponse, none);
      } else if (id == nbt::wpp::kWifiStartRequest) {
        std::vector<uint8_t> ok;
        nbt::wpp::putInt(ok, 3, 0);
        sendFrame(ph.fd, nbt::wpp::kWifiStartResponse, ok);
        sendFrame(ph.fd, nbt::wpp::kWifiInfoRequest, none);
      } else if (id == nbt::wpp::kWifiInfoResponse) {
        std::vector<uint8_t> joined;
        nbt::wpp::putInt(joined, 1, 0);
        sendFrame(ph.fd, nbt::wpp::kWifiConnectStatus, joined);
        ph.connected = true;
      }
    }
    drain(ph, 300);  // it leaves Bluetooth once on the Wi-Fi
  }
  shutdown(ph.fd, SHUT_RDWR);
  close(ph.fd);
  return NULL;
}

/* ---- the car: main.cpp's wireless thread, one link at a time ---- */

struct Car {
  nbt::ApInfo ap;
  int fails;       // main.cpp's s_fails
  int registered;  // the Android Auto Bluetooth service registered again
};

// One Bluetooth link the phone opens: true when the phone joined the Wi-Fi.
bool link(Car& car, Phone& ph) {
  nbt::g_askSeen = true;  // the phone's ServiceRequest that opened it
  nbt::g_askAt = nbt::monoSecs();
  NBT_WIFI_RETRY_ASKED(true);
  int sv[2];
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) {
    printf("FAIL socketpair: %s\n", strerror(errno));
    ++fails;
    return false;
  }
  ph.fd = sv[1];
  ph.connected = false;
  ph.ownStarts = ph.startAnswers = 0;
  pthread_t t;
  pthread_create(&t, NULL, phoneLink, &ph);
  const int mode = NBT_WIFI_RETRY_MODE(kOrder, car.fails);
  const bool ok = nbt::runWirelessHandshake(sv[0], car.ap, kPort, 2000, mode);
  pthread_join(t, NULL);
  close(sv[0]);
  printf("link: mode %d, handshake %s, phone %s (its own starts %d, answered %d)\n", mode,
         ok ? "done" : "FAILED", ph.connected ? "joined" : "did not join", ph.ownStarts,
         ph.startAnswers);
  if (ok) {
    car.fails = 0;
    NBT_WIFI_RETRY_ACCEPTED();
    NBT_WIFI_RETRY_RESULT(mode, ph.connected);
    return ph.connected;
  }
  ++car.fails;
  if (NBT_WIFI_RETRY_BOUNCE()) {  // BluetoothManager::requestSppBounce()
    ++car.registered;
    ph.restarting = false;  // the service came back: the phone starts over with the car's start
  }
  return false;
}

}  // namespace

int main() {
  signal(SIGPIPE, SIG_IGN);
  char base[200];
  const char* tmp = getenv("TMPDIR");
  snprintf(base, sizeof(base), "%s/nf-aa-wifi-reconnect-XXXXXX", tmp && *tmp ? tmp : "/tmp");
  char* dir = mkdtemp(base);
  if (!dir) {
    printf("FAIL no temporary folder\n");
    return 1;
  }
  setenv("NBT_DATA_DIR", dir, 1);
  nbt::setSppPeekMs(300);  // the BMW default (main.cpp configureSppSilence)

  Car car;
  car.ap.ssid = "DIRECT-03-BMW08722";
  car.ap.key = "passphrase";
  car.ap.bssid = "2E:DC:AD:12:CD:C8";
  car.ap.ip = "172.16.222.1";
  car.fails = 0;
  car.registered = 0;
  Phone ph;
  memset(&ph, 0, sizeof(ph));

  // The first drive: the phone takes the car's start and joins.
  CHECK(link(car, ph));

  // It disconnects while projecting, then comes back with its own start.
  ph.restarting = true;
  bool back = false;
  int tries = 0;
  for (; tries < 6 && !back; ++tries) back = link(car, ph);
  printf("reconnect: %s after %d link(s), the service registered again %d time(s)\n",
         back ? "joined" : "never joined", tries, car.registered);
  CHECK(back);
  CHECK(tries <= 3);  // 0.8.0: about 30 s, a try every ~14 s
  CHECK(car.registered >= 1);

  // Companion-app SPP request cuts waiting() short while the phone is still joining Wi-Fi:
  // defer() avoids counting a failure, foreign traffic keeps it pending, and a delayed connected()
  // clears pending and saves the working mode. A subsequent deferred try superseded by another
  // WPP link settles as kPendingSuperseded so real failures still count.
  {
    nbt::wifiretry::asked();
    nbt::wifiretry::accepted();
    const int deferredMode = 0;
    CHECK(nbt::wifiretry::waiting());
    nbt::wifiretry::asked();  // companion-app SPP ServiceRequest arrives during joinWait
    CHECK(!nbt::wifiretry::waiting());
    CHECK(!nbt::wifiretry::waitedOut());
    CHECK(!nbt::wifiretry::defer(deferredMode));
    CHECK(nbt::wifiretry::takeSettled(20, false) == nbt::wifiretry::kPendingNone);
    nbt::wifiretry::connected();
    CHECK(nbt::wifiretry::consumeConnected());
    CHECK(nbt::wifiretry::takeSettled(20, true) == nbt::wifiretry::kPendingNone);

    // Real failure superseded by a fresh Android Auto WPP handshake without TCP connecting.
    nbt::wifiretry::asked();
    nbt::wifiretry::accepted();
    nbt::wifiretry::asked();
    CHECK(!nbt::wifiretry::waiting());
    CHECK(!nbt::wifiretry::defer(1));
    CHECK(nbt::wifiretry::takeSettled(20, true) == nbt::wifiretry::kPendingSuperseded);
  }

  char path[260];
  snprintf(path, sizeof(path), "%s/wpp-mode", dir);
  unlink(path);
  rmdir(dir);
  if (fails) {
    printf("wifi_reconnect_test: %d failure(s)\n", fails);
    return 1;
  }
  printf("wifi_reconnect_test: OK\n");
  return 0;
}
