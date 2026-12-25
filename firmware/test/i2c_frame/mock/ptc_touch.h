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

// Stand-in for the ptc_touch library: a sensor that nobody touches.

#pragma once

#include <stdint.h>

struct cap_sensor_t { uint16_t sensorData, reference; };
struct ptc_lib_sm_set_t {
  uint8_t drift_down_nom, drift_up_nom, touched_max_nom, touched_detect_nom, untouched_detect_nom;
  uint16_t force_recal_delta;
};
enum ptc_cb_event_t : uint8_t {
  PTC_CB_EVENT_TOUCH_DETECT = 0x11,
  PTC_CB_EVENT_TOUCH_RELEASE = 0x12,
  PTC_CB_EVENT_CONV_SELF_CMPL = 0x21,
  PTC_CB_EVENT_CONV_CALIB = 0x40,
};
#define PIN_TO_PTC(pin) (pin)
inline void ptc_add_selfcap_node(cap_sensor_t *, uint8_t, uint8_t) {}
inline void ptc_node_set_thresholds(cap_sensor_t *, int16_t, int16_t) {}
inline void ptc_node_set_gain(cap_sensor_t *, uint8_t, uint8_t) {}
inline void ptc_node_request_recal(cap_sensor_t *) {}
inline void ptc_process(uint32_t) {}
inline int16_t ptc_get_node_delta(cap_sensor_t *node) { return node->sensorData - node->reference; }
inline ptc_lib_sm_set_t *ptc_get_sm_settings() { static ptc_lib_sm_set_t s; return &s; }
