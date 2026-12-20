// SPDX-License-Identifier: GPL-3.0-or-later

#include "jpeg.h"

#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <vector>

#include "signals.h"

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace idroid::jpeg {
namespace {

constexpr uint32_t fourcc(const char (&s)[5]) {
  return uint32_t(uint8_t(s[0])) << 24 | uint32_t(uint8_t(s[1])) << 16 | uint32_t(uint8_t(s[2])) << 8 |
         uint8_t(s[3]);
}

// Natural (row-major 8x8) index of each zigzag coefficient.
constexpr uint8_t kZigzag[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

// ITU-T T.81 Annex K example tables, natural order.
constexpr uint16_t kStdLuma[64] = {
    16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55,
    14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62,
    18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92,
    49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99,
};
constexpr uint16_t kStdChroma[64] = {
    17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99,
    24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
};

// ITU-T T.81 Annex K Huffman tables.
constexpr uint8_t kDcLumaBits[16] = {0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0};
constexpr uint8_t kDcLumaVals[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
constexpr uint8_t kDcChromaBits[16] = {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0};
constexpr uint8_t kDcChromaVals[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
constexpr uint8_t kAcLumaBits[16] = {0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d};
constexpr uint8_t kAcLumaVals[162] = {
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
    0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0,
    0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
    0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
    0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
    0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
    0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
    0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa,
};
constexpr uint8_t kAcChromaBits[16] = {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77};
constexpr uint8_t kAcChromaVals[162] = {
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71,
    0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0,
    0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26,
    0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
    0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
    0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
    0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5,
    0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
    0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
    0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa,
};

struct Huffman {
  uint16_t code[256];
  uint8_t bits[256];  // 0 = not in the table
};

bool build_huffman(Huffman& h, const uint8_t bits[16], const uint8_t* vals, int n) {
  std::memset(&h, 0, sizeof h);
  int code = 0, k = 0;
  for (int len = 1; len <= 16; ++len) {
    for (int i = 0; i < bits[len - 1]; ++i) {
      if (k >= n) return false;
      const uint8_t sym = vals[k++];
      h.code[sym] = static_cast<uint16_t>(code);
      h.bits[sym] = static_cast<uint8_t>(len);
      ++code;
    }
    code <<= 1;
  }
  return k == n;
}

class Writer {
 public:
  Writer(uint8_t* out, size_t cap) : p_(out), cap_(cap) {}
  explicit Writer(std::vector<uint8_t>& vec, size_t reserve_bytes) : vec_(&vec) {
    vec_->clear();
    vec_->reserve(reserve_bytes);
  }
  bool ok() const { return ok_; }
  size_t size() const { return vec_ ? vec_->size() : pos_; }

  void byte(uint8_t v) {
    if (vec_) {
      vec_->push_back(v);
      return;
    }
    if (pos_ >= cap_) {
      ok_ = false;
      return;
    }
    p_[pos_++] = v;
  }
  void bytes(const void* d, size_t n) {
    if (vec_) {
      const uint8_t* b = static_cast<const uint8_t*>(d);
      vec_->insert(vec_->end(), b, b + n);
      return;
    }
    if (!ok_ || n > cap_ - pos_) {
      ok_ = false;
      return;
    }
    std::memcpy(p_ + pos_, d, n);
    pos_ += n;
  }
  void u16be(uint16_t v) {
    byte(static_cast<uint8_t>(v >> 8));
    byte(static_cast<uint8_t>(v));
  }

  // Entropy-coded data: bytes of 0xff are followed by a stuffed 0x00.
  void entropy_bit(uint32_t bit) {
    acc_ = (acc_ << 1) | (bit & 1);
    if (++nbits_ == 8) {
      const uint8_t b = static_cast<uint8_t>(acc_);
      byte(b);
      if (b == 0xff) byte(0x00);
      acc_ = 0;
      nbits_ = 0;
    }
  }
  void entropy_bits(uint32_t v, int n) {
    acc_ = (acc_ << n) | (v & ((1u << n) - 1u));
    nbits_ += n;
    while (nbits_ >= 8) {
      nbits_ -= 8;
      const uint8_t b = static_cast<uint8_t>(acc_ >> nbits_);
      byte(b);
      if (b == 0xff) byte(0x00);
    }
  }
  void entropy_flush() {
    if (nbits_) {
      const int pad = 8 - nbits_;
      const uint8_t b = static_cast<uint8_t>((acc_ << pad) | ((1u << pad) - 1u));
      byte(b);
      if (b == 0xff) byte(0x00);
      acc_ = 0;
      nbits_ = 0;
    }
  }

 private:
  uint8_t* p_ = nullptr;
  std::vector<uint8_t>* vec_ = nullptr;
  size_t cap_ = 0, pos_ = 0;
  uint64_t acc_ = 0;
  int nbits_ = 0;
  bool ok_ = true;
};

// Fork-safe thread pool for parallel JPEG strip encoding (matches scaler::Pool).
class JpegPool {
 public:
  using Fn = void (*)(void*, int, int);

  static void run(int n, Fn f, void* ctx) {
    JpegPool* p = here();
    if (!p || !p->workers_ || n <= 1 || !p->one_job_.try_lock()) {
      f(ctx, 0, n);
      return;
    }
    Job job{f, ctx, n, {0}};
    {
      std::lock_guard<std::mutex> hold(p->m_);
      p->job_ = &job;
      p->acked_ = 0;
      ++p->gen_;
    }
    p->wake_.notify_all();
    work(&job);
    {
      std::unique_lock<std::mutex> hold(p->m_);
      p->finished_.wait(hold, [&] { return p->acked_ == p->workers_; });
      p->job_ = nullptr;
    }
    p->one_job_.unlock();
  }

 private:
  struct Job {
    Fn f;
    void* ctx;
    int n;
    std::atomic<int> next;
  };

  static void work(Job* j) {
    for (;;) {
      const int idx = j->next.fetch_add(1);
      if (idx >= j->n) return;
      j->f(j->ctx, idx, idx + 1);
    }
  }

  static void* main(void* arg) {
    JpegPool* p = static_cast<JpegPool*>(arg);
    uint64_t seen = 0;
    for (;;) {
      Job* job;
      {
        std::unique_lock<std::mutex> hold(p->m_);
        p->wake_.wait(hold, [&] { return p->gen_ != seen; });
        seen = p->gen_;
        job = p->job_;
      }
      work(job);
      {
        std::lock_guard<std::mutex> hold(p->m_);
        ++p->acked_;
      }
      p->finished_.notify_all();
    }
    return nullptr;
  }

  static JpegPool* here() {
    static std::atomic<JpegPool*> pool{nullptr};
    static std::atomic<int> pid{0};
    static std::mutex making;
    const int me = getpid();
    if (pid.load(std::memory_order_acquire) == me) return pool.load(std::memory_order_acquire);
    if (!making.try_lock()) return nullptr;
    if (pid.load(std::memory_order_acquire) != me) {
      JpegPool* p = new JpegPool;
      const int cpus = int(sysconf(_SC_NPROCESSORS_ONLN));
      for (int i = 0; i < std::clamp(cpus - 2, 0, 4); ++i) {
        pthread_t t;
        if (create_host_thread(&t, nullptr, main, p) != 0) break;
        pthread_detach(t);
        ++p->workers_;
      }
      pool.store(p, std::memory_order_release);
      pid.store(me, std::memory_order_release);
    }
    making.unlock();
    return pool.load(std::memory_order_acquire);
  }

  std::mutex one_job_;
  std::mutex m_;
  std::condition_variable wake_;
  std::condition_variable finished_;
  Job* job_ = nullptr;
  uint64_t gen_ = 0;
  int acked_ = 0;
  int workers_ = 0;
};

struct Source {
  enum Kind { kNone, kYuv420_8, kYuv420_10, kRgb32, kGray8 };
  Kind kind = kNone;
  bool full_range = true;
  int r = 0, g = 1, b = 2, a = 3;
  uint32_t w = 0, h = 0;
  const uint8_t* y = nullptr;
  const uint8_t* c = nullptr;
  uint64_t ys = 0, cs = 0;

  static Source of(const Surface& s) {
    Source r;
    r.w = s.width;
    r.h = s.height;
    r.y = s.plane[0];
    r.c = s.plane[1];
    r.ys = s.stride[0];
    r.cs = s.stride[1];
    switch (s.pixel_format) {
      case fourcc("420f"):
        r.kind = kYuv420_8;
        r.full_range = true;
        break;
      case fourcc("420v"):
        r.kind = kYuv420_8;
        r.full_range = false;
        break;
      case fourcc("xf20"):
        r.kind = kYuv420_10;
        r.full_range = true;
        break;
      case fourcc("x420"):
        r.kind = kYuv420_10;
        r.full_range = false;
        break;
      case fourcc("BGRA"):
        r.kind = kRgb32;
        r.r = 2, r.g = 1, r.b = 0, r.a = 3;
        break;
      case fourcc("RGBA"):
        r.kind = kRgb32;
        r.r = 0, r.g = 1, r.b = 2, r.a = 3;
        break;
      case 0x20:  // kCVPixelFormatType_32ARGB: A R G B bytes
      case fourcc("ARGB"):
        r.kind = kRgb32;
        r.r = 1, r.g = 2, r.b = 3, r.a = 0;
        break;
      case fourcc("L008"):
        r.kind = kGray8;
        break;
      default:
        break;
    }
    return r;
  }
  bool ok() const { return kind != kNone && w && h && y; }

  // Units of the source's own pixel format expanded to 8-bit full-range YCbCr codes.
  void rgb_at(uint32_t x, uint32_t yc, int& yy, int& cb, int& cr) const {
    const uint8_t* p = y + uint64_t(yc) * ys + uint64_t(x) * 4;
    const int R = p[r], G = p[g], B = p[b];
    int Y = (77 * R + 150 * G + 29 * B + 128) >> 8;
    int Cb = ((-43 * R - 85 * G + 128 * B + 128) >> 8) + 128;
    int Cr = ((128 * R - 107 * G - 21 * B + 128) >> 8) + 128;
    yy = Y < 0 ? 0 : Y > 255 ? 255 : Y;
    cb = Cb < 0 ? 0 : Cb > 255 ? 255 : Cb;
    cr = Cr < 0 ? 0 : Cr > 255 ? 255 : Cr;
  }
  void yuv_at(uint32_t x, uint32_t yc, int& yy, int& cb, int& cr) const {
    if (kind == kYuv420_8) {
      int Y = y[uint64_t(yc) * ys + x];
      const uint8_t* cp = c + uint64_t(yc >> 1) * cs + uint64_t(x >> 1) * 2;
      int Cb = cp[0], Cr = cp[1];
      if (!full_range) {
        Y = (Y - 16) * 255 / 219;
        Cb = 128 + (Cb - 128) * 255 / 224;
        Cr = 128 + (Cr - 128) * 255 / 224;
      }
      yy = Y < 0 ? 0 : Y > 255 ? 255 : Y;
      cb = Cb < 0 ? 0 : Cb > 255 ? 255 : Cb;
      cr = Cr < 0 ? 0 : Cr > 255 ? 255 : Cr;
    } else if (kind == kYuv420_10) {
      const uint8_t* yp = y + uint64_t(yc) * ys + uint64_t(x) * 2;
      uint16_t yw;
      std::memcpy(&yw, yp, 2);
      const uint8_t* cp = c + uint64_t(yc >> 1) * cs + uint64_t(x >> 1) * 4;
      uint16_t cw[2];
      std::memcpy(cw, cp, 4);
      int Y = int(yw >> 6), Cb = int(cw[0] >> 6), Cr = int(cw[1] >> 6);
      if (!full_range) {
        Y = (Y - 64) * 1023 / 876;
        Cb = 512 + (Cb - 512) * 1023 / 896;
        Cr = 512 + (Cr - 512) * 1023 / 896;
      }
      yy = (Y * 255 + 511) / 1023;
      cb = (Cb * 255 + 511) / 1023;
      cr = (Cr * 255 + 511) / 1023;
    } else if (kind == kRgb32) {
      rgb_at(x, yc, yy, cb, cr);
    } else {
      int Y = y[uint64_t(yc) * ys + x];
      yy = Y, cb = 128, cr = 128;
    }
  }
};

// AAN fixed-point reciprocal quantization table for integer FDCT.
constexpr int64_t kDctScaleShift = 30;
constexpr int64_t kDctRound = 1LL << (kDctScaleShift - 1);

void make_inv_quant(const uint8_t qzz[64], int64_t inv_q[64]) {
  static constexpr double kAanScale[8] = {
      1.0,
      1.3870398453221475,
      1.3065629648763766,
      1.1758756024193588,
      1.0,
      0.7856949583871022,
      0.5411961001461971,
      0.2758993792829430,
  };
  for (int k = 0; k < 64; ++k) {
    const int nat = kZigzag[k];
    const int v = nat >> 3;
    const int u = nat & 7;
    // Rows are shifted left by 2 before column pass, and AAN adds a factor of 8.
    const double denom = 32.0 * kAanScale[u] * kAanScale[v] * static_cast<double>(qzz[k]);
    inv_q[k] = static_cast<int64_t>(std::llround(static_cast<double>(1LL << kDctScaleShift) / denom));
  }
}

// Separable integer AAN 8x8 FDCT (rows then columns) + reciprocal quantization.
void fdct(const int in[64], const int64_t inv_q[64], int out[64]) {
  static constexpr int32_t kC0382 = 1567;  // round(0.382683433 * 4096)
  static constexpr int32_t kC0541 = 2217;  // round(0.541196100 * 4096)
  static constexpr int32_t kC0707 = 2896;  // round(0.707106781 * 4096)
  static constexpr int32_t kC1306 = 5352;  // round(1.306562965 * 4096)
  static constexpr int32_t kFixHalf = 1 << 11;

  int32_t ws[64];
  int32_t f[64];
#if defined(__ARM_NEON)
  const int32x4_t v_c0382 = vdupq_n_s32(kC0382);
  const int32x4_t v_c0541 = vdupq_n_s32(kC0541);
  const int32x4_t v_c0707 = vdupq_n_s32(kC0707);
  const int32x4_t v_c1306 = vdupq_n_s32(kC1306);
  const int32x4_t v_half = vdupq_n_s32(kFixHalf);
  // Pass 1: rows (keep 2 extra fractional bits) via 4x4 NEON transposes.
  for (int band = 0; band < 8; band += 4) {
    const int* b = in + band * 8;
    auto transpose4x4 = [](int32x4_t& a0, int32x4_t& a1, int32x4_t& a2, int32x4_t& a3) {
      const int32x4_t t0 = vtrn1q_s32(a0, a1);
      const int32x4_t t1 = vtrn2q_s32(a0, a1);
      const int32x4_t t2 = vtrn1q_s32(a2, a3);
      const int32x4_t t3 = vtrn2q_s32(a2, a3);
      a0 = vcombine_s32(vget_low_s32(t0), vget_low_s32(t2));
      a1 = vcombine_s32(vget_low_s32(t1), vget_low_s32(t3));
      a2 = vcombine_s32(vget_high_s32(t0), vget_high_s32(t2));
      a3 = vcombine_s32(vget_high_s32(t1), vget_high_s32(t3));
    };
    int32x4_t c0 = vld1q_s32(b + 0 * 8), c1 = vld1q_s32(b + 1 * 8);
    int32x4_t c2 = vld1q_s32(b + 2 * 8), c3 = vld1q_s32(b + 3 * 8);
    transpose4x4(c0, c1, c2, c3);
    int32x4_t c4 = vld1q_s32(b + 0 * 8 + 4), c5 = vld1q_s32(b + 1 * 8 + 4);
    int32x4_t c6 = vld1q_s32(b + 2 * 8 + 4), c7 = vld1q_s32(b + 3 * 8 + 4);
    transpose4x4(c4, c5, c6, c7);

    const int32x4_t t0 = vaddq_s32(c0, c7);
    const int32x4_t t7 = vsubq_s32(c0, c7);
    const int32x4_t t1 = vaddq_s32(c1, c6);
    const int32x4_t t6 = vsubq_s32(c1, c6);
    const int32x4_t t2 = vaddq_s32(c2, c5);
    const int32x4_t t5 = vsubq_s32(c2, c5);
    const int32x4_t t3 = vaddq_s32(c3, c4);
    const int32x4_t t4 = vsubq_s32(c3, c4);

    const int32x4_t t10 = vaddq_s32(t0, t3);
    const int32x4_t t13 = vsubq_s32(t0, t3);
    const int32x4_t t11 = vaddq_s32(t1, t2);
    const int32x4_t t12 = vsubq_s32(t1, t2);

    int32x4_t d0 = vshlq_n_s32(vaddq_s32(t10, t11), 2);
    int32x4_t d4 = vshlq_n_s32(vsubq_s32(t10, t11), 2);
    const int32x4_t z1 = vshrq_n_s32(vmlaq_s32(v_half, vaddq_s32(t12, t13), v_c0707), 12);
    int32x4_t d2 = vshlq_n_s32(vaddq_s32(t13, z1), 2);
    int32x4_t d6 = vshlq_n_s32(vsubq_s32(t13, z1), 2);

    const int32x4_t o10 = vaddq_s32(t4, t5);
    const int32x4_t o11 = vaddq_s32(t5, t6);
    const int32x4_t o12 = vaddq_s32(t6, t7);
    const int32x4_t z5 = vshrq_n_s32(vmlaq_s32(v_half, vsubq_s32(o10, o12), v_c0382), 12);
    const int32x4_t z2 = vaddq_s32(vshrq_n_s32(vmlaq_s32(v_half, v_c0541, o10), 12), z5);
    const int32x4_t z4 = vaddq_s32(vshrq_n_s32(vmlaq_s32(v_half, v_c1306, o12), 12), z5);
    const int32x4_t z3 = vshrq_n_s32(vmlaq_s32(v_half, o11, v_c0707), 12);
    const int32x4_t z11 = vaddq_s32(t7, z3);
    const int32x4_t z13 = vsubq_s32(t7, z3);

    int32x4_t d5 = vshlq_n_s32(vaddq_s32(z13, z2), 2);
    int32x4_t d3 = vshlq_n_s32(vsubq_s32(z13, z2), 2);
    int32x4_t d1 = vshlq_n_s32(vaddq_s32(z11, z4), 2);
    int32x4_t d7 = vshlq_n_s32(vsubq_s32(z11, z4), 2);

    transpose4x4(d0, d1, d2, d3);
    transpose4x4(d4, d5, d6, d7);
    int32_t* o = ws + band * 8;
    vst1q_s32(o + 0 * 8, d0);
    vst1q_s32(o + 1 * 8, d1);
    vst1q_s32(o + 2 * 8, d2);
    vst1q_s32(o + 3 * 8, d3);
    vst1q_s32(o + 0 * 8 + 4, d4);
    vst1q_s32(o + 1 * 8 + 4, d5);
    vst1q_s32(o + 2 * 8 + 4, d6);
    vst1q_s32(o + 3 * 8 + 4, d7);
  }
  // Pass 2: columns.
  for (int col = 0; col < 8; col += 4) {
    const int32x4_t r0 = vld1q_s32(ws + 0 * 8 + col);
    const int32x4_t r1 = vld1q_s32(ws + 1 * 8 + col);
    const int32x4_t r2 = vld1q_s32(ws + 2 * 8 + col);
    const int32x4_t r3 = vld1q_s32(ws + 3 * 8 + col);
    const int32x4_t r4 = vld1q_s32(ws + 4 * 8 + col);
    const int32x4_t r5 = vld1q_s32(ws + 5 * 8 + col);
    const int32x4_t r6 = vld1q_s32(ws + 6 * 8 + col);
    const int32x4_t r7 = vld1q_s32(ws + 7 * 8 + col);

    const int32x4_t t0 = vaddq_s32(r0, r7);
    const int32x4_t t7 = vsubq_s32(r0, r7);
    const int32x4_t t1 = vaddq_s32(r1, r6);
    const int32x4_t t6 = vsubq_s32(r1, r6);
    const int32x4_t t2 = vaddq_s32(r2, r5);
    const int32x4_t t5 = vsubq_s32(r2, r5);
    const int32x4_t t3 = vaddq_s32(r3, r4);
    const int32x4_t t4 = vsubq_s32(r3, r4);

    const int32x4_t t10 = vaddq_s32(t0, t3);
    const int32x4_t t13 = vsubq_s32(t0, t3);
    const int32x4_t t11 = vaddq_s32(t1, t2);
    const int32x4_t t12 = vsubq_s32(t1, t2);

    vst1q_s32(f + 0 * 8 + col, vaddq_s32(t10, t11));
    vst1q_s32(f + 4 * 8 + col, vsubq_s32(t10, t11));

    const int32x4_t z1 = vshrq_n_s32(vmlaq_s32(v_half, vaddq_s32(t12, t13), v_c0707), 12);
    vst1q_s32(f + 2 * 8 + col, vaddq_s32(t13, z1));
    vst1q_s32(f + 6 * 8 + col, vsubq_s32(t13, z1));

    const int32x4_t o10 = vaddq_s32(t4, t5);
    const int32x4_t o11 = vaddq_s32(t5, t6);
    const int32x4_t o12 = vaddq_s32(t6, t7);
    const int32x4_t z5 = vshrq_n_s32(vmlaq_s32(v_half, vsubq_s32(o10, o12), v_c0382), 12);
    const int32x4_t z2 = vaddq_s32(vshrq_n_s32(vmlaq_s32(v_half, v_c0541, o10), 12), z5);
    const int32x4_t z4 = vaddq_s32(vshrq_n_s32(vmlaq_s32(v_half, v_c1306, o12), 12), z5);
    const int32x4_t z3 = vshrq_n_s32(vmlaq_s32(v_half, o11, v_c0707), 12);
    const int32x4_t z11 = vaddq_s32(t7, z3);
    const int32x4_t z13 = vsubq_s32(t7, z3);

    vst1q_s32(f + 5 * 8 + col, vaddq_s32(z13, z2));
    vst1q_s32(f + 3 * 8 + col, vsubq_s32(z13, z2));
    vst1q_s32(f + 1 * 8 + col, vaddq_s32(z11, z4));
    vst1q_s32(f + 7 * 8 + col, vsubq_s32(z11, z4));
  }
#else
  // Pass 1: rows (keep 2 extra fractional bits).
  for (int row = 0; row < 8; ++row) {
    const int* s = in + row * 8;
    int32_t* d = ws + row * 8;
    const int32_t t0 = s[0] + s[7];
    const int32_t t7 = s[0] - s[7];
    const int32_t t1 = s[1] + s[6];
    const int32_t t6 = s[1] - s[6];
    const int32_t t2 = s[2] + s[5];
    const int32_t t5 = s[2] - s[5];
    const int32_t t3 = s[3] + s[4];
    const int32_t t4 = s[3] - s[4];

    const int32_t t10 = t0 + t3;
    const int32_t t13 = t0 - t3;
    const int32_t t11 = t1 + t2;
    const int32_t t12 = t1 - t2;

    d[0] = (t10 + t11) << 2;
    d[4] = (t10 - t11) << 2;

    const int32_t z1 = ((t12 + t13) * kC0707 + kFixHalf) >> 12;
    d[2] = (t13 + z1) << 2;
    d[6] = (t13 - z1) << 2;

    const int32_t o10 = t4 + t5;
    const int32_t o11 = t5 + t6;
    const int32_t o12 = t6 + t7;
    const int32_t z5 = ((o10 - o12) * kC0382 + kFixHalf) >> 12;
    const int32_t z2 = ((kC0541 * o10 + kFixHalf) >> 12) + z5;
    const int32_t z4 = ((kC1306 * o12 + kFixHalf) >> 12) + z5;
    const int32_t z3 = (o11 * kC0707 + kFixHalf) >> 12;
    const int32_t z11 = t7 + z3;
    const int32_t z13 = t7 - z3;

    d[5] = (z13 + z2) << 2;
    d[3] = (z13 - z2) << 2;
    d[1] = (z11 + z4) << 2;
    d[7] = (z11 - z4) << 2;
  }
  // Pass 2: columns.
  for (int col = 0; col < 8; ++col) {
    const int32_t t0 = ws[0 * 8 + col] + ws[7 * 8 + col];
    const int32_t t7 = ws[0 * 8 + col] - ws[7 * 8 + col];
    const int32_t t1 = ws[1 * 8 + col] + ws[6 * 8 + col];
    const int32_t t6 = ws[1 * 8 + col] - ws[6 * 8 + col];
    const int32_t t2 = ws[2 * 8 + col] + ws[5 * 8 + col];
    const int32_t t5 = ws[2 * 8 + col] - ws[5 * 8 + col];
    const int32_t t3 = ws[3 * 8 + col] + ws[4 * 8 + col];
    const int32_t t4 = ws[3 * 8 + col] - ws[4 * 8 + col];

    const int32_t t10 = t0 + t3;
    const int32_t t13 = t0 - t3;
    const int32_t t11 = t1 + t2;
    const int32_t t12 = t1 - t2;

    f[0 * 8 + col] = t10 + t11;
    f[4 * 8 + col] = t10 - t11;

    const int32_t z1 = ((t12 + t13) * kC0707 + kFixHalf) >> 12;
    f[2 * 8 + col] = t13 + z1;
    f[6 * 8 + col] = t13 - z1;

    const int32_t o10 = t4 + t5;
    const int32_t o11 = t5 + t6;
    const int32_t o12 = t6 + t7;
    const int32_t z5 = ((o10 - o12) * kC0382 + kFixHalf) >> 12;
    const int32_t z2 = ((kC0541 * o10 + kFixHalf) >> 12) + z5;
    const int32_t z4 = ((kC1306 * o12 + kFixHalf) >> 12) + z5;
    const int32_t z3 = (o11 * kC0707 + kFixHalf) >> 12;
    const int32_t z11 = t7 + z3;
    const int32_t z13 = t7 - z3;

    f[5 * 8 + col] = z13 + z2;
    f[3 * 8 + col] = z13 - z2;
    f[1 * 8 + col] = z11 + z4;
    f[7 * 8 + col] = z11 - z4;
  }
#endif

  for (int k = 0; k < 64; ++k) {
    const int64_t p = static_cast<int64_t>(f[kZigzag[k]]) * inv_q[k];
    int v = p >= 0 ? static_cast<int>((p + kDctRound) >> kDctScaleShift)
                   : -static_cast<int>((-p + kDctRound) >> kDctScaleShift);
    if (k == 0) {
      if (v > 1023) v = 1023;
      if (v < -1024) v = -1024;
    } else {
      if (v > 1023) v = 1023;
      if (v < -1023) v = -1023;
    }
    out[k] = v;
  }
}

int magnitude_category(int v) {
  const unsigned a = static_cast<unsigned>(v < 0 ? -v : v);
  return a ? (32 - __builtin_clz(a)) : 0;
}

void encode_block(Writer& w, const int coef[64], const Huffman& dc, const Huffman& ac, int& prev_dc) {
  const int diff = coef[0] - prev_dc;
  prev_dc = coef[0];
  const int cat = magnitude_category(diff);
  if (cat > 11) return;  // cannot be coded in baseline; caller's quant tables are pathological
  w.entropy_bits(dc.code[cat], dc.bits[cat]);
  if (cat) {
    const int bits = diff >= 0 ? diff : diff + (1 << cat) - 1;
    w.entropy_bits(static_cast<uint32_t>(bits), cat);
  }
  int run = 0;
  for (int k = 1; k < 64; ++k) {
    const int v = coef[k];
    if (v == 0) {
      ++run;
      continue;
    }
    while (run >= 16) {
      w.entropy_bits(ac.code[0xf0], ac.bits[0xf0]);
      run -= 16;
    }
    const int n = magnitude_category(v);
    if (n > 10) return;
    const uint8_t sym = static_cast<uint8_t>((run << 4) | n);
    w.entropy_bits(ac.code[sym], ac.bits[sym]);
    const int bits = v >= 0 ? v : v + (1 << n) - 1;
    w.entropy_bits(static_cast<uint32_t>(bits), n);
    run = 0;
  }
  if (run) w.entropy_bits(ac.code[0x00], ac.bits[0x00]);
}

void write_dqt(Writer& w, int id, const uint8_t q[64]) {
  w.u16be(0xffdb);
  w.u16be(67);
  w.byte(id & 0x0f);  // 8-bit precision, table id
  w.bytes(q, 64);
}

void write_dht(Writer& w, int cls, int id, const uint8_t bits[16], const uint8_t* vals, int n) {
  w.u16be(0xffc4);
  w.u16be(static_cast<uint16_t>(2 + 1 + 16 + n));
  w.byte(static_cast<uint8_t>((cls << 4) | id));
  w.bytes(bits, 16);
  w.bytes(vals, static_cast<size_t>(n));
}

void make_table(const uint16_t* q, const uint16_t* std_natural, uint8_t out_zz[64]) {
  bool any = false;
  if (q) {
    for (int k = 0; k < 64; ++k)
      if (q[k]) any = true;
  }
  for (int k = 0; k < 64; ++k) {
    int v = any ? q[k] : int(std_natural[kZigzag[k]]);
    if (v < 1) v = 1;
    if (v > 255) v = 255;
    out_zz[k] = static_cast<uint8_t>(v);
  }
}

}  // namespace

bool can_encode(uint32_t pixel_format) {
  switch (pixel_format) {
    case fourcc("420f"):
    case fourcc("420v"):
    case fourcc("xf20"):
    case fourcc("x420"):
    case fourcc("BGRA"):
    case fourcc("RGBA"):
    case fourcc("ARGB"):
    case 0x20:
    case fourcc("L008"):
      return true;
    default:
      return false;
  }
}

size_t encode_jpeg(const Surface& src, const EncodeOptions& opt, uint8_t* out, size_t cap) {
  Source s = Source::of(src);
  if (!s.ok() || !out) return 0;
  const uint32_t w = opt.width ? opt.width : s.w;
  const uint32_t h = opt.height ? opt.height : s.h;
  if (!w || !h || uint64_t(opt.x) + w > s.w || uint64_t(opt.y) + h > s.h) return 0;
  const uint8_t sub = opt.subsampling;
  int hsam = 1, vsam = 1;
  switch (sub) {
    case 0: hsam = 1, vsam = 1; break;
    case 1: hsam = 2, vsam = 1; break;
    case 3: hsam = 2, vsam = 2; break;
    case 4: hsam = 4, vsam = 1; break;
    default: return 0;
  }
  const int mcu_w = 8 * hsam, mcu_h = 8 * vsam;

  uint8_t qy[64], qc[64];
  make_table(opt.luma_quant, kStdLuma, qy);
  make_table(opt.chroma_quant, kStdChroma, qc);

  Huffman dc_y, ac_y, dc_c, ac_c;
  if (!build_huffman(dc_y, kDcLumaBits, kDcLumaVals, 12) ||
      !build_huffman(ac_y, kAcLumaBits, kAcLumaVals, 162) ||
      !build_huffman(dc_c, kDcChromaBits, kDcChromaVals, 12) ||
      !build_huffman(ac_c, kAcChromaBits, kAcChromaVals, 162))
    return 0;

  int64_t inv_qy[64], inv_qc[64];
  make_inv_quant(qy, inv_qy);
  make_inv_quant(qc, inv_qc);

  Writer wr(out, cap);
  // Start of image and JFIF header.
  static const uint8_t kJfif[18] = {0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 'J',  'F',  'I',  'F',
                                    0x00, 0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01};
  // (The three trailing zeros of the APP0 payload follow: density 1x1, thumb 0x0.)
  wr.bytes(kJfif, sizeof kJfif);
  wr.byte(0x00);
  wr.byte(0x00);

  write_dqt(wr, 0, qy);
  write_dqt(wr, 1, qc);

  // SOF0
  wr.u16be(0xffc0);
  wr.u16be(17);
  wr.byte(8);
  wr.u16be(static_cast<uint16_t>(h));
  wr.u16be(static_cast<uint16_t>(w));
  wr.byte(3);
  wr.byte(1);
  wr.byte(static_cast<uint8_t>((hsam << 4) | vsam));
  wr.byte(0);
  wr.byte(2);
  wr.byte(0x11);
  wr.byte(1);
  wr.byte(3);
  wr.byte(0x11);
  wr.byte(1);

  write_dht(wr, 0, 0, kDcLumaBits, kDcLumaVals, 12);
  write_dht(wr, 1, 0, kAcLumaBits, kAcLumaVals, 162);
  write_dht(wr, 0, 1, kDcChromaBits, kDcChromaVals, 12);
  write_dht(wr, 1, 1, kAcChromaBits, kAcChromaVals, 162);

  const uint32_t mcus_x = (w + mcu_w - 1) / mcu_w;
  const uint32_t mcus_y = (h + mcu_h - 1) / mcu_h;
  uint32_t strip_rows = 0, actual_strips = 0;
  if (s.kind == Source::kYuv420_8 && (sub == 0 || sub == 3) && mcus_y >= 16 && uint64_t(w) * h >= 256 * 256) {
    uint32_t num_strips = std::min<uint32_t>(mcus_y, 10);
    strip_rows = (mcus_y + num_strips - 1) / num_strips;
    while (uint64_t(strip_rows) * mcus_x > 65535 && strip_rows > 1)
      strip_rows = std::max<uint32_t>(1, 65535u / mcus_x);
    actual_strips = (mcus_y + strip_rows - 1) / strip_rows;
    if (actual_strips > 1 && uint64_t(strip_rows) * mcus_x <= 65535) {
      wr.u16be(0xffdd);
      wr.u16be(4);
      wr.u16be(static_cast<uint16_t>(strip_rows * mcus_x));
    } else {
      actual_strips = 0;
    }
  }

  // SOS
  wr.u16be(0xffda);
  wr.u16be(12);
  wr.byte(3);
  wr.byte(1);
  wr.byte(0x00);
  wr.byte(2);
  wr.byte(0x11);
  wr.byte(3);
  wr.byte(0x11);
  wr.byte(0);
  wr.byte(63);
  wr.byte(0);

  int prev_y = 0, prev_cb = 0, prev_cr = 0;
  const int blocks_x = hsam, blocks_y = vsam;
  int yblock[64], cbb[64], crb[64], coef[64];

  auto load_luma_block = [&](uint32_t ox, uint32_t oy) {
    for (int j = 0; j < 8; ++j) {
      uint32_t py = oy + j;
      if (py >= h) py = h - 1;
      for (int i = 0; i < 8; ++i) {
        uint32_t px = ox + i;
        if (px >= w) px = w - 1;
        int Y, Cb, Cr;
        s.yuv_at(opt.x + px, opt.y + py, Y, Cb, Cr);
        yblock[j * 8 + i] = Y - 128;
      }
    }
  };
  auto load_chroma_block = [&](uint32_t ox, uint32_t oy, uint32_t sh, uint32_t sv, bool want_cr, int* out) {
    for (int j = 0; j < 8; ++j) {
      uint32_t py = oy + uint32_t(j) * sv;
      for (int i = 0; i < 8; ++i) {
        uint32_t px = ox + uint32_t(i) * sh;
        int sum = 0;
        for (uint32_t dy = 0; dy < sv; ++dy) {
          for (uint32_t dx = 0; dx < sh; ++dx) {
            uint32_t qx = px + dx, qy = py + dy;
            if (qx >= w) qx = w - 1;
            if (qy >= h) qy = h - 1;
            int Y, Cb, Cr;
            s.yuv_at(opt.x + qx, opt.y + qy, Y, Cb, Cr);
            sum += want_cr ? Cr : Cb;
          }
        }
        const int avg = (sum + static_cast<int>(sh * sv) / 2) / static_cast<int>(sh * sv);
        out[j * 8 + i] = avg - 128;
      }
    }
  };

  if (s.kind == Source::kYuv420_8 && (sub == 0 || sub == 3)) {
    int ylut[256], clut[256];
    for (int i = 0; i < 256; ++i) {
      if (s.full_range) {
        ylut[i] = i - 128;
        clut[i] = i - 128;
      } else {
        int Y = (i - 16) * 255 / 219;
        int C = 128 + (i - 128) * 255 / 224;
        ylut[i] = (Y < 0 ? 0 : Y > 255 ? 255 : Y) - 128;
        clut[i] = (C < 0 ? 0 : C > 255 ? 255 : C) - 128;
      }
    }
    const uint32_t max_x = s.w - 1;
    const uint32_t max_y = s.h - 1;
    auto encode_mcu_rows = [&](Writer& dst_wr, uint32_t my_begin, uint32_t my_end, bool stop_on_err) {
      int py_dc = 0, pcb_dc = 0, pcr_dc = 0;
      int yb[64], cb_blk[64], cr_blk[64], cf[64];
      auto load_y_blk = [&](uint32_t ox, uint32_t oy) {
        const bool fast = (ox + 7 < w) && (oy + 7 < h);
        if (fast) {
          for (int j = 0; j < 8; ++j) {
            const uint8_t* row = s.y + static_cast<uint64_t>(opt.y + oy + j) * s.ys + (opt.x + ox);
            int* dst = yb + j * 8;
            for (int i = 0; i < 8; ++i) dst[i] = ylut[row[i]];
          }
        } else {
          for (int j = 0; j < 8; ++j) {
            uint32_t py = oy + j;
            if (py >= h) py = h - 1;
            const uint8_t* row = s.y + static_cast<uint64_t>(opt.y + py) * s.ys;
            int* dst = yb + j * 8;
            for (int i = 0; i < 8; ++i) {
              uint32_t px = ox + i;
              if (px >= w) px = w - 1;
              dst[i] = ylut[row[opt.x + px]];
            }
          }
        }
      };
      if (sub == 0) {
        for (uint32_t my = my_begin; my < my_end && (!stop_on_err || dst_wr.ok()); ++my) {
          const uint32_t oy = my * 8;
          for (uint32_t mx = 0; mx < mcus_x && (!stop_on_err || dst_wr.ok()); ++mx) {
            const uint32_t ox = mx * 8;
            load_y_blk(ox, oy);
            fdct(yb, inv_qy, cf);
            encode_block(dst_wr, cf, dc_y, ac_y, py_dc);
            const bool fast_c = (ox + 7 < w) && (oy + 7 < h) && ((opt.x & 1) == 0) && ((opt.y & 1) == 0);
            if (fast_c) {
              for (int j = 0; j < 8; ++j) {
                const uint8_t* cr = s.c + static_cast<uint64_t>((opt.y + oy + j) >> 1) * s.cs + (opt.x + ox);
                int* cb_dst = cb_blk + j * 8;
                int* cr_dst = cr_blk + j * 8;
                for (int i = 0; i < 8; i += 2) {
                  const int cbv = clut[cr[i]];
                  const int crv = clut[cr[i + 1]];
                  cb_dst[i] = cbv;
                  cb_dst[i + 1] = cbv;
                  cr_dst[i] = crv;
                  cr_dst[i + 1] = crv;
                }
              }
            } else {
              for (int j = 0; j < 8; ++j) {
                uint32_t py = oy + j;
                if (py >= h) py = h - 1;
                const uint32_t sy = std::min(opt.y + py, max_y);
                const uint8_t* cr = s.c + static_cast<uint64_t>(sy >> 1) * s.cs;
                int* cb_dst = cb_blk + j * 8;
                int* cr_dst = cr_blk + j * 8;
                for (int i = 0; i < 8; ++i) {
                  uint32_t px = ox + i;
                  if (px >= w) px = w - 1;
                  const uint32_t sx = std::min(opt.x + px, max_x);
                  const uint8_t* cp = cr + (sx >> 1) * 2;
                  cb_dst[i] = clut[cp[0]];
                  cr_dst[i] = clut[cp[1]];
                }
              }
            }
            fdct(cb_blk, inv_qc, cf);
            encode_block(dst_wr, cf, dc_c, ac_c, pcb_dc);
            fdct(cr_blk, inv_qc, cf);
            encode_block(dst_wr, cf, dc_c, ac_c, pcr_dc);
          }
        }
      } else {
        // sub == 3 (4:2:0): 16x16 MCU maps directly to an 8x8 chroma block when origin is even.
        const bool aligned = ((opt.x & 1) == 0) && ((opt.y & 1) == 0);
        for (uint32_t my = my_begin; my < my_end && (!stop_on_err || dst_wr.ok()); ++my) {
          const uint32_t oy = my * 16;
          for (uint32_t mx = 0; mx < mcus_x && (!stop_on_err || dst_wr.ok()); ++mx) {
            const uint32_t ox = mx * 16;
            for (int by = 0; by < 2; ++by) {
              for (int bx = 0; bx < 2; ++bx) {
                load_y_blk(ox + bx * 8, oy + by * 8);
                fdct(yb, inv_qy, cf);
                encode_block(dst_wr, cf, dc_y, ac_y, py_dc);
              }
            }
            if (aligned && (ox + 15 < w) && (oy + 15 < h)) {
              for (int j = 0; j < 8; ++j) {
                const uint8_t* cr =
                    s.c + static_cast<uint64_t>((opt.y + oy + j * 2) >> 1) * s.cs + (opt.x + ox);
                int* cb_dst = cb_blk + j * 8;
                int* cr_dst = cr_blk + j * 8;
                for (int i = 0; i < 8; ++i) {
                  cb_dst[i] = clut[cr[i * 2]];
                  cr_dst[i] = clut[cr[i * 2 + 1]];
                }
              }
            } else {
              for (int j = 0; j < 8; ++j) {
                const uint32_t py0 = std::min(oy + uint32_t(j) * 2, h - 1);
                const uint32_t py1 = std::min(oy + uint32_t(j) * 2 + 1, h - 1);
                const uint8_t* r0 = s.c + static_cast<uint64_t>((opt.y + py0) >> 1) * s.cs;
                const uint8_t* r1 = s.c + static_cast<uint64_t>((opt.y + py1) >> 1) * s.cs;
                for (int i = 0; i < 8; ++i) {
                  const uint32_t px0 = std::min(ox + uint32_t(i) * 2, w - 1);
                  const uint32_t px1 = std::min(ox + uint32_t(i) * 2 + 1, w - 1);
                  const uint32_t sx0 = (opt.x + px0) >> 1, sx1 = (opt.x + px1) >> 1;
                  const int cb = (r0[sx0 * 2] + r0[sx1 * 2] + r1[sx0 * 2] + r1[sx1 * 2] + 2) >> 2;
                  const int cr = (r0[sx0 * 2 + 1] + r0[sx1 * 2 + 1] + r1[sx0 * 2 + 1] + r1[sx1 * 2 + 1] + 2) >> 2;
                  cb_blk[j * 8 + i] = clut[cb];
                  cr_blk[j * 8 + i] = clut[cr];
                }
              }
            }
            fdct(cb_blk, inv_qc, cf);
            encode_block(dst_wr, cf, dc_c, ac_c, pcb_dc);
            fdct(cr_blk, inv_qc, cf);
            encode_block(dst_wr, cf, dc_c, ac_c, pcr_dc);
          }
        }
      }
    };

    if (actual_strips > 1) {
      std::vector<std::vector<uint8_t>> strips(actual_strips);
      std::vector<size_t> strip_sizes(actual_strips, 0);
      const size_t est = std::max<size_t>(4096, (uint64_t(w) * h) / (actual_strips * 2));
      struct StripJob {
        decltype(encode_mcu_rows)* fn;
        std::vector<std::vector<uint8_t>>* strips;
        std::vector<size_t>* sizes;
        uint32_t strip_rows, mcus_y;
        size_t est;
      } job{&encode_mcu_rows, &strips, &strip_sizes, strip_rows, mcus_y, est};
      JpegPool::run(int(actual_strips), [](void* ctx, int first, int last) {
        StripJob& j = *static_cast<StripJob*>(ctx);
        for (int si = first; si < last; ++si) {
          const uint32_t y0 = uint32_t(si) * j.strip_rows;
          const uint32_t y1 = std::min(j.mcus_y, y0 + j.strip_rows);
          Writer sw((*j.strips)[si], j.est);
          (*j.fn)(sw, y0, y1, false);
          sw.entropy_flush();
          (*j.sizes)[si] = sw.size();
        }
      }, &job);
      for (uint32_t si = 0; si < actual_strips && wr.ok(); ++si) {
        wr.bytes(strips[si].data(), strip_sizes[si]);
        if (si + 1 < actual_strips) {
          wr.byte(0xff);
          wr.byte(static_cast<uint8_t>(0xd0 | (si & 7)));
        }
      }
      wr.u16be(0xffd9);
      return wr.ok() ? wr.size() : 0;
    }
    encode_mcu_rows(wr, 0, mcus_y, true);
  } else {
    for (uint32_t my = 0; my < mcus_y && wr.ok(); ++my) {
      for (uint32_t mx = 0; mx < mcus_x && wr.ok(); ++mx) {
        const uint32_t mcu_x = mx * mcu_w, mcu_y = my * mcu_h;
        for (int by = 0; by < blocks_y; ++by) {
          for (int bx = 0; bx < blocks_x; ++bx) {
            load_luma_block(mcu_x + bx * 8, mcu_y + by * 8);
            fdct(yblock, inv_qy, coef);
            encode_block(wr, coef, dc_y, ac_y, prev_y);
          }
        }
        load_chroma_block(mcu_x, mcu_y, hsam, vsam, false, cbb);
        fdct(cbb, inv_qc, coef);
        encode_block(wr, coef, dc_c, ac_c, prev_cb);
        load_chroma_block(mcu_x, mcu_y, hsam, vsam, true, crb);
        fdct(crb, inv_qc, coef);
        encode_block(wr, coef, dc_c, ac_c, prev_cr);
      }
    }
  }
  wr.entropy_flush();
  wr.u16be(0xffd9);
  if (!wr.ok()) return 0;
  return wr.size();
}

namespace {

struct HuffDec {
  uint8_t counts[17] = {};
  uint16_t first_code[17] = {};
  int first_index[17] = {};
  uint8_t vals[256] = {};
  int nvals = 0;
  bool valid = false;
};

bool build_decoder(HuffDec& h, const uint8_t bits[16], const uint8_t* vals, int n) {
  std::memset(&h, 0, sizeof h);
  if (n < 1 || n > 256) return false;
  int code = 0, idx = 0;
  for (int len = 1; len <= 16; ++len) {
    const int count = bits[len - 1];
    if (idx + count > n || idx + count > 256) return false;
    h.counts[len] = static_cast<uint8_t>(count);
    h.first_code[len] = static_cast<uint16_t>(code);
    h.first_index[len] = idx;
    if (len == 16 && code + count > 0x10000) return false;
    idx += count;
    code = (code + count) << 1;
  }
  if (idx != n) return false;
  std::memcpy(h.vals, vals, static_cast<size_t>(n));
  h.nvals = n;
  h.valid = true;
  return true;
}

struct BitReader {
  const uint8_t* p;
  size_t n, pos = 0;
  uint8_t acc = 0;
  int nbits = 0;
  bool err = false;

  uint8_t next_data_byte() {
    while (pos < n) {
      const uint8_t b = p[pos++];
      if (b != 0xff) return b;
      if (pos < n && p[pos] == 0x00) {
        ++pos;
        return 0xff;
      }
      --pos;  // a marker: leave it for the caller and run out of data
      err = true;
      return 0;
    }
    err = true;
    return 0;
  }
  int bit() {
    if (!nbits) {
      acc = next_data_byte();
      if (err) return 0;
      nbits = 8;
    }
    const int b = (acc >> 7) & 1;
    acc = static_cast<uint8_t>(acc << 1);
    --nbits;
    return b;
  }
  int bits(int s) {
    int v = 0;
    for (int i = 0; i < s; ++i) v = (v << 1) | bit();
    return v;
  }
};

int decode_huff(BitReader& br, const HuffDec& h) {
  if (!h.valid) {
    br.err = true;
    return -1;
  }
  int code = 0;
  for (int len = 1; len <= 16; ++len) {
    code = (code << 1) | br.bit();
    if (br.err) return -1;
    const int count = h.counts[len];
    if (count && code >= h.first_code[len] && code - h.first_code[len] < count)
      return h.vals[h.first_index[len] + code - h.first_code[len]];
  }
  br.err = true;
  return -1;
}

int receive_extend(BitReader& br, int s) {
  if (!s) return 0;
  int v = br.bits(s);
  if (v < (1 << (s - 1))) v += (-1 << s) + 1;
  return v;
}

void idct(const int nat[64], double cosv[8][8], uint8_t out[64]) {
  // Separable inverse DCT: scale 0.5*C(u) horizontally, then 0.5*C(v) vertically.
  double tmp[64];
  for (int v = 0; v < 8; ++v) {
    for (int x = 0; x < 8; ++x) {
      double s = 0;
      for (int u = 0; u < 8; ++u) {
        const double cu = u == 0 ? 0.3535533905932738 : 0.5;
        s += nat[v * 8 + u] * cu * cosv[u][x];
      }
      tmp[v * 8 + x] = s;
    }
  }
  for (int y = 0; y < 8; ++y) {
    for (int x = 0; x < 8; ++x) {
      double s = 0;
      for (int v = 0; v < 8; ++v) {
        const double cv = v == 0 ? 0.3535533905932738 : 0.5;
        s += tmp[v * 8 + x] * cv * cosv[v][y];
      }
      const int val = static_cast<int>(std::floor(s + 128.5));
      out[y * 8 + x] = static_cast<uint8_t>(val < 0 ? 0 : val > 255 ? 255 : val);
    }
  }
}

struct Comp {
  int id = 0, hs = 1, vs = 1, qid = 0;
  int dc_tab = 0, ac_tab = 0;
  int stride = 0, height = 0;
  std::vector<uint8_t> px;
};

int clamp_idx(int v, int n) { return v < 0 ? 0 : v >= n ? n - 1 : v; }

}  // namespace

bool decode_jpeg(const uint8_t* data, size_t size, const SurfaceOut& dst,
                 uint32_t* jpeg_width, uint32_t* jpeg_height) {
  if (!data || size < 4 || data[0] != 0xff || data[1] != 0xd8) return false;
  uint8_t qtab[4][64] = {};
  bool qvalid[4] = {};
  HuffDec dct[4], act[4];
  Comp comps[4];
  int ncomp = 0, width = 0, height = 0, max_h = 1, max_v = 1;
  int restart = 0;
  size_t pos = 2;
  bool seen_sos = false;
  int scan_ns = 0, scan_idx[4] = {0}, scan_td[4] = {0}, scan_ta[4] = {0};
  size_t scan_pos = 0;
  bool scan_seen[4] = {};

  while (pos + 1 < size) {
    if (data[pos] != 0xff) return false;
    while (pos < size && data[pos] == 0xff) ++pos;
    if (pos >= size) return false;
    const uint8_t marker = data[pos++];
    if (marker == 0xd8 || marker == 0x01 || (marker >= 0xd0 && marker <= 0xd7)) continue;
    if (marker == 0xd9) break;
    if (pos + 2 > size) return false;
    const uint16_t len = static_cast<uint16_t>((data[pos] << 8) | data[pos + 1]);
    if (len < 2 || pos + len > size) return false;
    const uint8_t* seg = data + pos + 2;
    const size_t slen = len - 2;
    pos += len;
    if (marker == 0xdb) {
      size_t o = 0;
      while (o < slen) {
        if (o + 65 > slen) return false;
        const uint8_t pq = seg[o] >> 4, tq = seg[o] & 15;
        ++o;
        if (pq != 0 || tq > 3) return false;
        std::memcpy(qtab[tq], seg + o, 64);
        qvalid[tq] = true;
        o += 64;
      }
    } else if (marker == 0xc0) {
      if (slen < 6 || seg[0] != 8) return false;
      height = (seg[1] << 8) | seg[2];
      width = (seg[3] << 8) | seg[4];
      ncomp = seg[5];
      if (!width || !height || (ncomp != 1 && ncomp != 3) || slen < static_cast<size_t>(6 + 3 * ncomp))
        return false;  // only grayscale and three-component YCbCr are implemented
      max_h = max_v = 1;
      for (int i = 0; i < ncomp; ++i) {
        Comp& c = comps[i];
        c.id = seg[6 + 3 * i];
        const uint8_t hv = seg[7 + 3 * i];
        c.hs = hv >> 4;
        c.vs = hv & 15;
        c.qid = seg[8 + 3 * i];
        if (c.hs < 1 || c.hs > 4 || c.vs < 1 || c.vs > 4 || c.qid > 3 || !qvalid[c.qid])
          return false;
        max_h = std::max(max_h, c.hs);
        max_v = std::max(max_v, c.vs);
      }
    } else if (marker >= 0xc1 && marker <= 0xc3) {
      return false;  // non-baseline (extended/progressive/lossless)
    } else if (marker == 0xc4) {
      size_t o = 0;
      while (o < slen) {
        if (o + 17 > slen) return false;
        const uint8_t tc = seg[o] >> 4, th = seg[o] & 15;
        if (tc > 1 || th > 3) return false;
        uint8_t bits[16];
        std::memcpy(bits, seg + o + 1, 16);
        int sum = 0;
        for (int i = 0; i < 16; ++i) sum += bits[i];
        if (sum < 1 || sum > 256 || o + 17 + sum > slen) return false;
        if (tc == 0) {
          if (!build_decoder(dct[th], bits, seg + o + 17, sum)) return false;
        } else {
          if (!build_decoder(act[th], bits, seg + o + 17, sum)) return false;
        }
        o += 17 + static_cast<size_t>(sum);
      }
    } else if (marker == 0xdd) {
      if (slen < 2) return false;
      restart = (seg[0] << 8) | seg[1];
    } else if (marker == 0xda) {
      if (slen < 4) return false;
      scan_ns = seg[0];
      if (scan_ns < 1 || scan_ns > 4 || slen < static_cast<size_t>(1 + 2 * scan_ns + 3))
        return false;
      for (int i = 0; i < scan_ns; ++i) {
        const int cs = seg[1 + 2 * i], tabs = seg[2 + 2 * i];
        int found = -1;
        for (int k = 0; k < ncomp; ++k)
          if (comps[k].id == cs) found = k;
        if (found < 0 || scan_seen[found]) return false;  // unknown or duplicate component
        scan_seen[found] = true;
        const int td = tabs >> 4, ta = tabs & 15;
        if (td > 3 || ta > 3 || !dct[td].valid || !act[ta].valid) return false;
        scan_idx[i] = found;
        scan_td[i] = td;
        scan_ta[i] = ta;
        comps[found].dc_tab = td;
        comps[found].ac_tab = ta;
      }
      if (scan_ns != ncomp) return false;  // one interleaved scan must cover every component
      if (seg[1 + 2 * scan_ns] != 0 || seg[2 + 2 * scan_ns] != 63 ||
          seg[3 + 2 * scan_ns] != 0)
        return false;  // only the baseline sequential scan
      scan_pos = pos;
      seen_sos = true;
      break;
    } else if (marker == 0xc8) {
      return false;
    }
  }
  if (!seen_sos || ncomp < 1) return false;
  if (scan_ns == 1 && ncomp != 1) return false;

  // Component sample grids, padded to whole MCUs.
  const int sc_ns = scan_ns;
  int sh = 1, sv = 1;
  if (sc_ns == 1) {
    sh = comps[0].hs;
    sv = comps[0].vs;
  } else {
    sh = max_h;
    sv = max_v;
  }
  const int mcu_w = 8 * sh, mcu_h = 8 * sv;
  const int mcus_x = (width + mcu_w - 1) / mcu_w;
  const int mcus_y = (height + mcu_h - 1) / mcu_h;
  for (int i = 0; i < ncomp; ++i) {
    Comp& c = comps[i];
    c.stride = mcus_x * c.hs * 8;
    c.height = mcus_y * c.vs * 8;
    if (c.stride <= 0 || c.height <= 0) return false;
    const size_t bytes = static_cast<size_t>(c.stride) * static_cast<size_t>(c.height);
    if (bytes > (64u << 20)) return false;
    c.px.assign(bytes, 0);
  }

  double cosv[8][8];
  const double pi = 3.14159265358979323846;
  for (int u = 0; u < 8; ++u)
    for (int x = 0; x < 8; ++x) cosv[u][x] = std::cos((2.0 * x + 1.0) * u * pi / 16.0);

  BitReader br{data + scan_pos, size - scan_pos};
  int prev_dc[4] = {0, 0, 0, 0};
  uint8_t blk[64];
  int coef[64];
  int nat[64];

  auto decode_block = [&](int ci) {
    Comp& c = comps[ci];
    std::memset(coef, 0, sizeof coef);
    const int s = decode_huff(br, dct[c.dc_tab]);
    if (s < 0 || s > 11) {
      br.err = true;
      return;
    }
    prev_dc[ci] += receive_extend(br, s);
    coef[0] = prev_dc[ci];
    for (int k = 1; k < 64 && !br.err;) {
      const int rs = decode_huff(br, act[c.ac_tab]);
      if (rs < 0) return;
      const int r = rs >> 4, sz = rs & 15;
      if (sz == 0) {
        if (r == 15) {
          k += 16;
          continue;
        }
        break;
      }
      k += r;
      if (k >= 64) {
        br.err = true;
        return;
      }
      coef[k] = receive_extend(br, sz);
      ++k;
    }
    if (br.err) return;
    for (int k = 0; k < 64; ++k) nat[kZigzag[k]] = coef[k] * qtab[c.qid][k];
    idct(nat, cosv, blk);
  };

  const int total_mcus = mcus_x * mcus_y;
  int mcu_done = 0, mcu_in_restart = 0, rst_idx = 0;
  for (int my = 0; my < mcus_y && !br.err; ++my) {
    for (int mx = 0; mx < mcus_x && !br.err; ++mx) {
      for (int s = 0; s < sc_ns && !br.err; ++s) {
        const int ci = scan_idx[s];
        Comp& c = comps[ci];
        for (int by = 0; by < c.vs && !br.err; ++by) {
          for (int bx = 0; bx < c.hs && !br.err; ++bx) {
            decode_block(ci);
            if (br.err) break;
            const int ox = (mx * c.hs + bx) * 8;
            const int oy = (my * c.vs + by) * 8;
            for (int y = 0; y < 8; ++y)
              std::memcpy(c.px.data() + static_cast<size_t>(oy + y) * c.stride + ox, blk + y * 8, 8);
          }
        }
      }
      ++mcu_done;
      if (restart > 0 && ++mcu_in_restart == restart && mcu_done < total_mcus && !br.err) {
        br.nbits = 0;
        br.acc = 0;
        if (br.pos + 2 > br.n || br.p[br.pos] != 0xff || br.p[br.pos + 1] != (0xd0 | (rst_idx & 7))) {
          br.err = true;
          break;
        }
        br.pos += 2;
        std::memset(prev_dc, 0, sizeof prev_dc);
        mcu_in_restart = 0;
        rst_idx = (rst_idx + 1) & 7;
      }
    }
  }
  if (br.err) return false;

  if (jpeg_width) *jpeg_width = static_cast<uint32_t>(width);
  if (jpeg_height) *jpeg_height = static_cast<uint32_t>(height);
  const uint32_t fmt = dst.pixel_format;
  const bool is420f = fmt == fourcc("420f"), is420v = fmt == fourcc("420v");
  const bool isxf20 = fmt == fourcc("xf20"), isx420 = fmt == fourcc("x420");
  const bool isBgra = fmt == fourcc("BGRA"), isRgba = fmt == fourcc("RGBA");
  const bool isArgb = fmt == fourcc("ARGB") || fmt == 0x20;
  const bool isGray = fmt == fourcc("L008");
  if (!(is420f || is420v || isxf20 || isx420 || isBgra || isRgba || isArgb || isGray))
    return false;
  int r_at = 2, g_at = 1, b_at = 0, a_at = 3;
  if (isRgba) {
    r_at = 0, g_at = 1, b_at = 2, a_at = 3;
  } else if (isArgb) {
    r_at = 1, g_at = 2, b_at = 3, a_at = 0;
  }
  const bool yuv = is420f || is420v || isxf20 || isx420;
  if (yuv && (!dst.plane[0] || !dst.plane[1])) return false;
  if ((isBgra || isRgba || isArgb || isGray) && !dst.plane[0]) return false;
  const int ow = dst.width ? std::min<int>(dst.width, width) : width;
  const int oh = dst.height ? std::min<int>(dst.height, height) : height;
  if (ow <= 0 || oh <= 0) return false;

  auto sample_comp = [&](const Comp& c, int x, int y) -> int {
    x = clamp_idx(x, width);
    y = clamp_idx(y, height);
    const int sx = std::min(c.stride - 1, (x * c.hs) / max_h);
    const int sy = std::min(c.height - 1, (y * c.vs) / max_v);
    return c.px[static_cast<size_t>(sy) * c.stride + sx];
  };
  auto get_ycc = [&](int x, int y, int& Y, int& Cb, int& Cr) {
    if (ncomp == 1) {
      Y = sample_comp(comps[0], x, y);
      Cb = Cr = 128;
      return;
    }
    Y = sample_comp(comps[0], x, y);
    Cb = sample_comp(comps[1], x, y);
    Cr = sample_comp(comps[2], x, y);
  };
  auto range_adjust = [&](int Y, int Cb, int Cr, bool full, int& Y2, int& Cb2, int& Cr2) {
    if (full) {
      Y2 = Y, Cb2 = Cb, Cr2 = Cr;
    } else {
      Y2 = std::min(255, std::max(0, ((Y * 219 + 127) / 255) + 16));
      Cb2 = std::min(255, std::max(0, ((Cb - 128) * 224 + 127) / 255 + 128));
      Cr2 = std::min(255, std::max(0, ((Cr - 128) * 224 + 127) / 255 + 128));
    }
  };

  if (yuv) {
    const bool ten = isxf20 || isx420;
    const bool full = is420f || isxf20;
    const int cw = (ow + 1) / 2, ch = (oh + 1) / 2;
    for (int y = 0; y < oh; ++y) {
      uint8_t* yrow = dst.plane[0] + static_cast<size_t>(y) * dst.stride[0];
      for (int x = 0; x < ow; ++x) {
        int Y, Cb, Cr;
        get_ycc(x, y, Y, Cb, Cr);
        int Y2, Cb2, Cr2;
        range_adjust(Y, Cb, Cr, full, Y2, Cb2, Cr2);
        if (ten) {
          const uint16_t w = static_cast<uint16_t>(((Y2 * 1023 + 127) / 255) << 6);
          std::memcpy(yrow + static_cast<size_t>(x) * 2, &w, 2);
        } else {
          yrow[x] = static_cast<uint8_t>(Y2);
        }
      }
    }
    for (int y = 0; y < ch; ++y) {
      uint8_t* crow = dst.plane[1] + static_cast<size_t>(y) * dst.stride[1];
      for (int x = 0; x < cw; ++x) {
        int Y, Cb, Cr;
        get_ycc(std::min(x * 2, width - 1), std::min(y * 2, height - 1), Y, Cb, Cr);
        int Y2, Cb2, Cr2;
        range_adjust(Y, Cb, Cr, full, Y2, Cb2, Cr2);
        if (ten) {
          uint16_t w[2] = {static_cast<uint16_t>(((Cb2 * 1023 + 127) / 255) << 6),
                           static_cast<uint16_t>(((Cr2 * 1023 + 127) / 255) << 6)};
          std::memcpy(crow + static_cast<size_t>(x) * 4, w, 4);
        } else {
          const uint8_t w[2] = {static_cast<uint8_t>(Cb2), static_cast<uint8_t>(Cr2)};
          std::memcpy(crow + static_cast<size_t>(x) * 2, w, 2);
        }
      }
    }
  } else if (isGray) {
    for (int y = 0; y < oh; ++y) {
      uint8_t* row = dst.plane[0] + static_cast<size_t>(y) * dst.stride[0];
      for (int x = 0; x < ow; ++x) {
        int Y, Cb, Cr;
        get_ycc(x, y, Y, Cb, Cr);
        row[x] = static_cast<uint8_t>(Y);
      }
    }
  } else {
    for (int y = 0; y < oh; ++y) {
      uint8_t* row = dst.plane[0] + static_cast<size_t>(y) * dst.stride[0];
      for (int x = 0; x < ow; ++x) {
        int Y, Cb, Cr;
        get_ycc(x, y, Y, Cb, Cr);
        const int cb = Cb - 128, cr = Cr - 128;
        int R = Y + ((359 * cr + 128) >> 8);
        int G = Y - ((88 * cb + 183 * cr + 128) >> 8);
        int B = Y + ((454 * cb + 128) >> 8);
        R = std::min(255, std::max(0, R));
        G = std::min(255, std::max(0, G));
        B = std::min(255, std::max(0, B));
        uint8_t* p = row + static_cast<size_t>(x) * 4;
        p[r_at] = static_cast<uint8_t>(R);
        p[g_at] = static_cast<uint8_t>(G);
        p[b_at] = static_cast<uint8_t>(B);
        p[a_at] = 255;
      }
    }
  }
  return true;
}

}  // namespace idroid::jpeg
