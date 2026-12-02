// SPDX-License-Identifier: MPL-2.0
#ifndef AA_TOUCH_RELAY_HPP
#define AA_TOUCH_RELAY_HPP

/* The touch screen from NBT Manager (capabilities `hold` and `touch`, bridge
 * 1.14): the manager takes the car's touch port while iDrive is held for
 * Android Auto and sends each sample here as a frame (the SDK's
 * nbt/touch/input.hpp). The relay writes each frame back as the touch
 * controller's message (NBT Manager's docs/head-unit-interfaces.md, "The touch
 * screen") and sends it over the loopback to the port the daemon binds instead
 * of the car's (NBT_TOUCH_PORT), so the daemon's own scaling and gestures apply
 * as before, and the daemon never takes the car's port itself. */

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include "nbt/touch/input.hpp"

namespace aa {

/* One message in one datagram: a 16-byte header, 12 records of 8 bytes. */
enum { kTouchMessageBytes = 16 + 12 * 8 };

/* The touch controller's message for `frame`'s contacts (none: every finger
 * lifted). `counter` is the stream's rolling counter, `*record` the sequence
 * number of its first record, moved past its last. Returns its size. */
size_t touch_message(const nbt::touch::Frame& frame, uint8_t counter, uint8_t* record,
                     uint8_t out[kTouchMessageBytes]);

class TouchRelay {
 public:
  TouchRelay();
  ~TouchRelay();
  /* A loopback port nothing listens on now, for the daemon; 0 when none. */
  static uint16_t pick_port();
  /* Frames from `touch_fd` (the manager's) to 127.0.0.1:`port`. */
  bool start(int touch_fd, uint16_t port);
  void stop();

 private:
  TouchRelay(const TouchRelay&);
  TouchRelay& operator=(const TouchRelay&);
  static void* entry(void* self);
  void run();

  pthread_t thread_;
  bool running_;
  volatile int stopping_;
  int touch_fd_, out_fd_;
  uint16_t port_;
};

}  // namespace aa

#endif
