// SPDX-License-Identifier: MIT
// The motion stream's parser and the head filter, with made-up samples at 1 kHz.
#include "imu.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;
#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
      ++failures;                                                     \
    }                                                                 \
  } while (0)

static void put_le32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i));
}

// A frame as libexec/xreal-wear reads it: header, record type at 30, six floats at 34.
static size_t make_frame(uint8_t* out, uint32_t type, const float v[6]) {
  memset(out, 0, 64);
  const uint32_t rest = 58 - 6;
  out[0] = 0x00;
  out[1] = 0x01;
  out[2] = (uint8_t)(rest >> 24);
  out[3] = (uint8_t)(rest >> 16);
  out[4] = (uint8_t)(rest >> 8);
  out[5] = (uint8_t)rest;
  put_le32(out + 30, type);
  for (int i = 0; i < 6; ++i) {
    uint32_t bits;
    memcpy(&bits, &v[i], 4);
    put_le32(out + 34 + 4 * i, bits);
  }
  return 58;
}

static float angle_of(imu_quat q) {
  const float w = fminf(1.f, fabsf(q.w));
  return 2.f * acosf(w);
}

static void feed(imu_filter* f, const float s[6], int n) {
  for (int i = 0; i < n; ++i) imu_filter_update(f, s, 0.001f);
}

static void test_parse(void) {
  const float v[6] = {0.5f, -0.25f, 0.125f, 0.f, -9.81f, 0.3f};
  uint8_t frame[64];
  const size_t len = make_frame(frame, IMU_RECORD, v);
  float out[6];
  CHECK(imu_frame_size(frame, len) == 58);
  CHECK(imu_frame_size(frame, 40) == 0);  // not all there yet
  CHECK(imu_parse_record(frame, len, out) == 1);
  for (int i = 0; i < 6; ++i) CHECK(out[i] == v[i]);
  make_frame(frame, 0x0C, v);
  CHECK(imu_parse_record(frame, len, out) == 0);  // another record type
  CHECK(imu_parse_record(frame, 40, out) == 0);   // too short
  uint8_t huge[6] = {0, 1, 0x7f, 0xff, 0xff, 0xff};
  CHECK(imu_frame_size(huge, 6) == -1);
}

static void test_bias(void) {
  imu_filter f;
  imu_filter_init(&f, 1.5);
  const float still[6] = {0.02f, -0.01f, 0.005f, 0.f, -9.81f, 0.f};
  feed(&f, still, 1499);
  CHECK(!f.calibrated);
  feed(&f, still, 2);
  CHECK(f.calibrated);
  CHECK(fabsf(f.bias[0] - 0.02f) < 1e-4f && fabsf(f.bias[1] + 0.01f) < 1e-4f);
  // Held still with the same offset: the view doesn't drift.
  feed(&f, still, 5000);
  CHECK(angle_of(f.q) < 1e-3f);
}

static void test_turn(void) {
  imu_filter f;
  imu_filter_init(&f, 0.5);
  const float still[6] = {0.f, 0.f, 0.f, 0.f, -9.81f, 0.f};
  feed(&f, still, 600);
  CHECK(f.calibrated);
  // 1 rad/s about the gravity axis for 1 s: a 1 rad turn about y, which gravity can't correct.
  const float turning[6] = {0.f, 1.f, 0.f, 0.f, -9.81f, 0.f};
  feed(&f, turning, 1000);
  CHECK(fabsf(angle_of(f.q) - 1.f) < 0.01f);
  CHECK(fabsf(f.q.y - sinf(0.5f)) < 0.01f && fabsf(f.q.x) < 1e-3f && fabsf(f.q.z) < 1e-3f);
  imu_filter_recenter(&f);
  CHECK(f.q.w == 1.f && angle_of(f.q) == 0.f);
}

static void test_tilt_pulls_back(void) {
  imu_filter f;
  imu_filter_init(&f, 0.5);
  const float still[6] = {0.f, 0.f, 0.f, 0.f, -9.81f, 0.f};
  feed(&f, still, 600);
  // A wrong 0.2 rad pitch: gravity says level, so it decays.
  f.q.w = cosf(0.1f);
  f.q.x = sinf(0.1f);
  feed(&f, still, 10000);
  CHECK(angle_of(f.q) < 0.02f);
  // Not while the accel isn't about 1 g (the head accelerating): left as it is.
  f.q.w = cosf(0.1f);
  f.q.x = sinf(0.1f);
  f.q.y = f.q.z = 0.f;
  const float shaken[6] = {0.f, 0.f, 0.f, 0.f, -14.f, 0.f};
  feed(&f, shaken, 1000);
  CHECK(fabsf(angle_of(f.q) - 0.2f) < 1e-3f);
}

int main(void) {
  test_parse();
  test_bias();
  test_turn();
  test_tilt_pulls_back();
  if (failures) {
    fprintf(stderr, "imu_test: %d failure(s)\n", failures);
    return 1;
  }
  puts("imu_test: ok");
  return 0;
}
