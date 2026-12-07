// SPDX-License-Identifier: MIT
// See imu.h.
#define _POSIX_C_SOURCE 200809L
#include "imu.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

// --- Parsing ---------------------------------------------------------------------------------

static uint32_t be32(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static uint32_t le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static float lef32(const uint8_t* p) {
  const uint32_t bits = le32(p);
  float f;
  memcpy(&f, &bits, sizeof f);
  return f;
}

long imu_frame_size(const uint8_t* buf, size_t len) {
  if (len < 6) return 0;
  const uint32_t rest = be32(buf + 2);
  if (rest > (1u << 20)) return -1;
  if (len < 6 + (size_t)rest) return 0;
  return (long)(6 + rest);
}

int imu_parse_record(const uint8_t* frame, size_t len, float out[6]) {
  if (len < IMU_RECORD_MIN_FRAME) return 0;
  if (le32(frame + IMU_RECORD_TYPE_OFFSET) != IMU_RECORD) return 0;
  for (int i = 0; i < 6; ++i) out[i] = lef32(frame + IMU_RECORD_FLOATS_OFFSET + 4 * i);
  for (int i = 0; i < 6; ++i) {
    if (!isfinite(out[i])) return 0;
  }
  return 1;
}

// --- The filter ------------------------------------------------------------------------------

static imu_quat qmul(imu_quat a, imu_quat b) {
  imu_quat r = {
      a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
      a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
      a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
      a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
  };
  return r;
}

static imu_quat qnorm(imu_quat q) {
  const float n = sqrtf(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
  if (n <= 0.f) {
    imu_quat id = {1, 0, 0, 0};
    return id;
  }
  imu_quat r = {q.w / n, q.x / n, q.y / n, q.z / n};
  return r;
}

void imu_quat_to_matrix(imu_quat q, float m[9]) {
  const float w = q.w, x = q.x, y = q.y, z = q.z;
  m[0] = 1 - 2 * (y * y + z * z);
  m[1] = 2 * (x * y - w * z);
  m[2] = 2 * (x * z + w * y);
  m[3] = 2 * (x * y + w * z);
  m[4] = 1 - 2 * (x * x + z * z);
  m[5] = 2 * (y * z - w * x);
  m[6] = 2 * (x * z - w * y);
  m[7] = 2 * (y * z + w * x);
  m[8] = 1 - 2 * (x * x + y * y);
}

void imu_filter_init(imu_filter* f, double calib_seconds) {
  memset(f, 0, sizeof *f);
  f->q.w = 1;
  f->calib_target = calib_seconds;
  f->kp = 0.5f;
  if (calib_seconds <= 0) {
    f->calibrated = 1;
    f->gravity0[1] = -9.81f;  // only used once a sample has said otherwise
  }
}

void imu_filter_recenter(imu_filter* f) {
  f->q.w = 1;
  f->q.x = f->q.y = f->q.z = 0;
}

void imu_filter_update(imu_filter* f, const float s[6], float dt) {
  if (!f->calibrated) {
    for (int i = 0; i < 3; ++i) {
      f->calib_gyro[i] += (double)s[i] * dt;
      f->calib_accel[i] += (double)s[3 + i] * dt;
    }
    f->calib_seconds += dt;
    if (f->calib_seconds >= f->calib_target && f->calib_seconds > 0) {
      for (int i = 0; i < 3; ++i) {
        f->bias[i] = (float)(f->calib_gyro[i] / f->calib_seconds);
        f->gravity0[i] = (float)(f->calib_accel[i] / f->calib_seconds);
      }
      f->calibrated = 1;
    }
    return;
  }
  float w[3] = {s[0] - f->bias[0], s[1] - f->bias[1], s[2] - f->bias[2]};

  // Pitch and roll back toward gravity: the measured accel against the one expected from the
  // orientation (the world's "down" seen from the body), only while it is about 1 g, so the
  // head's own accelerations don't pull the view around.
  const float g0n = sqrtf(f->gravity0[0] * f->gravity0[0] + f->gravity0[1] * f->gravity0[1] +
                          f->gravity0[2] * f->gravity0[2]);
  const float an = sqrtf(s[3] * s[3] + s[4] * s[4] + s[5] * s[5]);
  if (g0n > 1.f && an > 0.f && fabsf(an - g0n) < 0.1f * g0n) {
    float m[9];
    imu_quat_to_matrix(f->q, m);
    const float g[3] = {f->gravity0[0] / g0n, f->gravity0[1] / g0n, f->gravity0[2] / g0n};
    // v = R^T g: the expected measurement in the body frame.
    const float v[3] = {m[0] * g[0] + m[3] * g[1] + m[6] * g[2], m[1] * g[0] + m[4] * g[1] + m[7] * g[2],
                        m[2] * g[0] + m[5] * g[1] + m[8] * g[2]};
    const float a[3] = {s[3] / an, s[4] / an, s[5] / an};
    const float e[3] = {a[1] * v[2] - a[2] * v[1], a[2] * v[0] - a[0] * v[2], a[0] * v[1] - a[1] * v[0]};
    for (int i = 0; i < 3; ++i) w[i] += f->kp * e[i];
  }

  const float rate = sqrtf(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
  const float angle = rate * dt;
  if (angle <= 0.f) return;
  const float half = 0.5f * angle;
  const float k = sinf(half) / rate;
  imu_quat dq = {cosf(half), w[0] * k, w[1] * k, w[2] * k};
  f->q = qnorm(qmul(f->q, dq));
}

// --- The reader thread -----------------------------------------------------------------------

struct imu_reader {
  pthread_t thread;
  pthread_mutex_t mu;
  imu_filter filter;
  imu_state state;
  int stop;
  int recenter;
  char host[64];
  int port;
  double calib_seconds;
  double rate;
};

static double now_s(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

static int should_stop(imu_reader* r) {
  pthread_mutex_lock(&r->mu);
  const int stop = r->stop;
  pthread_mutex_unlock(&r->mu);
  return stop;
}

static int connect_timeout(const char* host, int port, int timeout_ms) {
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof addr);
  addr.sin_family = AF_INET;
  addr.sin_port = htons((uint16_t)port);
  if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) return -1;
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  fcntl(fd, F_SETFD, FD_CLOEXEC);
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  if (connect(fd, (struct sockaddr*)&addr, sizeof addr) != 0) {
    if (errno != EINPROGRESS) {
      close(fd);
      return -1;
    }
    struct pollfd p = {fd, POLLOUT, 0};
    if (poll(&p, 1, timeout_ms) != 1) {
      close(fd);
      return -1;
    }
    int err = 0;
    socklen_t len = sizeof err;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) {
      close(fd);
      return -1;
    }
  }
  return fd;
}

static void sleep_ms(int ms) {
  struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
  nanosleep(&ts, NULL);
}

enum { kBufMax = 2 << 20, kMaxBatch = 4096 };

static void stream(imu_reader* r, int fd) {
  uint8_t* buf = malloc(kBufMax);
  float(*batch)[6] = malloc(sizeof(float[6]) * kMaxBatch);
  if (!buf || !batch) {
    free(buf);
    free(batch);
    return;
  }
  size_t have = 0;
  double last = now_s(), last_data = last, window_start = last;
  long window_records = 0;
  while (!should_stop(r)) {
    struct pollfd p = {fd, POLLIN, 0};
    const int ready = poll(&p, 1, 200);
    const double now = now_s();
    if (ready < 0 && errno != EINTR) break;
    if (ready <= 0) {
      if (now - last_data > 5.0) {
        fprintf(stderr, "stereo-viewer: imu: no data for 5 s; reconnecting\n");
        break;
      }
      continue;
    }
    const ssize_t got = recv(fd, buf + have, kBufMax - have, 0);
    if (got <= 0) {
      if (got < 0 && (errno == EAGAIN || errno == EINTR)) continue;
      fprintf(stderr, "stereo-viewer: imu: stream ended\n");
      break;
    }
    have += (size_t)got;
    last_data = now;
    int n = 0;
    size_t off = 0;
    for (;;) {
      const long size = imu_frame_size(buf + off, have - off);
      if (size < 0) {
        fprintf(stderr, "stereo-viewer: imu: oversized frame; reconnecting\n");
        goto out;
      }
      if (size == 0) break;
      if (n < kMaxBatch && imu_parse_record(buf + off, (size_t)size, batch[n])) ++n;
      off += (size_t)size;
    }
    memmove(buf, buf + off, have - off);
    have -= off;
    if (n == 0) continue;
    // The records of one read are spread evenly over the time since the last read; a long gap
    // (the stream stalled) counts as no motion rather than one big step.
    double span = now - last;
    last = now;
    if (span > 0.1) span = n * 0.001;
    const float dt = (float)(span / n);
    pthread_mutex_lock(&r->mu);
    if (r->recenter) {
      imu_filter_recenter(&r->filter);
      r->recenter = 0;
    }
    for (int i = 0; i < n; ++i) imu_filter_update(&r->filter, batch[i], dt);
    r->state = r->filter.calibrated ? IMU_TRACKING : IMU_CALIBRATING;
    window_records += n;
    if (now - window_start >= 1.0) {
      r->rate = window_records / (now - window_start);
      window_records = 0;
      window_start = now;
    }
    pthread_mutex_unlock(&r->mu);
  }
out:
  free(buf);
  free(batch);
}

static void* run(void* arg) {
  imu_reader* r = arg;
  int said_unreachable = 0;
  while (!should_stop(r)) {
    const int fd = connect_timeout(r->host, r->port, 1000);
    if (fd < 0) {
      if (!said_unreachable) {
        fprintf(stderr, "stereo-viewer: imu: %s:%d unreachable; static view (retrying)\n", r->host, r->port);
        said_unreachable = 1;
      }
      for (int i = 0; i < 10 && !should_stop(r); ++i) sleep_ms(200);
      continue;
    }
    fprintf(stderr, "stereo-viewer: imu: connected to %s:%d; keep still while it calibrates\n", r->host,
            r->port);
    said_unreachable = 0;
    pthread_mutex_lock(&r->mu);
    // A fresh calibration per connection, keeping the view where it was.
    const imu_quat keep = r->filter.q;
    imu_filter_init(&r->filter, r->calib_seconds);
    r->filter.q = keep;
    r->state = IMU_CALIBRATING;
    pthread_mutex_unlock(&r->mu);
    stream(r, fd);
    close(fd);
    pthread_mutex_lock(&r->mu);
    r->state = IMU_UNREACHABLE;
    r->rate = 0;
    pthread_mutex_unlock(&r->mu);
  }
  return NULL;
}

imu_reader* imu_start(const char* host, int port, double calib_seconds) {
  imu_reader* r = calloc(1, sizeof *r);
  if (!r) return NULL;
  pthread_mutex_init(&r->mu, NULL);
  imu_filter_init(&r->filter, calib_seconds);
  snprintf(r->host, sizeof r->host, "%s", host);
  r->port = port;
  r->calib_seconds = calib_seconds;
  r->state = IMU_UNREACHABLE;
  if (pthread_create(&r->thread, NULL, run, r) != 0) {
    pthread_mutex_destroy(&r->mu);
    free(r);
    return NULL;
  }
  return r;
}

imu_state imu_get(imu_reader* r, imu_quat* q) {
  pthread_mutex_lock(&r->mu);
  *q = r->filter.q;
  const imu_state s = r->state;
  pthread_mutex_unlock(&r->mu);
  return s;
}

void imu_recenter(imu_reader* r) {
  pthread_mutex_lock(&r->mu);
  r->recenter = 1;
  imu_filter_recenter(&r->filter);
  pthread_mutex_unlock(&r->mu);
}

double imu_rate(imu_reader* r) {
  pthread_mutex_lock(&r->mu);
  const double rate = r->rate;
  pthread_mutex_unlock(&r->mu);
  return rate;
}

void imu_stop(imu_reader* r) {
  if (!r) return;
  pthread_mutex_lock(&r->mu);
  r->stop = 1;
  pthread_mutex_unlock(&r->mu);
  pthread_join(r->thread, NULL);
  pthread_mutex_destroy(&r->mu);
  free(r);
}
