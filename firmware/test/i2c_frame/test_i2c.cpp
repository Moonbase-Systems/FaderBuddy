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

// The application firmware against the host side of shared/i2c_frame.h, over a
// bus with faults, and against frames of another implementation (vectors.txt).

#include <Arduino.h>
#include <Wire.h>

#include <stdio.h>

#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "shared/i2c_data.h"
#include "shared/i2c_frame.h"

#define CHECK(condition)                                          \
  do {                                                            \
    if (!(condition)) {                                           \
      printf("%s:%d: %s\n", __FILE__, __LINE__, #condition);      \
      exit(1);                                                    \
    }                                                             \
  } while (0)

#define ADDRESS 0x20

// From main.cpp
void setup();
void loop();
extern int16_t motor_drive_value;
extern uint16_t touch_recal_count;
extern uint16_t input_calib_min, input_calib_max;
extern volatile uint8_t layer_restore_positions[8];
extern volatile uint8_t layer_speeds[8];
extern volatile uint16_t layer_haptic_configs[8];
extern volatile bool i2c_enter_bootloader_request;
extern volatile bool i2c_clear_error_request;
extern volatile bool i2c_self_cal_request;

// ---------------------------------------------------------------------------
// The fader's mechanics: a carriage that follows the drive between two ends
// ---------------------------------------------------------------------------
static float carriage = 512;  // ADC counts
static bool jammed = false;

static void run_us(uint32_t us) {
  for (uint32_t t = 0; t < us; t += 100) {
    mock_us += 100;
    if (!jammed) carriage += motor_drive_value * 20.0f * 100e-6f;
    if (carriage < 3) carriage = 3;
    if (carriage > 1020) carriage = 1020;
    ADC1.RES.value = (uint16_t)(carriage * 2);
    ADC1.INTFLAGS = ADC_RESRDY_bm;
    loop();
  }
}
static void run_ms(uint32_t ms) { run_us(ms * 1000); }

// ---------------------------------------------------------------------------
// The bus
// ---------------------------------------------------------------------------
static struct {
  uint32_t random = 0x4D42;
  uint32_t flip_per_mille = 0;  // transfers with damaged bytes
  uint32_t lose_per_mille = 0;  // transfers without ACK
  uint32_t damaged = 0;
  int damage_write = 0;  // number of the write to damage, counted down; 0 = none
  int damage_read = 0;
  int lose_write = 0;
  int lose_read = 0;
} wire;

static uint32_t next_random() {
  wire.random ^= wire.random << 13;
  wire.random ^= wire.random >> 17;
  wire.random ^= wire.random << 5;
  return wire.random;
}

static bool count_down(int &planned) { return planned > 0 && --planned == 0; }

static void noise(uint8_t *bytes, uint8_t len, int &planned) {
  const bool now = count_down(planned);
  if (!now && next_random() % 1000 >= wire.flip_per_mille) return;
  wire.damaged++;
  // One bit when planned, so it cannot flip back, and not in the 0xFF that a host
  // may read behind a frame.
  for (uint32_t flips = now ? 1 : 1 + next_random() % 4; flips != 0; flips--) {
    const uint32_t bit = next_random() % ((now ? I2C_FRAME_OVERHEAD : len) * 8u);
    bytes[bit / 8] ^= (uint8_t)(1u << bit % 8);
  }
}

static bool wire_write(void *, uint8_t address, const uint8_t *data, uint8_t len) {
  if (count_down(wire.lose_write) || next_random() % 1000 < wire.lose_per_mille) return false;
  uint8_t bytes[I2C_FRAME_MAX];
  memcpy(bytes, data, len);
  noise(bytes, len, wire.damage_write);
  return Wire.bus_write(address, bytes, len);
}

static bool wire_read(void *, uint8_t address, uint8_t *data, uint8_t len) {
  if (count_down(wire.lose_read) || next_random() % 1000 < wire.lose_per_mille) return false;
  if (!Wire.bus_read(address, data, len)) return false;
  noise(data, len, wire.damage_read);
  return true;
}

static I2cFrameHost host = {wire_write, wire_read, nullptr, 250, 0, 0, 0, 0, 0};

static I2cFrameResult request(uint8_t type, std::vector<uint8_t> data, uint8_t *out, uint8_t out_len) {
  return i2c_frame_request(&host, ADDRESS, type, data.data(), (uint8_t)data.size(), out, out_len);
}

static uint32_t read_register(uint8_t reg, uint8_t len, std::vector<uint8_t> data = {}) {
  uint8_t out[4];
  CHECK(request(I2C_FRAME_REGISTER(reg), data, out, len) == I2C_FRAME_OK);
  uint32_t value = 0;
  for (uint8_t i = 0; i < len; i++) value = value << 8 | out[i];
  return value;
}

static void write_register(uint8_t reg, std::vector<uint8_t> data = {}) {
  CHECK(request(I2C_FRAME_REGISTER(reg), data, nullptr, 0) == I2C_FRAME_OK);
}

static uint8_t refusal(uint8_t type, std::vector<uint8_t> data) {
  uint8_t reason = 0;
  CHECK(request(type, data, &reason, 0) == I2C_FRAME_REFUSED);
  return reason;
}

static uint8_t mode() {
  return (read_register(REG_STATE, 4) & STATE_MODE_bm) >> STATE_MODE_bp;
}

static std::vector<uint8_t> sealed(uint8_t address, std::vector<uint8_t> head) {
  head.resize(I2C_FRAME_MAX);
  head.resize(i2c_frame_seal((uint8_t)(address << 1), head.data()));
  return head;
}

// ---------------------------------------------------------------------------

static void test_frame() {
  uint16_t crc = BL_CRC16_INIT;
  for (const char *c = "123456789"; *c; c++) crc = bl_crc16_update(crc, *c);
  CHECK(crc == 0x29B1);

  auto frame = sealed(ADDRESS, {0x11, 7, 3, 4, 5, 6});
  const uint8_t len = (uint8_t)frame.size();
  CHECK(len == 8 && i2c_frame_check(ADDRESS << 1, frame.data(), len));
  CHECK(!i2c_frame_check((ADDRESS + 1) << 1, frame.data(), len));  // for another device
  CHECK(!i2c_frame_check(ADDRESS << 1 | 1, frame.data(), len));    // a request is not a reply
  CHECK(!i2c_frame_check(ADDRESS << 1, frame.data(), len - 1));
  for (int bit = 0; bit < 64; bit++) {
    frame[bit / 8] ^= 1 << bit % 8;
    CHECK(!i2c_frame_check(ADDRESS << 1, frame.data(), len));
    frame[bit / 8] ^= 1 << bit % 8;
  }
  // A line that is stuck is never a frame, at any address.
  for (int value : {0x00, 0xFF}) {
    const std::vector<uint8_t> stuck(I2C_FRAME_MAX, value);
    for (int address = 0; address < 256; address++) CHECK(!i2c_frame_check(address, stuck.data(), I2C_FRAME_MAX));
  }
}

static void test_registers() {
  uint8_t out[I2C_FRAME_MAX_DATA];
  CHECK(read_register(REG_VERSION, 1) == I2C_PROTOCOL_VERSION);
  CHECK(read_register(REG_FW_VERSION, 2) == FW_VERSION);
  CHECK(read_register(REG_UPTIME, 4) == millis());
  CHECK(request(I2C_FRAME_REGISTER(REG_SERIAL), {}, out, 10) == I2C_FRAME_OK);
  CHECK(memcmp(out, &SIGROW, 10) == 0);
  CHECK(request(I2C_FRAME_REGISTER(REG_MOTOR_CAL), {}, out, 12) == I2C_FRAME_OK);
  CHECK(out[0] == 0 && out[9] == (560 >> 8) && out[10] == (560 & 0xFF) && out[11] == 8);

  // Every layer keeps its own values
  for (uint8_t layer = 1; layer < 8; layer++) {
    write_register(REG_LAYER_TARGET, {layer, (uint8_t)(layer * 10), (uint8_t)(layer * 20)});
    write_register(REG_LAYER_HAPTIC_CONFIG, {layer, 0x01, (uint8_t)(0x81 + (layer << 3))});
    run_ms(1);
  }
  for (uint8_t layer = 1; layer < 8; layer++) {
    CHECK(read_register(REG_LAYER_TARGET, 1, {layer}) == layer * 10u);
    CHECK(layer_speeds[layer] == layer * 20);
    CHECK(read_register(REG_LAYER_HAPTIC_CONFIG, 2, {layer}) == 0x0181u + (layer << 3));
  }
  // Without the speed byte the speed stays
  write_register(REG_LAYER_TARGET, {3, 200});
  run_ms(1);
  CHECK(layer_restore_positions[3] == 200 && layer_speeds[3] == 60);

  for (uint8_t len : {0, 1, I2C_FRAME_MAX_DATA}) {
    std::vector<uint8_t> data(len);
    for (auto &b : data) b = next_random();
    CHECK(request(I2C_FRAME_ECHO, data, out, len) == I2C_FRAME_OK);
    CHECK(len == 0 || memcmp(out, data.data(), len) == 0);
  }

  // Refused, and nothing changes
  CHECK(refusal(0x03, {}) == I2C_FRAME_ERR_UNKNOWN);
  CHECK(refusal(0x7E, {}) == I2C_FRAME_ERR_UNKNOWN);
  CHECK(refusal(I2C_FRAME_REGISTER(0x02), {}) == I2C_FRAME_ERR_UNKNOWN);
  CHECK(refusal(0x7E, {1, 2, 3}) == I2C_FRAME_ERR_UNKNOWN);
  CHECK(refusal(I2C_FRAME_REGISTER(REG_ENTER_BOOTLOADER), {0xB0, 0x07, 0x10, 0x53}) == I2C_FRAME_ERR_UNKNOWN);
  CHECK(refusal(I2C_FRAME_REGISTER(REG_DEBUG_DRIVE), {}) == I2C_FRAME_ERR_UNKNOWN);
  CHECK(refusal(I2C_FRAME_STOP, {1}) == I2C_FRAME_ERR_LENGTH);
  CHECK(refusal(I2C_FRAME_REGISTER(REG_STATE), {1}) == I2C_FRAME_ERR_LENGTH);
  CHECK(refusal(I2C_FRAME_REGISTER(REG_SELF_CAL), {0}) == I2C_FRAME_ERR_LENGTH);
  CHECK(refusal(I2C_FRAME_REGISTER(REG_LAYER_TARGET), {}) == I2C_FRAME_ERR_LENGTH);
  CHECK(refusal(I2C_FRAME_REGISTER(REG_LAYER_TARGET), {1, 2, 3, 4}) == I2C_FRAME_ERR_LENGTH);
  CHECK(refusal(I2C_FRAME_REGISTER(REG_LAYER_HAPTIC_CONFIG), {1, 2}) == I2C_FRAME_ERR_LENGTH);
  CHECK(refusal(I2C_FRAME_REGISTER(REG_LAYER_TARGET), {8, 2}) == I2C_FRAME_ERR_VALUE);
  CHECK(refusal(I2C_FRAME_REGISTER(REG_ACTIVE_LAYER), {8}) == I2C_FRAME_ERR_VALUE);
  CHECK(refusal(I2C_FRAME_REGISTER(REG_CLEAR_ERROR), {0}) == I2C_FRAME_ERR_LENGTH);
  CHECK(refusal(I2C_FRAME_REGISTER(REG_ACTIVE_LAYER), {1, 1}) == I2C_FRAME_ERR_LENGTH);
  CHECK(!i2c_self_cal_request && !i2c_clear_error_request);
  run_ms(1);
  CHECK(layer_restore_positions[1] == 10 && read_register(REG_ACTIVE_LAYER, 1) == 0);
  CHECK(host.repeated == 0 && host.rejected == 0);
}

// What a host may do without a frame, and what it no longer may.
static void test_plain() {
  uint8_t out[4];
  const uint8_t version = REG_VERSION, fw_version = REG_FW_VERSION, state = REG_STATE;
  CHECK(Wire.bus_write(ADDRESS, &version, 1) && Wire.bus_read(ADDRESS, out, 2));
  CHECK(out[0] == I2C_PROTOCOL_VERSION && out[1] == 0xFF);
  CHECK(Wire.bus_write(ADDRESS, &fw_version, 1) && Wire.bus_read(ADDRESS, out, 2));
  CHECK((out[0] << 8 | out[1]) == FW_VERSION);
  CHECK(Wire.bus_write(ADDRESS, &state, 1) && Wire.bus_read(ADDRESS, out, 4));
  CHECK(out[0] == 0xFF && out[1] == 0xFF && out[2] == 0xFF && out[3] == 0xFF);

  // Protocol 5 writes do nothing
  const uint8_t self_cal[] = {REG_SELF_CAL}, clear[] = {REG_CLEAR_ERROR};
  const uint8_t target[] = {REG_LAYER_TARGET, 1, 99, 255};
  const uint8_t before = layer_restore_positions[1];
  Wire.bus_write(ADDRESS, self_cal, 1);
  Wire.bus_write(ADDRESS, clear, 1);
  Wire.bus_write(ADDRESS, target, 4);
  CHECK(!i2c_self_cal_request && !i2c_clear_error_request);
  run_ms(1);
  CHECK(before != 99 && layer_restore_positions[1] == before);

  // The bootloader needs every bit of its magic, and its own address
  uint8_t enter[] = {REG_ENTER_BOOTLOADER, 0xB0, 0x07, 0x10, 0x53, 0x00};
  for (int bit = 0; bit < 40; bit++) {
    enter[bit / 8] ^= 1 << bit % 8;
    Wire.bus_write(ADDRESS, enter, 5);
    enter[bit / 8] ^= 1 << bit % 8;
  }
  Wire.bus_write(ADDRESS, enter, 4);
  Wire.bus_write(ADDRESS, enter, 6);
  Wire.bus_write(0x00, enter, 5);
  CHECK(!i2c_enter_bootloader_request);
  Wire.bus_write(ADDRESS, enter, 5);
  CHECK(i2c_enter_bootloader_request);
  i2c_enter_bootloader_request = false;  // the computer has no bootloader
}

// Damaged and lost transfers, one by one. SELF_CAL shows whether a request was
// done: the test clears the flag, so a second time would set it again.
static void test_done_once() {
  uint8_t out[1];
  const uint8_t type = I2C_FRAME_REGISTER(REG_SELF_CAL);
  const auto once = [&](uint32_t repeats) {
    const uint32_t before = host.repeated;
    i2c_self_cal_request = false;
    CHECK(request(type, {}, out, 0) == I2C_FRAME_OK);
    CHECK(i2c_self_cal_request && host.repeated - before == repeats);
    i2c_self_cal_request = false;
  };
  once(0);
  wire.damage_write = 1;  // never reaches the fader
  once(1);
  wire.lose_write = 1;
  once(1);
  wire.damage_read = 1;  // done, but the host cannot know
  once(1);
  wire.lose_read = 1;
  once(1);

  // Done, reply damaged, repeat damaged: the third one must only answer.
  const auto frame = sealed(ADDRESS, {type, 77, 0});
  auto damaged = frame;
  damaged[1] ^= 0x10;
  uint8_t first[6], third[6];
  Wire.bus_write(ADDRESS, frame.data(), 5);
  Wire.bus_read(ADDRESS, first, 6);
  CHECK(i2c_self_cal_request);
  i2c_self_cal_request = false;
  Wire.bus_write(ADDRESS, damaged.data(), 5);
  Wire.bus_read(ADDRESS, third, 6);
  for (uint8_t b : third) CHECK(b == 0xFF);
  Wire.bus_write(ADDRESS, frame.data(), 5);
  Wire.bus_read(ADDRESS, third, 6);
  CHECK(!i2c_self_cal_request && memcmp(first, third, 6) == 0);
  // The version probe in between changes nothing either.
  const uint8_t version = REG_VERSION;
  Wire.bus_write(ADDRESS, &version, 1);
  Wire.bus_write(ADDRESS, frame.data(), 5);
  CHECK(!i2c_self_cal_request);
  // The same request with the next number is a new one.
  const auto next = sealed(ADDRESS, {type, 78, 0});
  Wire.bus_write(ADDRESS, next.data(), 5);
  CHECK(i2c_self_cal_request);
  i2c_self_cal_request = false;

  // Three bad tries, then the host gives up.
  const uint32_t failed = host.failed;
  wire.flip_per_mille = 1000;
  wire.random = 1;
  CHECK(request(type, {}, out, 0) == I2C_FRAME_FAILED && host.failed == failed + 1);
  wire.flip_per_mille = 0;
  i2c_self_cal_request = false;
}

static uint32_t general_call_stops() {
  const auto frame = sealed(0x00, {I2C_FRAME_STOP, host.seq++, 0});
  uint32_t acks = 0;
  for (int i = 0; i < I2C_FRAME_TRIES; i++) acks += Wire.bus_write(0x00, frame.data(), 5);
  return acks;
}

static void test_stop() {
  // A move without a stop, for comparison
  carriage = 512;
  run_ms(1500);
  write_register(REG_LAYER_TARGET, {0, 230, 255});
  run_ms(50);
  CHECK(motor_drive_value != 0 && mode() == MODE_REMOTE_MOVEMENT_IN_PROGRESS);
  run_ms(1500);
  CHECK(mode() == MODE_INPUT_IDLE && carriage > 880 && carriage < 950);

  const auto stays_off = [] {
    for (int i = 0; i < 3000; i++) {
      run_ms(1);
      CHECK(motor_drive_value == 0);
    }
    CHECK(mode() == MODE_INPUT_IDLE);
  };
  const auto nonce = [] { return read_register(REG_STATE, 4) & STATE_POSITION_NONCE_bm; };

  // In the middle of a move, to the fader and as a general call
  for (bool everybody : {false, true}) {
    const uint32_t before = nonce();
    write_register(REG_LAYER_TARGET, {0, (uint8_t)(everybody ? 250 : 20), 255});
    run_ms(60);
    CHECK(motor_drive_value != 0);
    const float at = carriage;
    if (everybody) {
      CHECK(general_call_stops() == I2C_FRAME_TRIES);
      uint8_t out[6];
      Wire.bus_read(ADDRESS, out, 6);
      for (uint8_t b : out) CHECK(b == 0xFF);  // nobody answers a general call
    } else {
      CHECK(request(I2C_FRAME_STOP, {}, nullptr, 0) == I2C_FRAME_OK);
    }
    run_us(600);  // one control tick
    CHECK(motor_drive_value == 0);
    stays_off();
    CHECK(fabsf(carriage - at) < 5);
    CHECK(nonce() == before);  // not reported as a move by hand
  }

  // A move that waits in the queue is forgotten, one after the stop is not
  write_register(REG_LAYER_TARGET, {0, 128, 255});
  CHECK(request(I2C_FRAME_STOP, {}, nullptr, 0) == I2C_FRAME_OK);
  stays_off();
  CHECK(request(I2C_FRAME_STOP, {}, nullptr, 0) == I2C_FRAME_OK);
  write_register(REG_LAYER_TARGET, {0, 128, 255});
  run_ms(1500);
  CHECK(carriage > 480 && carriage < 570);

  // Self-calibration
  write_register(REG_SELF_CAL);
  run_ms(100);
  CHECK(motor_drive_value != 0 && mode() == MODE_SELF_CALIBRATION);
  CHECK(request(I2C_FRAME_STOP, {}, nullptr, 0) == I2C_FRAME_OK);
  run_us(600);
  stays_off();

  // Haptics: they push while the fader is in the hand, and not after a stop
  write_register(REG_LAYER_HAPTIC_CONFIG, {0, 0x03, 0x80 | 2 << 3 | HAPTIC_DETENTS});
  run_ms(1);
  carriage = 300;
  jammed = true;  // held
  run_ms(50);
  CHECK(mode() == MODE_INPUT_ACTIVE && motor_drive_value == 0);  // still stopped
  jammed = false;
  run_ms(1500);
  write_register(REG_LAYER_TARGET, {0, 128, 255});
  run_ms(1500);
  jammed = true;
  carriage = 300;
  run_ms(50);
  CHECK(mode() == MODE_INPUT_ACTIVE && motor_drive_value != 0);
  CHECK(request(I2C_FRAME_STOP, {}, nullptr, 0) == I2C_FRAME_OK);
  run_ms(1);
  CHECK(motor_drive_value == 0);
  jammed = false;
  write_register(REG_LAYER_HAPTIC_CONFIG, {0, 0, 0});
  run_ms(1500);

  // An error stays an error until it is cleared
  jammed = true;
  write_register(REG_LAYER_TARGET, {0, 250, 255});
  run_ms(8200);
  CHECK(mode() == MODE_ERROR);
  CHECK(request(I2C_FRAME_STOP, {}, nullptr, 0) == I2C_FRAME_OK);
  run_ms(1);
  CHECK(mode() == MODE_ERROR && motor_drive_value == 0);
  jammed = false;
  write_register(REG_CLEAR_ERROR);
  run_ms(1);
  CHECK(mode() == MODE_INPUT_IDLE);
}

static const uint8_t TARGET = I2C_FRAME_REGISTER(REG_LAYER_TARGET);
static const uint8_t HAPTIC = I2C_FRAME_REGISTER(REG_LAYER_HAPTIC_CONFIG);

// Sends once what a host sends while loop() is at work.
static std::vector<std::vector<uint8_t>> interrupt_requests;
static void on_interrupt() {
  const auto requests = interrupt_requests;
  interrupt_requests.clear();
  for (const auto &r : requests) {
    CHECK(request(r[0], {r.begin() + 1, r.end()}, nullptr, 0) == I2C_FRAME_OK);
  }
}

// More than one write before loop() comes around: none that got a good reply may
// be lost, whatever comes after it.
static void test_burst_layers() {
  for (uint8_t layer = 1; layer < 8; layer++) write_register(REG_LAYER_TARGET, {layer, (uint8_t)(layer * 30), layer});
  run_ms(1);
  for (uint8_t layer = 1; layer < 8; layer++) {
    CHECK(read_register(REG_LAYER_TARGET, 1, {layer}) == layer * 30u);
    CHECK(layer_speeds[layer] == layer);
  }
}

static void test_burst_haptics() {
  for (uint8_t layer = 1; layer < 8; layer++) write_register(REG_LAYER_HAPTIC_CONFIG, {layer, 0x02, (uint8_t)(layer << 3 | HAPTIC_DETENTS)});
  run_ms(1);
  for (uint8_t layer = 1; layer < 8; layer++) {
    CHECK(read_register(REG_LAYER_HAPTIC_CONFIG, 2, {layer}) == 0x0200u + (layer << 3 | HAPTIC_DETENTS));
  }
}

// The same while loop() waits after CAL_TOUCH, or is in the middle of the queue.
static void test_burst_during_loop() {
  for (bool touch : {false, true}) {
    if (touch) write_register(REG_CAL_TOUCH);
    for (uint8_t layer = 1; layer < 8; layer++) {
      interrupt_requests.push_back({TARGET, layer, (uint8_t)(layer + 100 + touch), 255});
    }
    mock_interrupt = on_interrupt;
    run_ms(12);
    mock_interrupt = nullptr;
    CHECK(interrupt_requests.empty());
    for (uint8_t layer = 1; layer < 8; layer++) CHECK(layer_restore_positions[layer] == layer + 100 + touch);
  }
}

static void settle(uint8_t layer, uint8_t target) {
  run_ms(2500);
  CHECK(mode() == MODE_INPUT_IDLE && read_register(REG_ACTIVE_LAYER, 1) == layer);
  CHECK(layer_restore_positions[layer] == target);
  // The ends are the ones of the last self-calibration
  CHECK(fabsf(carriage - (input_calib_min + target * (input_calib_max - input_calib_min) / 255.0f)) < 15);
}

static void test_burst_order() {
  // The last one wins, and without a speed the one before keeps its speed
  write_register(REG_LAYER_TARGET, {0, 50, 200});
  write_register(REG_LAYER_TARGET, {0, 60});
  settle(0, 60);
  CHECK(layer_speeds[0] == 200);

  // A target and a layer change in one pass, in both orders
  write_register(REG_LAYER_TARGET, {4, 200, 255});
  write_register(REG_ACTIVE_LAYER, {4});
  settle(4, 200);
  write_register(REG_ACTIVE_LAYER, {5});
  write_register(REG_LAYER_TARGET, {5, 90, 255});
  settle(5, 90);
  // To the layer that is left
  write_register(REG_LAYER_TARGET, {5, 70, 255});
  write_register(REG_ACTIVE_LAYER, {4});
  settle(4, 200);
  CHECK(layer_restore_positions[5] == 70);
  // Right when loop() has just taken the layer change
  write_register(REG_ACTIVE_LAYER, {5});
  interrupt_requests = {{TARGET, 5, 160, 255}};
  mock_interrupt = on_interrupt;
  run_us(100);
  mock_interrupt = nullptr;
  settle(5, 160);

  // STOP takes back what came before it, not what comes after it
  write_register(REG_LAYER_TARGET, {5, 20, 255});
  write_register(REG_ACTIVE_LAYER, {0});
  CHECK(request(I2C_FRAME_STOP, {}, nullptr, 0) == I2C_FRAME_OK);
  run_ms(1000);
  CHECK(motor_drive_value == 0 && read_register(REG_ACTIVE_LAYER, 1) == 5);
  CHECK(request(I2C_FRAME_STOP, {}, nullptr, 0) == I2C_FRAME_OK);
  write_register(REG_LAYER_TARGET, {0, 128, 255});
  write_register(REG_ACTIVE_LAYER, {0});
  settle(0, 128);

  // A self-calibration goes on, and the fader ends where the write wanted it
  write_register(REG_SELF_CAL);
  write_register(REG_LAYER_TARGET, {0, 100, 255});
  run_ms(50);
  CHECK(mode() == MODE_SELF_CALIBRATION);
  write_register(REG_LAYER_TARGET, {0, 220, 255});
  for (int i = 0; i < 120 && mode() == MODE_SELF_CALIBRATION; i++) run_ms(500);
  run_ms(2500);
  CHECK(mode() == MODE_INPUT_IDLE && layer_restore_positions[0] == 220 && carriage > 780);
}

// What the fader cannot do now is refused, not acknowledged and forgotten.
static void test_refused_state() {
  // In the hand of the user
  write_register(REG_LAYER_TARGET, {0, 128, 255});
  run_ms(2500);
  jammed = true;
  carriage = 300;
  run_ms(50);
  CHECK(mode() == MODE_INPUT_ACTIVE);
  CHECK(refusal(TARGET, {0, 200, 7}) == I2C_FRAME_ERR_STATE);
  CHECK(layer_speeds[0] == 255);
  write_register(REG_LAYER_TARGET, {6, 201});  // another layer is fine
  // A layer change waits for the user, and going back takes it back.
  write_register(REG_ACTIVE_LAYER, {3});
  run_ms(1);
  write_register(REG_ACTIVE_LAYER, {0});
  jammed = false;
  run_ms(2500);
  CHECK(mode() == MODE_INPUT_IDLE && read_register(REG_ACTIVE_LAYER, 1) == 0);
  CHECK(layer_restore_positions[6] == 201);

  // In the error state
  jammed = true;
  write_register(REG_LAYER_TARGET, {0, 250, 255});
  run_ms(8200);
  CHECK(mode() == MODE_ERROR);
  CHECK(refusal(TARGET, {0, 100}) == I2C_FRAME_ERR_STATE);
  CHECK(refusal(I2C_FRAME_REGISTER(REG_ACTIVE_LAYER), {2}) == I2C_FRAME_ERR_STATE);
  CHECK(refusal(I2C_FRAME_REGISTER(REG_SELF_CAL), {}) == I2C_FRAME_ERR_STATE);
  write_register(REG_LAYER_TARGET, {6, 202});
  jammed = false;
  // Cleared and moved in one pass
  write_register(REG_CLEAR_ERROR);
  write_register(REG_LAYER_TARGET, {0, 128, 255});
  settle(0, 128);
  CHECK(layer_restore_positions[6] == 202);

  // Detents that the fader cannot make
  CHECK(refusal(HAPTIC, {1, 0, HAPTIC_DETENTS}) == I2C_FRAME_ERR_VALUE);
  CHECK(refusal(HAPTIC, {1, 0, 11 << 3 | HAPTIC_DETENTS}) == I2C_FRAME_ERR_VALUE);
}

// Bursts of up to 12 requests with 10% damaged and 2% lost transfers, half of
// them from an interrupt inside loop(). For every layer the test knows what the
// fader may hold: the last write with a good reply, or one after it that the host
// gave up, because that one may have been done or not.
static std::vector<uint8_t> may_hold[8];
static struct { uint32_t requests, good, unsure, wrong; } burst;

static void send_burst() {
  mock_interrupt = nullptr;
  for (uint32_t n = 1 + next_random() % 12; n != 0; n--) {
    const uint8_t layer = 1 + next_random() % 7;
    const uint8_t target = next_random();
    uint8_t out[1];
    burst.requests++;
    if (next_random() % 4 == 0) {
      if (request(TARGET, {layer}, out, 1) != I2C_FRAME_OK) {
        burst.unsure++;
        continue;
      }
      bool known = false;
      for (uint8_t value : may_hold[layer]) known |= value == out[0];
      burst.wrong += !known;
    } else if (request(TARGET, {layer, target}, out, 0) == I2C_FRAME_OK) {
      may_hold[layer] = {target};
    } else {
      may_hold[layer].push_back(target);
      burst.unsure++;
      continue;
    }
    burst.good++;
  }
}

static void test_noise_bursts() {
  for (uint8_t layer = 1; layer < 8; layer++) may_hold[layer] = {layer_restore_positions[layer]};
  wire.flip_per_mille = 100;
  wire.lose_per_mille = 20;
  while (burst.requests < 200000) {
    if (next_random() % 2) {
      send_burst();
    } else {
      mock_interrupt = send_burst;
    }
    run_us(200);
    CHECK(mock_interrupt == nullptr);
    for (uint8_t layer = 1; layer < 8; layer++) {
      bool known = false;
      for (uint8_t value : may_hold[layer]) known |= value == layer_restore_positions[layer];
      burst.wrong += !known;
      may_hold[layer] = {layer_restore_positions[layer]};
    }
  }
  wire.flip_per_mille = wire.lose_per_mille = 0;
  printf("bursts: %u requests, %u good, %u given up, %u wrong or lost\n", burst.requests, burst.good, burst.unsure, burst.wrong);
  CHECK(burst.good > 190000 && burst.unsure > 0);
  CHECK(burst.wrong <= 5);  // as in test_noise()
  CHECK(motor_drive_value == 0);
}

// 200000 requests with 10% damaged and 2% lost transfers. Every write has other
// data, so what the fader holds shows whether a request was done, and which.
static void test_noise() {
  wire.flip_per_mille = 100;
  wire.lose_per_mille = 20;
  uint32_t good = 0, unsure = 0, wrong = 0;
  for (uint32_t i = 0; i < 200000; i++) {
    const uint8_t layer = 1 + next_random() % 7;
    uint8_t out[4];
    if (i % 2 == 0) {
      const uint8_t target = next_random();
      const uint8_t before = layer_restore_positions[layer];
      const auto result = request(I2C_FRAME_REGISTER(REG_LAYER_TARGET), {layer, target}, out, 0);
      run_us(200);
      const uint8_t after = layer_restore_positions[layer];
      if (result == I2C_FRAME_OK) {
        wrong += after != target;
        good++;
      } else {
        wrong += after != target && after != before;
        unsure++;
      }
    } else {
      const auto result = request(I2C_FRAME_REGISTER(REG_LAYER_TARGET), {layer}, out, 1);
      if (result == I2C_FRAME_OK) {
        wrong += out[0] != layer_restore_positions[layer];
        good++;
      } else {
        unsure++;
      }
    }
  }
  wire.flip_per_mille = wire.lose_per_mille = 0;
  printf("noise: %u good, %u given up, %u wrong with a good CRC; sent %u, repeated %u, rejected %u, no ACK %u\n",
         good, unsure, wrong, host.sent, host.repeated, host.rejected, host.nacks);
  CHECK(good > 190000 && unsure > 0);
  CHECK(wrong <= 5);  // 2^-16 of about 45000 damaged transfers is 0.7
  CHECK(!i2c_enter_bootloader_request && motor_drive_value == 0);
}

static std::vector<uint8_t> from_hex(const std::string &hex) {
  std::vector<uint8_t> bytes;
  for (size_t i = 0; i + 1 < hex.size(); i += 2) bytes.push_back((uint8_t)std::stoi(hex.substr(i, 2), nullptr, 16));
  return bytes;
}

// Frames made by the frame library of the Commander, not by the code under test.
static void test_vectors(const char *path) {
  std::ifstream file(path);
  CHECK(file.good());
  std::string line;
  int count = 0;
  while (std::getline(file, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::istringstream words(line);
    std::string name, address_hex, request_hex, reply_hex;
    CHECK(bool(words >> name >> address_hex >> request_hex >> reply_hex));
    const uint8_t address = from_hex(address_hex)[0];
    const auto req = from_hex(request_hex);
    const auto rep = from_hex(reply_hex == "-" ? "" : reply_hex);
    count++;

    auto mine = req;
    mine.resize(mine.size() - 2);
    CHECK(sealed(address, mine) == req);
    if (!rep.empty()) {
      CHECK(i2c_frame_check((uint8_t)(address << 1 | 1), rep.data(), (uint8_t)rep.size()));
    }
    if (address != ADDRESS && address != 0) {
      // For a fader with other jumpers: this one does not even see it.
      CHECK(!Wire.bus_write(address, req.data(), (uint8_t)req.size()));
      continue;
    }
    // The real firmware has to answer with exactly these bytes, and with 0xFF
    // behind them. A repeat gets the same.
    for (int attempt = 0; attempt < 2; attempt++) {
      CHECK(Wire.bus_write(address, req.data(), (uint8_t)req.size()));
      uint8_t in[I2C_FRAME_MAX + 1];
      CHECK(Wire.bus_read(ADDRESS, in, sizeof(in)));
      for (size_t i = 0; i < sizeof(in); i++) {
        const uint8_t expected = i < rep.size() ? rep[i] : 0xFF;
        if (in[i] != expected) printf("vector %s, byte %zu: %02x, not %02x\n", name.c_str(), i, in[i], expected);
        CHECK(in[i] == expected);
      }
    }
    run_ms(1);
  }
  CHECK(count >= 20);
  printf("vectors: %d\n", count);
}

int main(int argc, char **argv) {
  CHECK(argc >= 2);
  ADC1.RES.value = 1024;
  ADC1.INTFLAGS = ADC_RESRDY_bm;
  setup();
  run_ms(20);

  const struct { const char *name; void (*run)(); } tests[] = {
    {"frame", test_frame},
    {"registers", test_registers},
    {"plain", test_plain},
    {"done_once", test_done_once},
    {"stop", test_stop},
    {"burst_layers", test_burst_layers},
    {"burst_haptics", test_burst_haptics},
    {"burst_during_loop", test_burst_during_loop},
    {"burst_order", test_burst_order},
    {"refused_state", test_refused_state},
    {"noise", test_noise},
    {"noise_bursts", test_noise_bursts},
  };
  // The vectors need the fader as it is after a start. With a second argument
  // only that test runs.
  if (argc == 2) test_vectors(argv[1]);
  run_ms(1500);
  for (const auto &test : tests) {
    if (argc == 2 || strcmp(argv[2], test.name) == 0) test.run();
  }
  puts("OK");
  return 0;
}
