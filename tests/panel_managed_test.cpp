// SPDX-License-Identifier: MPL-2.0
// Seam S11 on a host: whether NBT Manager composes the daemon's surfaces
// (third_party/nbt-aad, panel_managed.hpp, NBTFoundry's file in our fork).
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>

#include "panel_managed.hpp"

namespace {

int fails = 0;
#define CHECK(c)                                         \
  do {                                                   \
    if (!(c)) {                                          \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
      ++fails;                                           \
    }                                                    \
  } while (0)

}  // namespace

int main(int argc, char** argv) {
  /* One case per run: the daemon reads the variables once. */
  if (argc == 3) {
    setenv("NBT_PANEL", argv[1], 1);
    if (argv[2][0] != '-') setenv("NBT_AA_SURFACE", argv[2], 1);
    return nbt::panelManaged() && nbt::panelManaged() ? 10 : 11;
  }
  CHECK(nbt::panelValueIs("1282,1281,1283", 1282, 1281, 1283));
  CHECK(!nbt::panelValueIs(NULL, 1282, 1281, 1283));
  CHECK(!nbt::panelValueIs("", 1282, 1281, 1283));
  CHECK(!nbt::panelValueIs("1282,1281", 1282, 1281, 1283));
  CHECK(!nbt::panelValueIs("1282,1281,1283,", 1282, 1281, 1283));
  CHECK(!nbt::panelValueIs(" 1282,1281,1283", 1282, 1281, 1283));
  CHECK(!nbt::panelValueIs("01282,1281,1283", 1282, 1281, 1283));
  CHECK(!nbt::panelValueIs("1281,1282,1283", 1282, 1281, 1283));
  unsetenv("NBT_PANEL");
  CHECK(!nbt::panelManaged()); /* an older manager */
  struct Case {
    const char* panel;
    const char* surface;
    int managed;
  } const cases[] = {{"1282,1281,1283", "-", 10},   {"1282,1281,1283", "", 10},
                     {"1282,1281,1283", "1282", 10}, {"1282,1281,1283", "1280", 11},
                     {"1290,1281,1283", "-", 11},    {"", "-", 11}};
  for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    char command[256];
    snprintf(command, sizeof(command), "'%s' '%s' '%s' >/dev/null", argv[0], cases[i].panel,
             cases[i].surface);
    const int status = system(command);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == cases[i].managed);
  }
  printf("%s\n", fails ? "panel_managed_test: FAILED" : "panel_managed_test: OK");
  return fails ? 1 : 0;
}
