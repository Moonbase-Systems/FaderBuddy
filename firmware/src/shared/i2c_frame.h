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

/*
 * FaderBuddy I2C frames (protocol v6) - see "Frames" in i2c_data.h for the types.
 *
 * Shared between the application firmware and every C/C++ host. The layout is
 * the one of the Moonbase Commander buses, so one host-side library can talk to
 * the faders and to the other modules:
 *
 *   request, written by the host:  type, seq, len, data[len], CRC high, CRC low
 *   reply, read by the host:       the same layout, filled up with 0xFF
 *
 * The CRC is CRC-16/CCITT-FALSE over the address byte as it is on the wire
 * (address << 1 | R/W) followed by the frame without its CRC. The address is in
 * it so that a frame for another device never passes, and the R/W bit so that a
 * request that is read back is not taken for a reply.
 *
 * A host that gets no good reply writes the very same bytes again, up to
 * I2C_FRAME_TRIES times. A fader that has already done the request does not do it
 * again and answers with the same reply, so repeating is safe for every request.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "bootloader_protocol.h"

#define I2C_FRAME_MAX_DATA (64)
#define I2C_FRAME_OVERHEAD (5)
#define I2C_FRAME_MAX (I2C_FRAME_MAX_DATA + I2C_FRAME_OVERHEAD)
#define I2C_FRAME_TRIES (3)

// Byte offsets
#define I2C_FRAME_TYPE (0)
#define I2C_FRAME_SEQ (1)
#define I2C_FRAME_LEN (2)
#define I2C_FRAME_DATA (3)

// Requests that every device on these buses knows
#define I2C_FRAME_STOP (0x01)  // motor off, no data; also as a general call
#define I2C_FRAME_ECHO (0x02)  // returns its data, for measuring the bus

#define I2C_FRAME_REPLY (0x80)  // a reply has the type of its request with this bit
#define I2C_FRAME_ERROR (0xFF)  // reply with one byte: why the fader refused

// Reasons in an I2C_FRAME_ERROR reply
#define I2C_FRAME_ERR_UNKNOWN (1)  // no such request
#define I2C_FRAME_ERR_LENGTH (2)   // the request does not take this many bytes
#define I2C_FRAME_ERR_STATE (4)    // not now: the user holds the fader, or it has an error
#define I2C_FRAME_ERR_VALUE (5)    // a value is out of range

// The requests of the fader itself are the registers of i2c_data.h. Types below
// 0x10 are common to all devices and bit 7 marks a reply, so the registers move
// up by 0x10, and the debug registers (0xF0...) drop bit 7.
#define I2C_FRAME_REGISTER(reg) \
  ((uint8_t)((reg) >= 0xF0 ? (reg) & 0x7F : (reg) + 0x10))

static inline uint16_t i2c_frame_crc(uint8_t address_byte, const uint8_t *bytes, uint8_t len) {
  uint16_t crc = bl_crc16_update(BL_CRC16_INIT, address_byte);
  while (len--) crc = bl_crc16_update(crc, *bytes++);
  return crc;
}

// Append the CRC to a frame whose type, seq, len and data are already in place.
// Returns the length of the whole frame. address_byte is address << 1 | R/W.
static inline uint8_t i2c_frame_seal(uint8_t address_byte, uint8_t *frame) {
  uint8_t body = I2C_FRAME_DATA + frame[I2C_FRAME_LEN];
  uint16_t crc = i2c_frame_crc(address_byte, frame, body);
  frame[body] = (uint8_t)(crc >> 8);
  frame[body + 1] = (uint8_t)crc;
  return body + 2;
}

// False: wrong length or CRC. Bytes after the frame are ignored.
static inline bool i2c_frame_check(uint8_t address_byte, const uint8_t *frame, uint8_t len) {
  if (len < I2C_FRAME_OVERHEAD || frame[I2C_FRAME_LEN] > I2C_FRAME_MAX_DATA ||
      len < frame[I2C_FRAME_LEN] + I2C_FRAME_OVERHEAD) {
    return false;
  }
  uint8_t body = I2C_FRAME_DATA + frame[I2C_FRAME_LEN];
  uint16_t crc = i2c_frame_crc(address_byte, frame, body);
  return frame[body] == (uint8_t)(crc >> 8) && frame[body + 1] == (uint8_t)crc;
}

// ---------------------------------------------------------------------------
// Host side
// ---------------------------------------------------------------------------

typedef struct {
  // One I2C transfer each, with START and STOP. False: no ACK or a bus error.
  bool (*write)(void *context, uint8_t address, const uint8_t *data, uint8_t len);
  bool (*read)(void *context, uint8_t address, uint8_t *data, uint8_t len);
  void *context;
  // Start with a random value: after a restart of the host, a fader could still
  // hold the reply to an equal request from before it.
  uint8_t seq;
  // Statistics. rejected: replies with a wrong length or CRC, or of another
  // request. failed: requests given up after I2C_FRAME_TRIES.
  uint32_t sent, repeated, nacks, rejected, failed;
} I2cFrameHost;

typedef enum {
  I2C_FRAME_OK = 0,
  I2C_FRAME_FAILED,   // no good reply in I2C_FRAME_TRIES
  I2C_FRAME_REFUSED,  // the fader answered I2C_FRAME_ERROR, the reason is in out[0]
} I2cFrameResult;

// Send one request and read its reply. out needs room for at least one byte
// (the reason of a refusal), also when out_len is 0; NULL if nobody asks.
static inline I2cFrameResult i2c_frame_request(I2cFrameHost *host, uint8_t address, uint8_t type,
                                               const uint8_t *data, uint8_t len, uint8_t *out,
                                               uint8_t out_len) {
  if (len > I2C_FRAME_MAX_DATA || out_len > I2C_FRAME_MAX_DATA) return I2C_FRAME_FAILED;
  uint8_t request[I2C_FRAME_MAX];
  request[I2C_FRAME_TYPE] = type;
  request[I2C_FRAME_SEQ] = host->seq++;
  request[I2C_FRAME_LEN] = len;
  if (len != 0) memcpy(request + I2C_FRAME_DATA, data, len);
  const uint8_t request_len = i2c_frame_seal((uint8_t)(address << 1), request);

  // A refusal has one byte of data, so even an empty reply is read with room for it.
  const uint8_t reply_len = (uint8_t)((out_len != 0 ? out_len : 1) + I2C_FRAME_OVERHEAD);
  uint8_t reply[I2C_FRAME_MAX];

  for (uint8_t attempt = 0; attempt < I2C_FRAME_TRIES; attempt++) {
    host->sent++;
    if (attempt != 0) host->repeated++;
    if (!host->write(host->context, address, request, request_len) ||
        !host->read(host->context, address, reply, reply_len)) {
      host->nacks++;
      continue;
    }
    if (i2c_frame_check((uint8_t)(address << 1 | 1), reply, reply_len) &&
        reply[I2C_FRAME_SEQ] == request[I2C_FRAME_SEQ]) {
      if (reply[I2C_FRAME_TYPE] == I2C_FRAME_ERROR && reply[I2C_FRAME_LEN] == 1) {
        if (out != NULL) out[0] = reply[I2C_FRAME_DATA];
        return I2C_FRAME_REFUSED;
      }
      if (reply[I2C_FRAME_TYPE] == (type | I2C_FRAME_REPLY) && reply[I2C_FRAME_LEN] == out_len) {
        if (out_len != 0) memcpy(out, reply + I2C_FRAME_DATA, out_len);
        return I2C_FRAME_OK;
      }
    }
    host->rejected++;
  }
  host->failed++;
  return I2C_FRAME_FAILED;
}
