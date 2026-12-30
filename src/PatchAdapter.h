// PatchAdapter.h - fits any .vital patch to a CPU budget, on its JSON, before the engine reads it.
// Used by the plug-in (every load) and by tools/adapt_library.cpp (the factory library at build time).
// The cost model is a least-squares fit of Warpline's engine over the 659 factory patches (6-note chord, x86,
// correlation 0.97, denormals flushed); the unit is "percent of that desktop core". It is a ranking, not a promise: the plug-in's
// load governor (PocketViz.h) is the safety net on the real machine. Part of Warpline. GPLv3 (see LICENSE).
#pragma once
#include "json/json.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace warp {
using json = nlohmann::json;
constexpr double kBudget = 4.6;   // per instance: three tracks of Warpline Pocket

inline double num(const json& s, const std::string& k, double d = 0.0) {
  auto it = s.find(k);
  return it != s.end() && it->is_number() ? it->get<double>() : d;
}
inline bool on(const json& s, const std::string& k) { return num(s, k) >= 0.5; }

inline double estimate(const json& s) {
  const double voices = std::min(num(s, "polyphony", 8), 6.0);
  double per_voice = 0.007;
  for (int i = 1; i <= 3; ++i) {
    const std::string o = "osc_" + std::to_string(i) + "_";
    if (!on(s, o + "on")) continue;
    const double u = std::max(1.0, std::min(num(s, o + "unison_voices", 1), 8.0));
    const bool warped = num(s, o + "spectral_morph_type") > 0 || num(s, o + "distortion_type") > 0;
    per_voice += 0.38 + u * (0.01 + (warped ? 0.035 : 0.0));
  }
  for (int i = 1; i <= 2; ++i) {
    const std::string f = "filter_" + std::to_string(i) + "_";
    if (!on(s, f + "on")) continue;
    const int model = int(num(s, f + "model"));
    per_voice += 0.096 + (model == 5 ? 0.27 : model == 1 ? 0.05 : 0.0);   // formant, dirty
  }
  double c = 0.46 + voices * per_voice;
  if (on(s, "reverb_on")) c += 0.57;
  if (on(s, "chorus_on")) c += 0.27 * num(s, "chorus_voices", 4);
  if (on(s, "phaser_on")) c += 0.36;
  if (on(s, "flanger_on")) c += 0.27;
  if (on(s, "distortion_on")) c += 0.38;
  if (on(s, "compressor_on")) c += 0.45;
  return c;
}

// True when something modulates this control (then it is not safe to call it silent).
inline bool modulated(const json& s, const std::string& destination) {
  auto it = s.find("modulations");
  if (it == s.end() || !it->is_array()) return false;
  for (const json& m : *it)
    if (m.is_object() && m.value("destination", std::string()) == destination) return true;
  return false;
}

// Wavetable components a newer Vital may have added would be a null pointer in this engine: drop them.
inline int dropUnknownComponents(json& s) {
  static const char* const known[] = { "Wave Source", "Line Source", "Audio File Source", "Shepard Tone Source",
    "Phase Shift", "Wave Window", "Frequency Filter", "Slew Limiter", "Wave Folder", "Wave Warp" };
  int dropped = 0;
  auto tables = s.find("wavetables");
  if (tables == s.end() || !tables->is_array()) return 0;
  for (json& table : *tables) {
    if (!table.is_object() || !table.count("groups") || !table["groups"].is_array()) continue;
    for (json& group : table["groups"]) {
      if (!group.is_object() || !group.count("components") || !group["components"].is_array()) continue;
      json keep = json::array();
      for (json& c : group["components"]) {
        const std::string type = c.is_object() ? c.value("type", std::string()) : std::string();
        if (std::any_of(std::begin(known), std::end(known), [&](const char* k) { return type == k; })) keep.push_back(c);
        else ++dropped;
      }
      group["components"] = keep;
    }
  }
  return dropped;
}

