// PocketGlue.h - hands Warpline Pocket's screen to a host that takes plug-in screens (Melodee on the MPC Sample).
//
// Warpline (MPC). GPLv3 (see LICENSE).
//
// The handshake is the Sample Plugin SDK's VST2 one (docs/screens.md, "Each format"):
//   host  -> effCanDo("sampleScreen")                       plug-in answers 1
//   host  -> effVendorSpecific, index 'SPSC'                plug-in returns its sample_screen_t table
//   plug-in -> audioMasterCanDo("sampleScreen") == 1        the host takes screens
//   plug-in -> audioMasterVendorSpecific, index 'SPSC'      "my picture changed: draw soon"
// Melodee also answers its first version's names ("melodeeScreen", 'MLSC'); both are handled.
// A host without screens (the stock MPC app, a desktop DAW) never asks and never answers 1: the plug-in is then
// exactly the plug-in it was.
//
// Nothing of Warpline's own code is changed: the dispatcher, setParameter and processReplacing the SDK builds
// are wrapped, and everything not about the screen goes straight through to them.
#pragma once

#include "PocketUI.h"

#include <chrono>

namespace pocket {

constexpr int32_t kLegacyVst2 = 0x4D4C5343;   // 'MLSC'

struct Instance {
  AEffect* e = nullptr;
  audioMasterCallback host = nullptr;
  std::unique_ptr<Screen> screen;
  std::atomic<int> mode{ -1 };                // -1 not asked yet, 0 host takes no screens, 1 SDK ids, 2 Melodee's first ids
  std::atomic<int64_t> nextAllowedMs{ 0 };
  std::atomic<uint64_t> lastSig{ 0 };
  std::atomic<int> acc{ 0 };
  int keys = 0;
  void (*origProcess)(AEffect*, float**, float**, VstInt32) = nullptr;
  void (*origSetParam)(AEffect*, VstInt32, float) = nullptr;
};

constexpr int kSlots = 64;
struct Slot { std::atomic<AEffect*> e{ nullptr }; Instance* in = nullptr; };
inline Slot* slots() { static Slot s[kSlots]; return s; }
inline std::mutex& slotLock() { static std::mutex m; return m; }

inline Instance* find(AEffect* e) {
  Slot* s = slots();
  for (int i = 0; i < kSlots; ++i) if (s[i].e.load(std::memory_order_acquire) == e) return s[i].in;
  return nullptr;
}

inline int64_t nowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

inline void detectHost(Instance& in) {
  if (in.mode.load() >= 0 || !in.host) return;
  if (in.host(in.e, audioMasterCanDo, 0, 0, const_cast<char*>(SAMPLE_SCREEN_VST2_CANDO), 0.0f) == 1) in.mode.store(1);
  else if (in.host(in.e, audioMasterCanDo, 0, 0, const_cast<char*>("melodeeScreen"), 0.0f) == 1) in.mode.store(2);
  else in.mode.store(0);
}

// "The picture changed": the host calls draw() soon. Any thread.
inline void requestRedraw(Instance& in, uint32_t flags = 0, bool force = false) {
  const int m = in.mode.load();
  if (m <= 0) return;
  const int64_t t = nowMs();
  if (!force && t < in.nextAllowedMs.load(std::memory_order_relaxed)) return;
  in.nextAllowedMs.store(t + 30, std::memory_order_relaxed);   // the SDK asks for at most one request every 30 ms or so
  in.host(in.e, audioMasterVendorSpecific, m == 1 ? SAMPLE_SCREEN_VST2 : kLegacyVst2, VstIntPtr(flags), nullptr, 0.0f);
}

// ----- the sample_screen_t table -----------------------------------------------------------------
inline bool sDraw(const void* plugin, const sample_screen_frame_t* frame) {
  Instance* in = find(const_cast<AEffect*>(static_cast<const AEffect*>(plugin)));
  if (!in || !frame || !in->screen) return false;
  detectHost(*in);
  const bool drew = in->screen->draw(*frame);
  if (in->screen->wantsAnimationFrame()) requestRedraw(*in, 0, true);                       // the next frame of a slide
  else if (in->screen->busy()) requestRedraw(*in, SAMPLE_SCREEN_RUN, true);                 // a patch is loading: keep going
  return drew;
}
inline bool sInput(const void* plugin, const sample_screen_input_t* input) {
  Instance* in = find(const_cast<AEffect*>(static_cast<const AEffect*>(plugin)));
  if (!in || !input || !in->screen) return false;
  const bool used = in->screen->input(*input);
  if (in->screen->busy()) requestRedraw(*in, SAMPLE_SCREEN_RUN, true);
  // ERASE is "back" while a sub-page is open; on the main page it stays the host's.
  const int m = in->mode.load(), want = in->screen->wantsKeys();
  if (m == 1 && want != in->keys && in->host(in->e, audioMasterCanDo, 0, 0, const_cast<char*>(SAMPLE_SCREEN_VST2_KEYS_CANDO), 0.0f) == 1) {
    in->keys = want;
    in->host(in->e, audioMasterVendorSpecific, SAMPLE_SCREEN_VST2_KEYS, VstIntPtr(want), nullptr, 0.0f);
  }
  return used;
}
inline void sControls(const void* plugin, uint32_t ids[3]) {
  Instance* in = find(const_cast<AEffect*>(static_cast<const AEffect*>(plugin)));
  if (!in || !in->screen) { ids[0] = ids[1] = ids[2] = SAMPLE_SCREEN_NO_CONTROL; return; }
  in->screen->controls(ids);
}
inline const sample_screen_t* table() {
  static const sample_screen_t t = { &sDraw, &sInput, &sControls };
  return &t;
}

// ----- wrapped entry points ----------------------------------------------------------------------
inline VstIntPtr dispatch(AEffect* e, VstInt32 op, VstInt32 index, VstIntPtr value, void* ptr, float opt) {
  switch (op) {
    case effOpen:
      if (Instance* in = find(e)) detectHost(*in);
      break;
    case effCanDo:
      if (ptr && (!std::strcmp(static_cast<const char*>(ptr), SAMPLE_SCREEN_VST2_CANDO) ||
                  !std::strcmp(static_cast<const char*>(ptr), "melodeeScreen")))
        return 1;
      break;
    case effVendorSpecific:
      if (index == SAMPLE_SCREEN_VST2 || index == kLegacyVst2) return reinterpret_cast<VstIntPtr>(table());
      break;
    case effClose: {
      std::lock_guard<std::mutex> lock(slotLock());
      Slot* s = slots();
      for (int i = 0; i < kSlots; ++i)
        if (s[i].e.load() == e) { s[i].e.store(nullptr, std::memory_order_release); delete s[i].in; s[i].in = nullptr; }
      break;
    }
    default: break;
  }
  return mpc::detail::dispatcher(e, op, index, value, ptr, opt);
}

inline void setParam(AEffect* e, VstInt32 index, float value) {
  Instance* in = find(e);
  if (in && in->origSetParam) in->origSetParam(e, index, value); else mpc::detail::setParameter(e, index, value);
  if (in) requestRedraw(*in);      // a pot or automation moved a value: the picture follows
}

inline void process(AEffect* e, float** inb, float** outb, VstInt32 frames) {
  Instance* in = find(e);
  if (in && in->origProcess) in->origProcess(e, inb, outb, frames); else mpc::detail::processReplacing(e, inb, outb, frames);
  if (!in || in->mode.load(std::memory_order_relaxed) <= 0 || !in->screen) return;
  // About 20 times a second: did something the screen shows change by itself (a patch finished loading, an arp
  // or automation moved a value)? Then ask for a draw. This only reads a few atomics.
  const int a = in->acc.fetch_add(frames, std::memory_order_relaxed) + frames;
  if (a < 2205) return;
  in->acc.store(0, std::memory_order_relaxed);
  const uint64_t sig = in->screen->signature();
  if (sig != in->lastSig.load(std::memory_order_relaxed)) { in->lastSig.store(sig, std::memory_order_relaxed); requestRedraw(*in); }
}

// Call right after mpc::detail::createEffect(). The plug-in works unchanged in a host that never asks for the screen.
inline void attach(AEffect* e, audioMasterCallback host, WaveFn wave = nullptr, Hooks hooks = {}) {
  if (!e || !e->object) return;
  auto* in = new Instance();
  in->e = e;
  in->host = host;
  in->screen = std::make_unique<Screen>(static_cast<mpc::Plugin*>(e->object), std::move(wave), std::move(hooks));
  in->origProcess = e->processReplacing;
  in->origSetParam = e->setParameter;
  {
    std::lock_guard<std::mutex> lock(slotLock());
    Slot* s = slots();
    bool placed = false;
    for (int i = 0; i < kSlots && !placed; ++i)
      if (s[i].e.load() == nullptr) { s[i].in = in; s[i].e.store(e, std::memory_order_release); placed = true; }
    if (!placed) { delete in; return; }       // more than 64 instances: this one simply has no screen
  }
  e->dispatcher = &dispatch;
  e->setParameter = &setParam;
  e->processReplacing = &process;
}

}  // namespace pocket
