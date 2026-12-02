// SPDX-License-Identifier: MPL-2.0
#include "touch_relay.hpp"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "nbt/app/log.hpp"

using nbt::app::log_info;

namespace aa {
namespace {

const unsigned kPollMs = 200;
const uint8_t kContactSize = 8; /* the controller's contact size; unused downstream */

struct sockaddr_in loopback(uint16_t port) {
  struct sockaddr_in where;
  memset(&where, 0, sizeof(where));
  where.sin_family = AF_INET;
  where.sin_port = htons(port);
  where.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  return where;
}

}  // namespace

size_t touch_message(const nbt::touch::Frame& frame, uint8_t counter, uint8_t* record,
                     uint8_t out[kTouchMessageBytes]) {
  memset(out, 0, kTouchMessageBytes);
  /* Header: ident B0 04 80 02, then the length after the first 8 bytes (BE). */
  out[0] = 0xB0;
  out[1] = 0x04;
  out[2] = 0x80;
  out[3] = 0x02;
  out[7] = kTouchMessageBytes - 8;
  /* The stream: the data bytes of records 4..11 (records 0..3 carry none of
   * it): a counter, the contact count, 6 bytes per contact. */
  uint8_t stream[8 * 4];
  memset(stream, 0, sizeof(stream));
  const unsigned count = frame.count <= nbt::touch::kContacts ? frame.count : 0;
  stream[0] = counter;
  stream[1] = static_cast<uint8_t>(count);
  for (unsigned i = 0; i < count; ++i) {
    const nbt::touch::Contact& c = frame.contacts[i];
    uint8_t* p = stream + 2 + 6 * i;
    p[0] = static_cast<uint8_t>(c.x >> 8);
    p[1] = static_cast<uint8_t>(c.x);
    p[2] = static_cast<uint8_t>(c.y >> 8);
    p[3] = static_cast<uint8_t>(c.y);
    p[4] = kContactSize;
    p[5] = static_cast<uint8_t>((c.state & 0x0F) << 4 | (c.id & 0x0F));
  }
  for (unsigned r = 0; r < 12; ++r) {
    uint8_t* rec = out + 16 + 8 * r;
    /* 00, type (C5 starts a message, C3 ends it, C1 between), 40, sequence. */
    rec[1] = r == 0 ? 0xC5 : r == 11 ? 0xC3 : 0xC1;
    rec[2] = 0x40;
    rec[3] = (*record)++;
    if (r >= 4) memcpy(rec + 4, stream + 4 * (r - 4), 4);
  }
  return kTouchMessageBytes;
}

TouchRelay::TouchRelay()
    : thread_(), running_(false), stopping_(0), touch_fd_(-1), out_fd_(-1), port_(0) {}

TouchRelay::~TouchRelay() { stop(); }

uint16_t TouchRelay::pick_port() {
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return 0;
  struct sockaddr_in where = loopback(0);
  socklen_t size = sizeof(where);
  uint16_t port = 0;
  if (bind(fd, reinterpret_cast<struct sockaddr*>(&where), sizeof(where)) == 0 &&
      getsockname(fd, reinterpret_cast<struct sockaddr*>(&where), &size) == 0) {
    port = ntohs(where.sin_port);
  }
  close(fd);
  return port;
}

bool TouchRelay::start(int touch_fd, uint16_t port) {
  stop();
  if (touch_fd < 0 || !port) return false;
  out_fd_ = socket(AF_INET, SOCK_DGRAM, 0);
  if (out_fd_ < 0) return false;
  (void)fcntl(out_fd_, F_SETFD, FD_CLOEXEC);
  touch_fd_ = touch_fd;
  port_ = port;
  stopping_ = 0;
  running_ = pthread_create(&thread_, NULL, &TouchRelay::entry, this) == 0;
  if (!running_) {
    close(out_fd_);
    out_fd_ = -1;
  }
  return running_;
}

void TouchRelay::stop() {
  if (running_) {
    stopping_ = 1;
    pthread_join(thread_, NULL);
    running_ = false;
  }
  if (out_fd_ >= 0) close(out_fd_);
  out_fd_ = -1;
}

void* TouchRelay::entry(void* self) {
  static_cast<TouchRelay*>(self)->run();
  return NULL;
}

void TouchRelay::run() {
  const struct sockaddr_in to = loopback(port_);
  uint8_t counter = 0, record = 0;
  uint32_t last = 0;
  bool have_last = false;
  unsigned frames = 0;
  while (!stopping_) {
    struct pollfd ready = {touch_fd_, POLLIN, 0};
    if (poll(&ready, 1, kPollMs) <= 0) continue;
    uint8_t bytes[nbt::touch::kMaxBytes + 1];
    const ssize_t n = recv(touch_fd_, bytes, sizeof(bytes), 0);
    if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
      log_info("touch: the manager's channel failed (errno %d)", errno);
      return;
    }
    nbt::touch::Frame frame;
    if (n <= 0 || !nbt::touch::decode(bytes, static_cast<size_t>(n), frame)) continue;
    uint8_t message[kTouchMessageBytes];
    /* A frame lost on the way: every finger lifted first, as a lost message
     * from the controller would end the gesture. */
    if (have_last && frame.sequence != last + 1 && frame.count) {
      nbt::touch::Frame none = frame;
      none.count = 0;
      counter = static_cast<uint8_t>(counter + 0x40);
      (void)sendto(out_fd_, message, touch_message(none, counter, &record, message), 0,
                   reinterpret_cast<const struct sockaddr*>(&to), sizeof(to));
    }
    have_last = true;
    last = frame.sequence;
    counter = static_cast<uint8_t>(counter + 0x40);
    const size_t size = touch_message(frame, counter, &record, message);
    /* Nobody on the port (the daemon gave the screen back): dropped. */
    (void)sendto(out_fd_, message, size, 0, reinterpret_cast<const struct sockaddr*>(&to),
                 sizeof(to));
    if (++frames == 1) log_info("touch: first frame from the manager relayed to the daemon");
  }
}

}  // namespace aa
