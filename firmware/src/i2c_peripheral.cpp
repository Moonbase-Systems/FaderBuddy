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

#include "i2c_peripheral.h"

#include "shared/i2c_data.h"
#include "shared/i2c_frame.h"

static uint8_t frame_reply[I2C_FRAME_MAX];  // reply to the last good request
static uint8_t frame_reply_len = 0;         // 0 = none: nothing yet, or a general call
static uint16_t last_crc = 0;
static uint8_t last_seq = 0;
static bool has_last = false;

static uint8_t plain_reply[2];
static uint8_t plain_reply_len = 0;  // not 0: the next read gets plain_reply

// The three accesses without a frame. They are what a host needs before it knows
// what is on the bus, and they have to look the same on every firmware and in
// the bootloader, or a board could not be recognised and updated any more:
// reading REG_VERSION and REG_FW_VERSION, and REG_ENTER_BOOTLOADER with its
// 32-bit magic. None of them can be a frame: a frame has at least five bytes,
// and as a frame the magic would announce 7 bytes of data that are not there.
// Everything else must be framed. Were plain writes still obeyed, one flipped
// bit could turn a frame into another command, which is what the CRC is for.
static bool plain_access(const uint8_t *data, uint8_t len) {
  if (len == 1 && data[0] == REG_VERSION) {
    plain_reply[0] = I2C_PROTOCOL_VERSION;
    plain_reply_len = 1;
    return true;
  }
  if (len == 1 && data[0] == REG_FW_VERSION) {
    plain_reply[0] = (uint8_t)(FW_VERSION >> 8);
    plain_reply[1] = (uint8_t)(FW_VERSION & 0xFF);
    plain_reply_len = 2;
    return true;
  }
  if (len == 5 && data[0] == REG_ENTER_BOOTLOADER &&
      data[1] == (uint8_t)(ENTER_BOOTLOADER_MAGIC >> 24) &&
      data[2] == (uint8_t)(ENTER_BOOTLOADER_MAGIC >> 16) &&
      data[3] == (uint8_t)(ENTER_BOOTLOADER_MAGIC >> 8) &&
      data[4] == (uint8_t)ENTER_BOOTLOADER_MAGIC) {
    i2c_handle_enter_bootloader();
    return true;
  }
  return false;
}

void i2c_peripheral_receive(uint8_t address_byte, const uint8_t *data, uint8_t len) {
  plain_reply_len = 0;
  if (address_byte != 0 && plain_access(data, len)) return;

  if (!i2c_frame_check(address_byte, data, len)) {
    // The host reads 0xFF and repeats. The last reply is kept: its request may
    // be the one that comes again.
    plain_reply[0] = 0xFF;
    plain_reply_len = 1;
    return;
  }

  const uint8_t type = data[I2C_FRAME_TYPE];
  const uint8_t seq = data[I2C_FRAME_SEQ];
  const uint8_t data_len = data[I2C_FRAME_LEN];
  const uint8_t *crc_bytes = data + I2C_FRAME_DATA + data_len;
  const uint16_t crc = (uint16_t)(crc_bytes[0] << 8 | crc_bytes[1]);
  if (has_last && last_seq == seq && last_crc == crc) return;  // a repeat: done already
  has_last = true;
  last_seq = seq;
  last_crc = crc;

  data += I2C_FRAME_DATA;
  uint8_t *reply = frame_reply + I2C_FRAME_DATA;
  uint8_t reply_type = type | I2C_FRAME_REPLY;
  int8_t result;
  if (type == I2C_FRAME_ECHO) {
    for (uint8_t i = 0; i < data_len; i++) reply[i] = data[i];
    result = data_len;
  } else {
    result = i2c_handle_request(type, data, data_len, reply);
  }
  if (result < 0) {
    reply_type = I2C_FRAME_ERROR;
    reply[0] = -result;
    result = 1;
  }
  frame_reply[I2C_FRAME_TYPE] = reply_type;
  frame_reply[I2C_FRAME_SEQ] = seq;
  frame_reply[I2C_FRAME_LEN] = result;
  // Nobody reads the reply to a general call.
  frame_reply_len = address_byte == 0 ? 0 : i2c_frame_seal(address_byte | 1, frame_reply);
}

const uint8_t *i2c_peripheral_reply(uint8_t &len) {
  if (plain_reply_len == 0 && frame_reply_len != 0) {
    len = frame_reply_len;
    return frame_reply;
  }
  if (plain_reply_len == 0) {
    plain_reply[0] = 0xFF;
    plain_reply_len = 1;
  }
  len = plain_reply_len;
  return plain_reply;
}
