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

// The fader's side of the I2C frames: checks a request, has it done once, and
// keeps the reply for a repeat. Knows nothing of the hardware, so the tests in
// firmware/test/i2c_frame run this very code on a computer.
//
// Everything here runs in the TWI interrupt.

#pragma once

#include <stdint.h>

// Do one register request. `type` is the type of the frame. Writes the data of
// the reply to `reply` and returns its length, or -I2C_FRAME_ERR_* to refuse.
// Called once per request, also when the host repeats it. ECHO never gets here.
int8_t i2c_handle_request(uint8_t type, const uint8_t *data, uint8_t len, uint8_t *reply);

// The host has written the exact magic payload to REG_ENTER_BOOTLOADER.
void i2c_handle_enter_bootloader();

// The bytes of one write transfer. address_byte is the one from the wire:
// address << 1, or 0 for a general call.
void i2c_peripheral_receive(uint8_t address_byte, const uint8_t *data, uint8_t len);

// What a read transfer gets. Never empty; the bus reads 0xFF after the last byte.
const uint8_t *i2c_peripheral_reply(uint8_t &len);
