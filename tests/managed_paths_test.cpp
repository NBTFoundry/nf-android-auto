// SPDX-License-Identifier: MPL-2.0
// Seam S1 on a host: NBT-AAD's folders (third_party/nbt-aad, nbt_paths.hpp)
// with NBT_DATA_DIR from NBT Manager: the managed install wins over the hand
// and package ones, and leaves them as they were without it. (This file is
// ours; it builds NBT-AAD's PolyForm NC header only into this test program.)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "nbt_paths.hpp"

namespace {

int fails = 0;
#define CHECK(c)                                         \
  do {                                                   \
    if (!(c)) {                                          \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
      ++fails;                                           \
    }                                                    \
  } while (0)
#define SAME(a, b) CHECK(strcmp((a), (b)) == 0)

}  // namespace

int main() {
  CHECK(nbt::managedDirValid("/var/opt/nbt-manager/data/android-auto"));
  CHECK(nbt::managedDirValid("/a"));
  CHECK(!nbt::managedDirValid(NULL));
  CHECK(!nbt::managedDirValid(""));
  CHECK(!nbt::managedDirValid("data/aa")); /* relative */
  CHECK(!nbt::managedDirValid("/"));       /* a trailing '/' */
  CHECK(!nbt::managedDirValid("/var/opt/aa/"));
  CHECK(!nbt::managedDirValid("/var//aa"));
  CHECK(!nbt::managedDirValid("/var/./aa"));
  CHECK(!nbt::managedDirValid("/var/../aa"));
  CHECK(!nbt::managedDirValid("/var/aa/.."));
  CHECK(nbt::managedDirValid("/var/.aa/..b")); /* dots inside a name are fine */
  char long_dir[128];
  memset(long_dir, 'a', sizeof(long_dir));
  long_dir[0] = '/';
  long_dir[96] = 0; /* 96 characters: one too many */
  CHECK(!nbt::managedDirValid(long_dir));
  long_dir[95] = 0;
  CHECK(nbt::managedDirValid(long_dir));

  /* Without it, the hand and package installs as NBT-AAD has them. */
  unsetenv("NBT_DATA_DIR");
  nbt::forgetManagedDir();
  nbt::initPaths("/opt/aa/nbt-aad");
  CHECK(!nbt::managed());
  SAME(nbt::installName(), "hand install");
  SAME(nbt::dataDir(), NBT_HAND_DATA_DIR);

  char root[] = "/tmp/nbt_paths_managedXXXXXX";
  CHECK(mkdtemp(root) != NULL);
  setenv("NBT_DATA_DIR", "/tmp/nbt_paths_no_such_dir", 1);
  nbt::forgetManagedDir();
  CHECK(!nbt::managed()); /* not a directory */
  setenv("NBT_DATA_DIR", root, 1);
  nbt::forgetManagedDir();
  nbt::initPaths(NBT_PKG_APP_DIR "/nbt-aad"); /* even a package's argv[0] */
  CHECK(nbt::managed());
  SAME(nbt::appDir(), root);
  SAME(nbt::dataDir(), root);
  SAME(nbt::confDir(), root);
  SAME(nbt::installName(), "managed install");
  char expect[160];
  snprintf(expect, sizeof(expect), "%s/nbt-aad", root);
  SAME(nbt::daemonPath(), expect);
  snprintf(expect, sizeof(expect), "%s/nbt-aad.env", root);
  SAME(nbt::confFile(nbt::kDaemonEnvName).c_str(), expect);
  snprintf(expect, sizeof(expect), "%s/vehicle", root);
  SAME(nbt::dataFile("vehicle").c_str(), expect);
  CHECK(!nbt::flagSet("usb-aa"));
  snprintf(expect, sizeof(expect), "%s/usb-aa", root);
  FILE* f = fopen(expect, "w");
  CHECK(f != NULL);
  if (f) fclose(f);
  CHECK(nbt::flagSet("usb-aa")); /* the checkbox file in the managed folder */
  unlink(expect);
  nbt::makeDataDir(); /* makes nothing: the folder is the manager's */
  unsetenv("NBT_DATA_DIR");
  nbt::forgetManagedDir();
  CHECK(!nbt::managed());
  CHECK(nbt::packaged()); /* the argv[0] decision was kept */
  rmdir(root);

  printf(fails ? "managed paths: %d FAILED\n" : "managed paths: all passed\n", fails);
  return fails ? 1 : 0;
}
