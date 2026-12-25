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

// Stand-in for megaTinyCore and the ATtiny1616 registers: just enough for
// main.cpp to run on a computer.

#pragma once

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define PIN_PA4 4
#define PIN_PA5 5
#define PIN_PA6 6
#define PIN_PB2 12
#define PIN_PB3 13
#define PIN_PC0 20
#define PIN_PC1 21
#define PIN_PC2 22
#define PIN_PC3 23

extern uint32_t mock_us;  // time only passes when the test says so
// An I2C interrupt in the middle of loop(): runs where interrupts come back on
// after a critical section, and during a delay().
extern void (*mock_interrupt)();
inline void mock_run_interrupt() {
  if (mock_interrupt) mock_interrupt();
}
inline uint32_t millis() { return mock_us / 1000; }
inline uint32_t micros() { return mock_us; }
inline void delay(uint32_t ms) {
  mock_us += ms * 1000;
  mock_run_interrupt();
}
inline void cli() {}
inline void noInterrupts() {}
inline void interrupts() { mock_run_interrupt(); }
inline void takeOverTCA0() {}

struct MockVport { uint8_t DIR, OUT, IN; };
extern MockVport VPORTA, VPORTB, VPORTC;
struct MockPort { uint8_t PIN0CTRL, PIN1CTRL, PIN2CTRL; };
extern MockPort PORTC;
#define PORT_PULLUPEN_bm 0x08

struct MockTca { struct { uint8_t CTRLA, CTRLB, CTRLD, HPER, HCMP1, HCMP2; } SPLIT; };
extern MockTca TCA0;
#define TCA_SPLIT_HCMP1EN_bm 0x20
#define TCA_SPLIT_HCMP2EN_bm 0x40
#define TCA_SPLIT_SPLITM_bm 0x01
#define TCA_SPLIT_ENABLE_bm 0x01
#define TCA_SPLIT_CLKSEL_DIV2_gc 0x02
#define TCA_SPLIT_CLKSEL_DIV4_gc 0x04
#define TCA_SPLIT_CLKSEL_DIV8_gc 0x06
#define TCA_SPLIT_CLKSEL_DIV256_gc 0x0C

#define ADC_RESRDY_bm 0x01
#define ADC_ENABLE_bm 0x01
#define ADC_FREERUN_bm 0x02
#define ADC_STCONV_bm 0x01
#define ADC_SAMPNUM_ACC1_gc 0x00
#define ADC_SAMPNUM_ACC2_gc 0x01
struct MockAdc {
  uint8_t MUXPOS, CTRLA, CTRLB, COMMAND, INTFLAGS;
  struct Result {
    uint16_t value;
    operator uint16_t() const;  // reading the result clears RESRDY
  } RES;
};
extern MockAdc ADC1;
inline void init_ADC1() {}

struct MockSigrow { uint8_t SERNUM0, SERNUM1, SERNUM2, SERNUM3, SERNUM4, SERNUM5, SERNUM6, SERNUM7, SERNUM8, SERNUM9; };
extern MockSigrow SIGROW;

struct MockRstctrl { uint8_t SWRR; };
extern MockRstctrl RSTCTRL;
#define RSTCTRL_SWRE_bm 0x01
#define _PROTECTED_WRITE(reg, value) ((reg) = (value))