// Reduces settings until estimate() <= budget, least audible first. Idempotent. Returns what changed.
inline std::vector<std::string> adapt(json& s, double budget = kBudget) {
  std::vector<std::string> notes;
  if (dropUnknownComponents(s)) notes.push_back("Unknown wavetable effect removed");
  s["oversampling"] = 0.0;
  if (num(s, "polyphony", 8) > 8) { s["polyphony"] = 8.0; notes.push_back("8 voices max"); }
  // Lossless: oscillators nobody can hear.
  for (int i = 1; i <= 3; ++i) {
    const std::string o = "osc_" + std::to_string(i) + "_";
    if (on(s, o + "on") && num(s, o + "level", 0.7) < 0.005 && !modulated(s, o + "level") &&
        !on(s, "filter_fx_on") && i == 3)
      s[o + "on"] = 0.0;
  }
  auto over = [&] { return estimate(s) > budget; };
  auto unison = [&](int cap) {
    bool changed = false;
    for (int i = 1; i <= 3; ++i) {
      const std::string k = "osc_" + std::to_string(i) + "_unison_voices";
      if (on(s, "osc_" + std::to_string(i) + "_on") && num(s, k, 1) > cap) { s[k] = double(cap); changed = true; }
    }
    if (changed) notes.push_back("Unison " + std::to_string(cap));
  };
  auto off = [&](const char* key, const char* label) {
    if (over() && on(s, key)) { s[key] = 0.0; notes.push_back(std::string(label) + " off"); return true; }
    return false;
  };
  auto poly = [&](int cap) {
    if (over() && num(s, "polyphony", 8) > cap) { s["polyphony"] = double(cap); notes.push_back(std::to_string(cap) + " voices"); }
  };
  if (over()) unison(5);
  if (over()) unison(3);
  off("phaser_on", "Phaser");
  off("flanger_on", "Flanger");
  if (over() && on(s, "chorus_on") && num(s, "chorus_voices", 4) > 2) { s["chorus_voices"] = 2.0; notes.push_back("Chorus lighter"); }
  if (off("compressor_on", "Compressor")) {   // +3 dB of make-up (volume is a square-root control: dB = sqrt(v) - 80)
    const double r = std::sqrt(std::max(0.0, num(s, "volume", 5473.0404)));
    const double up = std::min(r + 3.0, std::max(r, 77.0));
    s["volume"] = up * up;
  }
  poly(6);
  if (over()) unison(2);
  if (over()) {   // the quietest of three oscillators, if its level is not played by a modulation
    int count = 0, quiet = 0; double level = 2.0;
    for (int i = 1; i <= 3; ++i) {
      const std::string o = "osc_" + std::to_string(i) + "_";
      if (!on(s, o + "on")) continue;
      ++count;
      if (num(s, o + "level", 0.7) < level && !modulated(s, o + "level")) { level = num(s, o + "level", 0.7); quiet = i; }
    }
    if (count == 3 && quiet) { s["osc_" + std::to_string(quiet) + "_on"] = 0.0; notes.push_back("Osc " + std::to_string(quiet) + " off"); }
  }
  off("chorus_on", "Chorus");
  off("distortion_on", "Distortion");
  poly(5);
  if (over()) unison(1);
  for (int i = 1; i <= 2 && over(); ++i) {   // formant filters cost the most per voice
    const std::string k = "filter_" + std::to_string(i) + "_model";
    const int model = int(num(s, k));
    if (on(s, "filter_" + std::to_string(i) + "_on") && (model == 5)) { s[k] = 0.0; notes.push_back("Simpler filter " + std::to_string(i)); }
  }
  poly(4);
  if (over()) {   // last resort: the quietest oscillator, even if a modulation plays its level
    int quiet = 0, count = 0; double level = 2.0;
    for (int i = 1; i <= 3; ++i) {
      const std::string o = "osc_" + std::to_string(i) + "_";
      if (!on(s, o + "on")) continue;
      ++count;
      if (num(s, o + "level", 0.7) <= level) { level = num(s, o + "level", 0.7); quiet = i; }
    }
    if (count == 3) { s["osc_" + std::to_string(quiet) + "_on"] = 0.0; notes.push_back("Osc " + std::to_string(quiet) + " off"); }
  }
  off("delay_on", "Delay");
  off("reverb_on", "Reverb");
  return notes;
}
// For saving: moves every used modulation, with its amount and switches, to the first slots. The engine saves the
// plug-in's own mod matrix in slots 49-64, which a load does not read.
inline std::string compactModulations(const std::string& text) {
  try {
    json data = json::parse(text);
    json& s = data.at("settings");
    const json old = s;
    const json mods = old.at("modulations");
    size_t next = 0;
    static const char* const parts[] = { "_amount", "_bipolar", "_bypass", "_power", "_stereo" };
    for (size_t i = 0; i < mods.size() && next < 48; ++i) {
      if (!mods[i].is_object() || mods[i].value("source", std::string()).empty()) continue;
      s["modulations"][next] = mods[i];
      for (const char* p : parts) {
        const std::string from = "modulation_" + std::to_string(i + 1) + p, to = "modulation_" + std::to_string(next + 1) + p;
        if (old.count(from)) s[to] = old[from];
      }
      ++next;
    }
    for (; next < s["modulations"].size(); ++next) {
      s["modulations"][next] = json{ { "source", "" }, { "destination", "" } };
      s["modulation_" + std::to_string(next + 1) + "_amount"] = 0.0;
    }
    return data.dump();
  } catch (const std::exception&) { return text; }
}
}  // namespace warp
