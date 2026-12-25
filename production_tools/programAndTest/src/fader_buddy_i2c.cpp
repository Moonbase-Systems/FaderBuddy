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

#include "fader_buddy_i2c.h"

static bool busWrite(void* wire, uint8_t address, const uint8_t* data, uint8_t len) {
  TwoWire* bus = (TwoWire*)wire;
  bus->beginTransmission(address);
  bus->write(data, len);
  return bus->endTransmission() == 0;
}

static bool busRead(void* wire, uint8_t address, uint8_t* data, uint8_t len) {
  TwoWire* bus = (TwoWire*)wire;
  if (bus->requestFrom(address, (size_t)len) != len) {
    return false;
  }
  return bus->readBytes(data, len) == len;
}

FaderBuddyI2C::FaderBuddyI2C(uint8_t address)
    : _address(address), _wire(nullptr), _protocolVersion(0), _frames() {}

void FaderBuddyI2C::begin(TwoWire* wire) {
  _wire = wire;
  _protocolVersion = 0;
  _frames.write = busWrite;
  _frames.read = busRead;
  _frames.context = wire;
  _frames.seq = (uint8_t)esp_random();
}

bool FaderBuddyI2C::readPlain(uint8_t reg, uint8_t* data, uint8_t len) {
  if (_wire == nullptr) {
    return false;
  }
  _wire->beginTransmission(_address);
  _wire->write(reg);
  if (_wire->endTransmission(false) != 0) {
    return false;
  }
  return busRead(_wire, _address, data, len);
}

// The jig swaps boards and firmware under a running program. A v6 fader is sure
// to refuse to talk any other way, so that answer is kept until an access fails.
// v5 has no way to tell, so ask again every time.
bool FaderBuddyI2C::usesFrames(bool& frames) {
  if (_protocolVersion < I2C_PROTOCOL_VERSION_FRAMES &&
      !readPlain(REG_VERSION, &_protocolVersion, 1)) {
    _protocolVersion = 0;
    return false;
  }
  if (_protocolVersion == BL_VERSION_MARKER || _protocolVersion == 0xFF) {
    _protocolVersion = 0;  // no application there
    return false;
  }
  frames = _protocolVersion >= I2C_PROTOCOL_VERSION_FRAMES;
  return true;
}

bool FaderBuddyI2C::readRegister(uint8_t reg, uint8_t* data, uint8_t len) {
  bool frames;
  if (!usesFrames(frames)) {
    return false;
  }
  if (!frames) {
    return readPlain(reg, data, len);
  }
  if (i2c_frame_request(&_frames, _address, I2C_FRAME_REGISTER(reg), nullptr, 0, data, len) != I2C_FRAME_OK) {
    _protocolVersion = 0;
    return false;
  }
  return true;
}

bool FaderBuddyI2C::writeRegister(uint8_t reg, const uint8_t* data, uint8_t len) {
  bool frames;
  if (!usesFrames(frames)) {
    return false;
  }
  if (!frames) {
    _wire->beginTransmission(_address);
    _wire->write(reg);
    if (len != 0) {
      _wire->write(data, len);
    }
    return _wire->endTransmission() == 0;
  }
  if (i2c_frame_request(&_frames, _address, I2C_FRAME_REGISTER(reg), data, len, nullptr, 0) != I2C_FRAME_OK) {
    _protocolVersion = 0;
    return false;
  }
  return true;
}

bool FaderBuddyI2C::readState(uint32_t& state) {
  uint8_t data[4];
  if (!readRegister(REG_STATE, data, 4)) {
    return false;
  }
  state = ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
          ((uint32_t)data[2] << 8) | data[3];
  return true;
}

bool FaderBuddyI2C::readProtocolVersion(uint8_t& version) {
  return readPlain(REG_VERSION, &version, 1);  // the same on every version
}

bool FaderBuddyI2C::readMotorCal(uint8_t out[12]) {
  return readRegister(REG_MOTOR_CAL, out, 12);
}

bool FaderBuddyI2C::writeTargetPosition(uint8_t target) {
  const uint8_t data[] = {0, target};  // layer 0
  return writeRegister(REG_LAYER_TARGET, data, sizeof(data));
}

bool FaderBuddyI2C::readUptime(uint32_t& uptime) {
  uint8_t data[4];
  if (!readRegister(REG_UPTIME, data, 4)) {
    return false;
  }
  uptime = ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) | data[3];
  return true;
}

bool FaderBuddyI2C::readTouchRaw(uint16_t& touchRaw) {
  uint8_t data[2];
  if (!readRegister(REG_TOUCH_RAW, data, 2)) {
    return false;
  }
  touchRaw = ((uint16_t)data[0] << 8) | data[1];
  return true;
}

bool FaderBuddyI2C::readSerialNumber(uint8_t serial[10]) {
  return readRegister(REG_SERIAL, serial, 10);
}

bool FaderBuddyI2C::calibrateTouch() {
  return writeRegister(REG_CAL_TOUCH);
}

bool FaderBuddyI2C::clearError() {
  return writeRegister(REG_CLEAR_ERROR);
}

bool FaderBuddyI2C::selfCalibrate() {
  return writeRegister(REG_SELF_CAL);
}

bool FaderBuddyI2C::readTouchDelta(int16_t& delta) {
  uint8_t data[2];
  if (!readRegister(REG_TOUCH_DELTA, data, 2)) {
    return false;
  }
  // Combine bytes as signed 16-bit value
  delta = (int16_t)(((uint16_t)data[0] << 8) | data[1]);
  return true;
}

bool FaderBuddyI2C::readTouchReference(uint16_t& reference) {
  uint8_t data[2];
  if (!readRegister(REG_TOUCH_REF, data, 2)) {
    return false;
  }
  reference = ((uint16_t)data[0] << 8) | data[1];
  return true;
}

bool FaderBuddyI2C::readTouchRecalCount(uint16_t& recalCount) {
  uint8_t data[2];
  if (!readRegister(REG_TOUCH_RECAL, data, 2)) {
    return false;
  }
  recalCount = ((uint16_t)data[0] << 8) | data[1];
  return true;
}

