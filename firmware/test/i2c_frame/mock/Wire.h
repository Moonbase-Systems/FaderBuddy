/*
 * Copyright 2026 Scott Bezek
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

// Stand-in for the peripheral side of megaTinyCore's Wire. It keeps what
// matters to the firmware: one buffer for both directions, onReceive only at the
// next bus event after the data, the raw address byte in getIncomingAddress(),
// a NACK on the byte that fills the buffer and on a read with nothing to send.

#pragma once

#include <stdint.h>

#ifndef TWI_BUFFER_LENGTH
#define TWI_BUFFER_LENGTH 70  // as in platformio.ini
#endif

class TwoWire {
 public:
  // For the firmware
  void begin(uint8_t address, bool general_call) { own_ = address; general_call_ = general_call; }
  void onReceive(void (*f)(int)) { on_receive_ = f; }
  void onRequest(void (*f)()) { on_request_ = f; }
  uint8_t getIncomingAddress() const { return incoming_; }
  int read() { return tail_ < head_ ? buffer_[tail_++] : -1; }
  void write(const uint8_t *data, uint8_t len) {
    while (len-- && head_ < TWI_BUFFER_LENGTH) buffer_[head_++] = *data++;
  }

  // For the test: one transfer of the bus. False: no ACK.
  bool bus_write(uint8_t address, const uint8_t *data, uint8_t len);
  bool bus_read(uint8_t address, uint8_t *data, uint8_t len);

 private:
  uint8_t own_ = 0, incoming_ = 0;
  bool general_call_ = false;
  uint8_t buffer_[TWI_BUFFER_LENGTH];
  uint8_t head_ = 0, tail_ = 0;
  void (*on_receive_)(int) = nullptr;
  void (*on_request_)() = nullptr;
};
extern TwoWire Wire;
