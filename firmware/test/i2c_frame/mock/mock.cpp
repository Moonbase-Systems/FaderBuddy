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

#include "Arduino.h"
#include "Wire.h"

uint32_t mock_us = 0;
void (*mock_interrupt)() = nullptr;
MockVport VPORTA, VPORTB, VPORTC = {0, 0, 0x07};  // no address jumper: 0x20
MockPort PORTC;
MockTca TCA0;
MockAdc ADC1;
MockSigrow SIGROW = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA};
MockRstctrl RSTCTRL;
TwoWire Wire;

MockAdc::Result::operator uint16_t() const {
  ADC1.INTFLAGS = 0;
  return value;
}

bool TwoWire::bus_write(uint8_t address, const uint8_t *data, uint8_t len) {
  if (address != own_ && !(general_call_ && address == 0)) return false;
  incoming_ = address << 1;
  head_ = tail_ = 0;
  bool ack = true;
  for (uint8_t i = 0; i < len && ack; i++) {
    buffer_[head_++] = data[i];
    ack = head_ < TWI_BUFFER_LENGTH;
  }
  if (head_ != 0) on_receive_(head_);
  head_ = tail_ = 0;
  return ack;
}

bool TwoWire::bus_read(uint8_t address, uint8_t *data, uint8_t len) {
  if (address != own_) return false;
  incoming_ = address << 1 | 1;
  head_ = tail_ = 0;
  on_request_();
  if (head_ == 0) return false;
  for (uint8_t i = 0; i < len; i++) data[i] = i < head_ ? buffer_[i] : 0xFF;
  return true;
}
