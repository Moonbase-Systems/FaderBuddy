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

#pragma once

#include <Arduino.h>
#include <Wire.h>
#include "i2c_data.h"
#include "i2c_frame.h"

#define FADER_BUDDY_I2C_ADDR 0x20  // Motor fader I2C base address (see firmware/src/main.cpp)

class FaderBuddyI2C {
public:
  FaderBuddyI2C(uint8_t address = FADER_BUDDY_I2C_ADDR);

  // Initialization
  void begin(TwoWire* wire);

  // Protocol functions
  bool readState(uint32_t& state);
  bool readProtocolVersion(uint8_t& version);
  bool writeTargetPosition(uint8_t target);  // Writes to layer 0
  bool readUptime(uint32_t& uptime);
  bool readTouchRaw(uint16_t& touchRaw);
  bool readSerialNumber(uint8_t serial[10]);  // Read 10-byte serial number
  bool readTouchDelta(int16_t& delta);
  bool readTouchReference(uint16_t& reference);
  bool readTouchRecalCount(uint16_t& recalCount);
  // REG_MOTOR_CAL: 12 read-only bytes of per-unit motor characterisation (see
  // firmware/src/motor_cal.h MotorCalData, plus the derived velocity floor and
  // deadband the control law ended up running).
  bool readMotorCal(uint8_t out[12]);
  bool calibrateTouch();
  bool clearError();
  bool selfCalibrate();

  // Any register, as a frame with a CRC from protocol v6 on and as plain bytes on
  // v5. data of a write is what follows the register: the layer and/or the value.
  bool readRegister(uint8_t reg, uint8_t* data, uint8_t len);
  bool writeRegister(uint8_t reg, const uint8_t* data = nullptr, uint8_t len = 0);

private:
  uint8_t _address;
  TwoWire* _wire;
  uint8_t _protocolVersion;  // 0: not known, ask before the next access
  I2cFrameHost _frames;

  bool usesFrames(bool& frames);
  bool readPlain(uint8_t reg, uint8_t* data, uint8_t len);
};
