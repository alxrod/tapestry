// SPDX-License-Identifier: MIT
// Head rotation (3DoF) from the XREAL glasses' motion stream, for the stereo viewer spike.
//
// The glasses stream gyroscope and accelerometer records over their USB network link: TCP 52998
// on 169.254.2.1, about 1000 a second (libexec/xreal-wear reads the same stream). Each frame is
// msg_id (2, big-endian) | length of the rest (4, big-endian) | payload. A motion record has the
// little-endian u32 0x0B at byte 30 of the frame and six little-endian floats at byte 34: gyro
// x, y, z in rad/s, then accel x, y, z in m/s^2.
//
// The filter integrates the gyro into an orientation, after a short bias calibration at startup
// (the glasses held still), and pulls pitch and roll back toward gravity with the accelerometer
// (a small Mahony-style correction). Yaw has nothing to correct it, so it drifts slowly. The
// world frame is the glasses' own frame at the end of the calibration: looking straight ahead
// then is looking straight at the model.
//
// The parser and the filter are pure and tested by tests/imu_test.c. The reader thread connects,
// reads and feeds the filter; while the port is unreachable the orientation stays put (a static
// view) and the thread retries every couple of seconds.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define IMU_RECORD 0x0Bu
#define IMU_RECORD_TYPE_OFFSET 30
#define IMU_RECORD_FLOATS_OFFSET 34
#define IMU_RECORD_MIN_FRAME 58

// Body-to-world rotation, w + xi + yj + zk.
typedef struct {
  float w, x, y, z;
} imu_quat;

// One whole frame from the stream (header included): 1 and the six floats when it is a motion
// record, else 0.
int imu_parse_record(const uint8_t* frame, size_t len, float out[6]);

// The size of the first whole frame in `buf`, 0 when it isn't all there yet, -1 when the header
// claims more than 1 MiB (the stream is lost).
long imu_frame_size(const uint8_t* buf, size_t len);

typedef struct {
  imu_quat q;
  float bias[3];
  float gravity0[3];  // the accelerometer during calibration: "down" in the world frame
  double calib_gyro[3];
  double calib_accel[3];
  double calib_seconds;  // seconds of samples gathered so far
  double calib_target;   // seconds to gather before tracking
  int calibrated;
  float kp;  // accelerometer correction gain (1/s)
} imu_filter;

void imu_filter_init(imu_filter* f, double calib_seconds);
// One sample: gyro rad/s and accel m/s^2 (as parsed), `dt` seconds after the previous one.
void imu_filter_update(imu_filter* f, const float sample[6], float dt);
// Look straight ahead from here: the current orientation becomes the identity.
void imu_filter_recenter(imu_filter* f);

void imu_quat_to_matrix(imu_quat q, float m[9]);  // row-major 3x3

typedef enum {
  IMU_UNREACHABLE = 0,  // no stream (yet): static view
  IMU_CALIBRATING = 1,  // keep still
  IMU_TRACKING = 2,
} imu_state;

typedef struct imu_reader imu_reader;

// Starts the reader thread; never NULL unless out of memory.
imu_reader* imu_start(const char* host, int port, double calib_seconds);
imu_state imu_get(imu_reader* r, imu_quat* q);
void imu_recenter(imu_reader* r);
// Records per second over the last second or so, for the frame log.
double imu_rate(imu_reader* r);
void imu_stop(imu_reader* r);

#ifdef __cplusplus
}
#endif
