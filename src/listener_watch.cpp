// SPDX-License-Identifier: MPL-2.0
#include "listener_watch.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __QNXNTO__
#include <devctl.h>
#endif

#include "daemon_status.hpp"
#include "protocol.hpp"

namespace aa {

namespace {

const uint64_t kPollEveryMs = 1000;
const size_t kReadMax = 256 * 1024; /* per poll; the rest at the next one */
/* TcpServer::openListener()'s line, with strerror(EADDRINUSE) in it. */
// upstream log: milestone-7/src/tcp_server.cpp
const char kBindFailed[] = "[TcpServer] could not bind ";
const char kTaken[] = "Address already in use";

bool log_path(char* path, size_t size) {
  return snprintf(path, size, "%s/%s", shmem_dir(), kLogFile) < static_cast<int>(size);
}

/* The process group of `pid`, else -1 (gone, a zombie, or not readable). */
pid_t group_of(pid_t pid) {
  char path[32];
#ifdef __QNXNTO__
  /* procfs's DCMD_PROC_INFO on /proc/<pid>/as answers QNX's debug_process_t
   * (<sys/debug.h>, 272 bytes): pid, parent, flags, umask, child, sibling,
   * then the process group. The NBT toolchain's <sys/procfs.h> lacks it. */
  struct Info {
    int32_t pid, parent;
    uint32_t flags, umask;
    int32_t child, sibling, pgrp, sid;
    uint8_t rest[240];
  };
  static_assert(sizeof(Info) == 272, "QNX debug_process_t");
  const uint32_t kZombie = 0x8; /* _NTO_PF_ZOMBIE */
  snprintf(path, sizeof(path), "/proc/%d/as", static_cast<int>(pid));
  const int fd = open(path, O_RDONLY);
  if (fd < 0) return -1;
  Info info;
  const int err = devctl(fd, __DIOF(_DCMD_PROC, 1, Info), &info, sizeof(info), NULL);
  close(fd);
  if (err != 0 || info.pid != pid || (info.flags & kZombie)) return -1;
  return info.pgrp;
#else
  /* Linux (the tests): /proc/<pid>/stat, "pid (name) state ppid pgrp ...". */
  snprintf(path, sizeof(path), "/proc/%d/stat", static_cast<int>(pid));
  FILE* f = fopen(path, "r");
  if (!f) return -1;
  char buf[512];
  const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
  fclose(f);
  buf[n] = '\0';
  const char* p = strrchr(buf, ')');
  char state = 0;
  int ppid = 0, pgrp = -1;
  if (!p || sscanf(p + 1, " %c %d %d", &state, &ppid, &pgrp) != 3 || state == 'Z') return -1;
  return pgrp;
#endif
}

}  // namespace

bool listener_taken_line(const char* line) {
  return strstr(line, kBindFailed) && strstr(line, kTaken);
}

ListenerWatch::ListenerWatch()
    : offset_(0), inode_(0), next_ms_(0), partial_(0), skip_(false), seen_(false) {
  line_[0] = '\0';
}

void ListenerWatch::reset() {
  offset_ = 0;
  inode_ = 0;
  next_ms_ = 0;
  partial_ = 0;
  skip_ = false;
  seen_ = false;
  char path[256];
  struct stat st;
  if (log_path(path, sizeof(path)) && stat(path, &st) == 0 && S_ISREG(st.st_mode)) {
    offset_ = static_cast<long>(st.st_size);
    inode_ = st.st_ino;
  }
}

void ListenerWatch::scan(const char* data, size_t length) {
  for (size_t i = 0; i < length && !seen_; ++i) {
    const char c = data[i];
    if (c == '\n') {
      line_[partial_] = '\0';
      if (!skip_ && listener_taken_line(line_)) seen_ = true;
      partial_ = 0;
      skip_ = false;
    } else if (!skip_) {
      if (partial_ + 1 < sizeof(line_)) {
        line_[partial_++] = c;
      } else {
        skip_ = true;
      }
    }
  }
}

bool ListenerWatch::poll(uint64_t now_ms) {
  if (seen_) return true;
  if (now_ms < next_ms_) return false;
  next_ms_ = now_ms + kPollEveryMs;
  char path[256];
  if (!log_path(path, sizeof(path))) return false;
  const int fd = open(path, O_RDONLY);
  if (fd < 0) return false;
  struct stat st;
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    close(fd);
    return false;
  }
  if (st.st_ino != inode_ || static_cast<long>(st.st_size) < offset_) {
    /* A new log: the daemon started again (its log is fresh at each start). */
    inode_ = st.st_ino;
    offset_ = 0;
    partial_ = 0;
    skip_ = false;
  }
  char buf[4096];
  size_t total = 0;
  while (!seen_ && total < kReadMax) {
    const ssize_t n = pread(fd, buf, sizeof(buf), static_cast<off_t>(offset_));
    if (n <= 0) break;
    offset_ += n;
    total += static_cast<size_t>(n);
    scan(buf, static_cast<size_t>(n));
  }
  close(fd);
  return seen_;
}

int signal_group_leftovers(int sig) {
  const pid_t self = getpid();
  if (getpgrp() != self) return 0;
  DIR* dir = opendir("/proc");
  if (!dir) return 0;
  int count = 0;
  while (struct dirent* entry = readdir(dir)) {
    char* end = NULL;
    const long pid = strtol(entry->d_name, &end, 10);
    if (end == entry->d_name || *end || pid <= 0 || pid == self) continue;
    if (group_of(static_cast<pid_t>(pid)) == self && kill(static_cast<pid_t>(pid), sig) == 0)
      ++count;
  }
  closedir(dir);
  return count;
}

}  // namespace aa
