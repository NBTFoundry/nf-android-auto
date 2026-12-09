// SPDX-License-Identifier: MPL-2.0
// Seam S25 on a host (third_party/nbt-aad, src/wifi_retry.{hpp,cpp}): the
// handshake variant that last connected comes first and is kept in the data
// folder, the wait for the phone's TCP connection ends when the phone asks for
// the Bluetooth link again, and a failed handshake leaves the Bluetooth service
// registered while the phone is asking. (This file is ours; it builds NBT-AAD's
// PolyForm NC headers only into this test program.)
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
  asked();
  CHECK(!waiting());
  CHECK(!waiting());
  accepted();  // the next try
  CHECK(waiting());

  // A failed handshake: re-registered only while the phone is not asking.
  nbt::g_testAsking = false;
  CHECK(bounce());
  nbt::g_testAsking = true;
  CHECK(!bounce());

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

  unlink(path);
  rmdir(made);
  if (fails) {
    printf("wifi_retry_test: %d failure(s)\n", fails);
    return 1;
  }
  printf("wifi_retry_test: OK\n");
  return 0;
}
