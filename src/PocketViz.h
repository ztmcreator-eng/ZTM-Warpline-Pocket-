// PocketViz.h - what the audio side tells the screen (scope, level, hits, load), the flush-to-zero switch, the
// output safety clipper and the load governor. Lock-free. Part of Warpline. GPLv3 (see LICENSE).
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#if defined(__SSE__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

namespace pocket {

struct Viz {
  static constexpr int kN = 1024;                       // about 0.09 s at a quarter of 44.1 kHz
  std::array<std::atomic<float>, kN> ring {};
  std::atomic<uint32_t> write{ 0 };
  std::atomic<float> level{ 0 }, load{ 0 };
  std::atomic<uint32_t> tick{ 0 }, hits{ 0 };
  std::atomic<int> voices{ 0 }, cap{ 8 }, step{ -1 };
  std::atomic<int> octave{ 0 };                         // the - / + keys of the plug-in's page

  void push(const float* l, const float* r, int n) {   // the audio (or engine) thread
    uint32_t w = write.load(std::memory_order_relaxed);
    float peak = 0;
    for (int i = 0; i < n; i += 4) {
      const float v = 0.5f * (l[i] + r[i]);
      peak = std::max(peak, std::fabs(v));
      ring[w++ % kN].store(v, std::memory_order_relaxed);
    }
    write.store(w, std::memory_order_relaxed);
    level.store(std::max(peak, level.load(std::memory_order_relaxed) * 0.9f), std::memory_order_relaxed);
    if (peak > 0.002f) tick.fetch_add(1, std::memory_order_relaxed);
  }
};

// Denormals (the tail of a reverb or compressor fading to nothing) made some patches cost 5 times more: flush them.
inline void flushDenormals() {
#if defined(__aarch64__)
  uint64_t f; __asm__ __volatile__("mrs %0, fpcr" : "=r"(f)); f |= 1ull << 24; __asm__ __volatile__("msr fpcr, %0" : : "r"(f));
#elif defined(__arm__) && defined(__ARM_FP)
  uint32_t f; __asm__ __volatile__("vmrs %0, fpscr" : "=r"(f)); f |= 1u << 24; __asm__ __volatile__("vmsr fpscr, %0" : : "r"(f));
#elif defined(__SSE__) || defined(_M_X64)
  _mm_setcsr(_mm_getcsr() | 0x8040);
#endif
}

// Untouched below 0.8, then bends smoothly towards 0.99: a loud chord never clips the track.
inline void safetyClip(float* x, int n) {
  for (int i = 0; i < n; ++i) {
    if (!std::isfinite(x[i])) x[i] = 0.0f;
    const float a = std::fabs(x[i]);
    if (a > 0.8f) x[i] = std::copysign(0.8f + 0.19f * std::tanh((a - 0.8f) / 0.19f), x[i]);
  }
}

// Every Warpline in the process adds its share of real time, so three tracks see each other.
inline std::atomic<int>& totalLoadMil() { static std::atomic<int> v{ 0 }; return v; }

// Lowers the voice limit when rendering gets close to the deadline and gives voices back after a calm spell.
class Governor {
 public:
  ~Governor() { totalLoadMil().fetch_sub(published_); }
  // seconds spent rendering `block` seconds of audio; returns the voice limit (3..8) for the next blocks.
  int update(double seconds, double block) {
    const float now = float(seconds / std::max(1.0e-6, block));
    smooth_ += (now - smooth_) * (now > smooth_ ? 0.3f : 0.02f);
    const int mil = int(std::min(4.0f, smooth_) * 1000.0f);
    const int total = totalLoadMil().fetch_add(mil - published_) + mil - published_;
    published_ = mil;
    cool_ -= block; calm_ += block;
    if ((now > 0.75f || smooth_ > 0.6f || total > 2200) && cool_ <= 0) {
      cap_ = now > 0.9f ? std::max(3, std::min(cap_ - 2, 4)) : std::max(3, cap_ - 1);
      cool_ = 0.08; calm_ = 0;
    }
    else if (smooth_ < 0.35f && total < 1600 && calm_ > 2.0) { cap_ = std::min(8, cap_ + 1); calm_ = 0; }
    return cap_;
  }
  float load() const { return smooth_; }
  int cap() const { return cap_; }
 private:
  float smooth_ = 0;
  int published_ = 0, cap_ = 8;
  double cool_ = 0, calm_ = 0;
};
}  // namespace pocket
