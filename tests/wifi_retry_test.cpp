// SPDX-License-Identifier: MPL-2.0
// Seam S25 on a host (third_party/nbt-aad, src/wifi_retry.{hpp,cpp}): the
// handshake variant that last connected comes first and is kept in the data
// folder, the wait for the phone's TCP connection ends when the phone asks for
// the Bluetooth link again (and is then no reason to re-create the listener),
// and a failed handshake leaves the Bluetooth service registered while the
// phone is asking, unless the phone started the setup itself and did not take
// the car's answer, or the hold lasted 60 s. (This file is ours; it builds
// NBT-AAD's PolyForm NC headers only into this test program.) The same seam
// with NBT-AAD's wireless start and a fake phone: tests/wifi_reconnect_test.cpp.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "wifi_retry.hpp"

namespace nbt {
// Stands in for bluetooth_manager.cpp: whether the phone asked lately.
bool g_testAsking = false;
bool sppPhoneAsking(unsigned* agoSec) {
  if (agoSec) *agoSec = g_testAsking ? 2u : 0u;
  return g_testAsking;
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

int readMode(const char* path) {
  FILE* f = fopen(path, "r");
  int v = -1;
  if (f) {
    if (fscanf(f, "%d", &v) != 1) v = -2;
    fclose(f);
  }
  return v;
}

void writeMode(const char* path, const char* text) {
  FILE* f = fopen(path, "w");
  if (f) {
    fputs(text, f);
    fclose(f);
  }
}

}  // namespace

int main() {
  using namespace nbt::wifiretry;

  // Nothing learned: NBT-AAD's own order.
  for (int i = 0; i < 6; ++i) CHECK(pickMode(kOrder, i, -1) == kOrder[i % 3]);
  CHECK(pickMode(kOrder, -1, -1) == 2);
  CHECK(pickMode(kOrder, 0, 7) == 2);  // not a variant: ignored
  // Learned first, then the order without it.
  const int after1[3] = {1, 2, 0}, after0[3] = {0, 2, 1}, after2[3] = {2, 0, 1};
  for (int i = 0; i < 6; ++i) {
    CHECK(pickMode(kOrder, i, 1) == after1[i % 3]);
    CHECK(pickMode(kOrder, i, 0) == after0[i % 3]);
    CHECK(pickMode(kOrder, i, 2) == after2[i % 3]);
  }

  // The wait: until the phone asks for the link again after it accepted.
  asked();  // the request that opened this link
  accepted();
  CHECK(waiting());
  CHECK(waiting());
  CHECK(waitedOut());  // ran its length: the listener's recovery may run
  asked();
  CHECK(!waiting());
  CHECK(!waiting());
  CHECK(!waitedOut());  // ended by the phone: the listener is left alone
  accepted();           // the next try
  CHECK(waiting());
  CHECK(waitedOut());

  // A failed handshake: re-registered only while the phone is not asking.
  nbt::g_testAsking = false;
  CHECK(bounce());
  nbt::g_testAsking = true;
  CHECK(!bounce());

  // The rule, with its clock: the hold over failed handshakes is capped at
  // 60 s (the idle loop's kSppHoldCapSec, which a phone that opens its next
  // link at once never lets run).
  uint32_t since = 0;
  CHECK(bounceRule(false, false, &since, 100, 60) == kBounceFree);
  CHECK(since == 0);
  CHECK(bounceRule(false, true, &since, 100, 60) == kBounceHeld);
  CHECK(since == 100);
  CHECK(bounceRule(false, true, &since, 140, 60) == kBounceHeld);
  CHECK(bounceRule(false, true, &since, 159, 60) == kBounceHeld);
  CHECK(bounceRule(false, true, &since, 160, 60) == kBounceCapped);
  CHECK(since == 0);
  CHECK(bounceRule(false, true, &since, 161, 60) == kBounceHeld);  // a new hold
  CHECK(since == 161);
  CHECK(bounceRule(false, false, &since, 170, 60) == kBounceFree);  // the phone stopped asking
  CHECK(since == 0);
  CHECK(bounceRule(false, true, &since, 0, 60) == kBounceHeld);  // clock at 0: still a hold
  CHECK(since == 1);
  since = 0;
  // The phone started the setup itself and did not take the answer: at once,
  // even while it asks.
  CHECK(bounceRule(true, true, &since, 200, 60) == kBouncePhoneStarted);
  CHECK(since == 0);
  CHECK(bounceRule(true, false, &since, 200, 60) == kBouncePhoneStarted);
  // No hold (NBT_SPP_REREG_HOLD_S=0 makes sppPhoneAsking false): at once.
  CHECK(bounceRule(false, false, &since, 200, 0) == kBounceFree);

  // Pure deferred-join settlement rule (when SPP traffic ended waiting() early).
  PendingJoin pj = { false, 2, 0 };
  CHECK(settlePendingRule(&pj, false, 100, 20) == kPendingNone);
  CHECK(settlePendingRule(&pj, true, 100, 20) == kPendingNone);
  CHECK(settlePendingRule(NULL, true, 100, 20) == kPendingNone);
  // Active pending join: stays pending under foreign SPP links until joinWait expires.
  pj.active = true; pj.mode = 0; pj.closedAt = 100;
  CHECK(settlePendingRule(&pj, false, 110, 20) == kPendingNone);
  CHECK(pj.active);
  CHECK(settlePendingRule(&pj, false, 119, 20) == kPendingNone);
  CHECK(pj.active);
  CHECK(settlePendingRule(&pj, false, 120, 20) == kPendingTimedOut);
  CHECK(!pj.active);
  // Superseded when a new Android Auto WPP link speaks before joinWait expires.
  pj.active = true; pj.mode = 1; pj.closedAt = 200;
  CHECK(settlePendingRule(&pj, true, 205, 20) == kPendingSuperseded);
  CHECK(!pj.active);
  // If joinWait already expired AND a new WPP link speaks, timeout takes precedence.
  pj.active = true; pj.mode = 1; pj.closedAt = 200;
  CHECK(settlePendingRule(&pj, true, 220, 20) == kPendingTimedOut);
  CHECK(!pj.active);
  // Clock wrap around UINT32_MAX: elapsed time still settles properly.
  pj.active = true; pj.mode = 2; pj.closedAt = 0xfffffffeU;
  CHECK(settlePendingRule(&pj, false, 10, 20) == kPendingNone);
  CHECK(settlePendingRule(&pj, false, 18, 20) == kPendingTimedOut);
  CHECK(!pj.active);

  // The variant that last connected, from <data dir>/wpp-mode (NBT_DATA_DIR).
  char dir[] = "/tmp/nf-aa-wifi-retry-XXXXXX";
  const char* tmp = getenv("TMPDIR");
  char base[160];
  snprintf(base, sizeof(base), "%s/nf-aa-wifi-retry-XXXXXX", tmp && *tmp ? tmp : "/tmp");
  char* made = mkdtemp(base);
  CHECK(made != NULL);
  if (!made) made = mkdtemp(dir);
  if (!made) {
    printf("FAIL no temporary folder\n");
    return 1;
  }
  setenv("NBT_DATA_DIR", made, 1);
  char path[200];
  snprintf(path, sizeof(path), "%s/wpp-mode", made);
  writeMode(path, "0\n");
  CHECK(mode(kOrder, 0) == 0);  // read once, at the first try
  CHECK(mode(kOrder, 1) == 2);
  CHECK(mode(kOrder, 2) == 1);
  result(1, false);  // not connected: nothing learned
  CHECK(readMode(path) == 0);
  CHECK(mode(kOrder, 0) == 0);
  result(1, true);
  CHECK(readMode(path) == 1);
  CHECK(mode(kOrder, 0) == 1);
  CHECK(mode(kOrder, 1) == 2);
  CHECK(mode(kOrder, 2) == 0);
  writeMode(path, "2\n");  // read once: a change under it is not taken up
  CHECK(mode(kOrder, 0) == 1);
  result(1, true);  // the same variant: the file is left alone
  CHECK(readMode(path) == 2);
  result(5, true);  // not a variant
  CHECK(mode(kOrder, 0) == 1);

  // This link's facts, from wireless_setup.cpp's hooks; a new try forgets them.
  nbt::g_testAsking = true;
  accepted();             // no hold left from above
  (void)mode(kOrder, 0);  // a try
  phoneStarted();
  CHECK(bounce());  // its own start, no WifiInfoRequest after it
  (void)mode(kOrder, 0);
  CHECK(!bounce());  // a new link: held again
  (void)mode(kOrder, 1);
  phoneStarted();
  infoAsked();       // it took the answer and asked for the Wi-Fi details
  CHECK(!bounce());  // joining, most likely: left alone
  (void)mode(kOrder, 2);
  infoAsked();  // the car's own start: the details asked for, no start of its own
  CHECK(!bounce());

  // Deferred join flow: accepted -> SPP request cuts waiting() -> defer() -> connected() learns mode and clears pending.
  CHECK(!consumeConnected());
  asked();
  accepted();
  CHECK(waiting());
  asked();
  CHECK(!waiting());
  CHECK(!waitedOut());
  CHECK(!defer(0));  // no TCP connect yet -> deferred
  CHECK(takeSettled(20, false) == kPendingNone);  // foreign link within joinWait -> stays pending
  CHECK(!consumeConnected());
  connected();  // TCP arrived shortly after
  CHECK(readMode(path) == 0);  // learned deferred mode 0 (replacing "2" on disk)
  CHECK(consumeConnected());
  CHECK(!consumeConnected());  // one-shot flag
  CHECK(takeSettled(20, true) == kPendingNone);  // pending already cleared by connected()

  // Race: connected() fires between accepted() and defer(mode).
  asked();
  accepted();
  connected();
  CHECK(defer(2));  // already connected since accepted() -> returns true, learns mode 2 immediately
  CHECK(readMode(path) == 2);
  CHECK(consumeConnected());
  CHECK(takeSettled(20, true) == kPendingNone);

  // Superseded & cancelPending flows.
  asked();
  accepted();
  asked();
  CHECK(!waiting());
  CHECK(!defer(1));
  CHECK(takeSettled(20, true) == kPendingSuperseded);
  CHECK(takeSettled(20, true) == kPendingNone);
  asked();
  accepted();
  asked();
  CHECK(!waiting());
  CHECK(!defer(1));
  cancelPending();
  CHECK(takeSettled(20, true) == kPendingNone);

  unlink(path);
  rmdir(made);
  if (fails) {
    printf("wifi_retry_test: %d failure(s)\n", fails);
    return 1;
  }
  printf("wifi_retry_test: OK\n");
  return 0;
}
