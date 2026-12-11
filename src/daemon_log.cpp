// SPDX-License-Identifier: MPL-2.0
#include "daemon_log.hpp"

#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "daemon_status.hpp"
#include "protocol.hpp"

namespace aa {

namespace {

/* Reads up to `n` bytes at `offset` into buf. */
size_t read_at(int fd, off_t offset, char* buf, size_t n) {
  if (lseek(fd, offset, SEEK_SET) != offset) return 0;
  size_t got = 0;
  while (got < n) {
    const ssize_t r = read(fd, buf + got, n - got);
    if (r <= 0) break;
    got += static_cast<size_t>(r);
  }
  return got;
}

/* Writes buf[0, n) and returns its last byte (or `last` when n is 0). */
char put(const char* buf, size_t n, FILE* out, char last) {
  if (n == 0) return last;
  fwrite(buf, 1, n, out);
  return buf[n - 1];
}

/* The lines of one kind, newest last, in at most `size` bytes: the oldest
 * go when a new one needs their room. */
struct Kept {
  char* buf;
  size_t size, used;

  void add(const char* line, size_t n) {
    if (n + 1 > size) return;
    while (used + n + 1 > size) {  // drop the oldest line
      const char* end = static_cast<const char*>(memchr(buf, '\n', used));
      const size_t gone = end ? static_cast<size_t>(end - buf) + 1 : used;
      memmove(buf, buf + gone, used - gone);
      used -= gone;
    }
    memcpy(buf + used, line, n);
    buf[used + n] = '\n';
    used += n + 1;
  }
};

bool starts(const char* line, size_t n, const char* prefix) {
  const size_t p = strlen(prefix);
  return n >= p && memcmp(line, prefix, p) == 0;
}

/* The volume, the connections and the inputs: every one matters. "[app]":
 * the SDK's audio library in the daemon (nbt-asound.so: the mixer, the output,
 * the audio connection), the only SDK code there. */
bool sound_line(const char* line, size_t n) {
  static const char* const kPrefixes[] = {"[Knob] VOLUME",
                                          "[Volume]",
                                          "[AudioRoute]",
                                          "[BtAudio]",
                                          "[Speech]",
                                          "[A2I]",
                                          "[Main] audio",
                                          "[Browser] conn",
                                          "[Browser] output",
                                          "[Browser] rel",
                                          "[Browser] build",
                                          "[Browser] A2I",
                                          "[Browser] audio",
                                          "[Browser] libasound",
                                          "[Browser] PCM",
                                          "[Browser] device",
                                          "[app] "};
  for (size_t i = 0; i < sizeof(kPrefixes) / sizeof(kPrefixes[0]); ++i) {
    if (starts(line, n, kPrefixes[i])) return true;
  }
  return false;
}

/* The counts the daemon prints every ten seconds while it plays. */
bool count_line(const char* line, size_t n) {
  return starts(line, n, "[Browser] gaps") || starts(line, n, "[Browser] mixer timing") ||
         starts(line, n, "[Browser] media drift") || starts(line, n, "[Browser] blocks") ||
         starts(line, n, "[Feature] underflow");
}

/* The cluster probe's and the KOMBI driver's lines. */
bool cluster_line(const char* line, size_t n) {
  return starts(line, n, "[ClusterProbe]") || starts(line, n, "[KombiNav]") ||
         starts(line, n, "[ClusterAuto]") || starts(line, n, "[SOMEIP]");
}

}  // namespace

bool copy_log_cluster(const char* path, FILE* out) {
  static char cluster[kLogClusterBytes], chunk[16 * 1024], line[1024];
  const int fd = open(path, O_RDONLY);
  if (fd < 0) return false;
  Kept kept = {cluster, sizeof(cluster), 0};
  size_t length = 0;
  for (;;) {
    const ssize_t got = read(fd, chunk, sizeof(chunk));
    if (got <= 0) break;
    for (ssize_t i = 0; i < got; ++i) {
      const char c = chunk[i];
      if (c != '\n') {
        if (length < sizeof(line)) line[length++] = c;
        continue;
      }
      if (cluster_line(line, length)) kept.add(line, length);
      length = 0;
    }
  }
  close(fd);
  if (!kept.used) return false;
  fprintf(out, "---- cluster in %s: the last of it ----\n", path);
  fwrite(cluster, 1, kept.used, out);
  fprintf(out, "---- end of cluster ----\n");
  fflush(out);
  return true;
}

bool copy_log_sound(const char* path, FILE* out) {
  static char sound[kLogSoundBytes], counts[kLogCountBytes], chunk[16 * 1024], line[1024];
  const int fd = open(path, O_RDONLY);
  if (fd < 0) return false;
  Kept kept_sound = {sound, sizeof(sound), 0}, kept_counts = {counts, sizeof(counts), 0};
  size_t length = 0;
  for (;;) {
    const ssize_t got = read(fd, chunk, sizeof(chunk));
    if (got <= 0) break;
    for (ssize_t i = 0; i < got; ++i) {
      const char c = chunk[i];
      if (c != '\n') {
        if (length < sizeof(line)) line[length++] = c;  // cut: its beginning says what it is
        continue;
      }
      if (sound_line(line, length)) {
        kept_sound.add(line, length);
      } else if (count_line(line, length)) {
        kept_counts.add(line, length);
      }
      length = 0;
    }
  }
  close(fd);
  if (!kept_sound.used && !kept_counts.used) return false;
  fprintf(out, "---- sound and volume in %s: the last of each ----\n", path);
  fwrite(sound, 1, kept_sound.used, out);
  if (kept_counts.used) {
    fprintf(out, "---- its last sound counts ----\n");
    fwrite(counts, 1, kept_counts.used, out);
  }
  fprintf(out, "---- end of sound and volume ----\n");
  fflush(out);
  return true;
}

bool copy_log_ends(const char* path, FILE* out, size_t head, size_t tail) {
  static char buf[kLogHeadBytes + kLogTailBytes];
  if (head + tail > sizeof(buf)) return false;
  const int fd = open(path, O_RDONLY);
  if (fd < 0) return false;
  struct stat st;
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    close(fd);
    return false;
  }
  const size_t size = static_cast<size_t>(st.st_size);
  char last = '\n';
  if (size <= head + tail) {
    fprintf(out, "---- %s (%lu bytes) ----\n", path, static_cast<unsigned long>(size));
    last = put(buf, read_at(fd, 0, buf, size), out, last);
  } else {
    fprintf(out, "---- %s (%lu bytes): the first %lu and the last %lu ----\n", path,
            static_cast<unsigned long>(size), static_cast<unsigned long>(head),
            static_cast<unsigned long>(tail));
    /* Whole lines on both sides of the cut. */
    size_t n = read_at(fd, 0, buf, head);
    while (n > 0 && buf[n - 1] != '\n') --n;
    last = put(buf, n, out, last);
    fprintf(out, "---- ... ----\n");
    last = '\n';
    n = read_at(fd, static_cast<off_t>(size - tail), buf, tail);
    size_t skip = 0;
    while (skip < n && buf[skip] != '\n') ++skip;
    if (skip < n) ++skip;
    last = put(buf + skip, n - skip, out, last);
  }
  close(fd);
  fprintf(out, "%s---- end of %s ----\n", last == '\n' ? "" : "\n", path);
  fflush(out);
  return true;
}

void copy_daemon_log() {
  char path[256];
  if (snprintf(path, sizeof(path), "%s/%s", shmem_dir(), kLogFile) >=
      static_cast<int>(sizeof(path)))
    return;
  if (copy_log_ends(path, stdout)) {
    (void)copy_log_sound(path, stdout);
    (void)copy_log_cluster(path, stdout);
  }
}

}  // namespace aa
