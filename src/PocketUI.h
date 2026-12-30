// PocketUI.h - Warpline Pocket: the MPC Sample / Melodee screen and encoder navigation for Warpline.
//
// Warpline (MPC). GPLv3 (see LICENSE).
//
// What this is
//   Melodee (the mod OS for the MPC Sample) lets a plug-in draw its own 320 x 218 page and receive the big
//   encoder (turn and push), the "-" / "+" keys and the SHIFT state, and lets the plug-in choose which three
//   parameters K1-K3 turn (Sample Plugin SDK, include/sample_screen.h, docs/screens.md). This file uses exactly
//   those calls and nothing else. It sits on top of the unchanged Warpline plug-in: it only reads and sets the
//   plug-in's own parameters by their stable ids ("v_osc_1_wave_frame", "arp_on", ...).
//
//   Navigation (all verified against the SDK and Melodee's source, see POCKET.md):
//     encoder turn        move the white frame
//     encoder push        enter a module / open a list / toggle / validate
//     "-"                 BACK (universal; SHIFT + "-" = HOME)
//     "+"                 same as push (ENTER)
//     K1 K2 K3            always live: they turn the three parameters of the group under the white frame
//   SHIFT + push is NOT available to a plug-in: Melodee keeps it for itself (the SDK says "the encoder held,
//   and SHIFT + push, stay the host's"), so BACK is on "-" instead.
//
//   Soft takeover: Melodee binds K1-K3 like any plug-in parameter, with its own pickup, and reports in each
//   frame where each pot sits (pots[]) and whether it has caught the value (pots_live[]). Changing group never
//   moves a value; the screen shows a hollow marker where the pot sits until it catches the value.
#pragma once

#include "mpc_plugin.h"
#include "sample_screen.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"
#include "PocketFonts.h"
#include "PocketViz.h"

namespace pocket {

// ------------------------------------------------------------------------------------------------
// Colours (0x00RRGGBB)
// ------------------------------------------------------------------------------------------------
constexpr uint32_t kBg = 0x0d0a1c, kPanel = 0x181233, kPanelHi = 0x2b1f58, kLine = 0x4a3a86, kText = 0xf2f5fa,
                   kDim = 0x8b95a6, kWhite = 0xffffff, kOk = 0x5fd68a;

// ------------------------------------------------------------------------------------------------
// Text: stb_truetype, glyphs rasterised once per size
// ------------------------------------------------------------------------------------------------
struct Face {
  struct Glyph { int w = 0, h = 0, xo = 0, yo = 0; float adv = 0; std::vector<uint8_t> a; };
  stbtt_fontinfo fi{};
  float scale = 1;
  int ascent = 0, height = 0;
  std::array<Glyph, 95> g;

  Face(const unsigned char* data, float px) {
    stbtt_InitFont(&fi, data, 0);
    scale = stbtt_ScaleForMappingEmToPixels(&fi, px);
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&fi, &asc, &desc, &gap);
    ascent = int(std::lround(asc * scale));
    height = int(std::lround((asc - desc) * scale));
    for (int c = 32; c < 127; ++c) {
      Glyph& gl = g[size_t(c - 32)];
      int adv, lsb;
      stbtt_GetCodepointHMetrics(&fi, c, &adv, &lsb);
      gl.adv = adv * scale;
      int x0, y0, x1, y1;
      stbtt_GetCodepointBitmapBox(&fi, c, scale, scale, &x0, &y0, &x1, &y1);
      gl.w = x1 - x0; gl.h = y1 - y0; gl.xo = x0; gl.yo = y0;
      if (gl.w > 0 && gl.h > 0) {
        gl.a.assign(size_t(gl.w) * size_t(gl.h), 0);
        stbtt_MakeCodepointBitmap(&fi, gl.a.data(), gl.w, gl.h, gl.w, scale, scale, c);
      }
    }
  }
  float width(const std::string& s) const {
    float w = 0;
    for (unsigned char c : s) if (c >= 32 && c < 127) w += g[size_t(c - 32)].adv;
    return w;
  }
};

enum FontId { kSmall = 0, kMedium, kLarge, kNumFonts };

inline const Face& face(int id, bool bold) {
  struct Faces {
    std::vector<std::unique_ptr<Face>> f;
    Faces() {
      const float px[kNumFonts] = { 13.0f, 15.0f, 26.0f };
      for (int b = 0; b < 2; ++b)
        for (int i = 0; i < kNumFonts; ++i)
          f.push_back(std::make_unique<Face>(b ? pocket_fonts::kBold : pocket_fonts::kRegular, px[i]));
    }
  };
  static const Faces faces;
  return *faces.f[size_t((bold ? kNumFonts : 0) + id)];
}

// ------------------------------------------------------------------------------------------------
// A small software canvas
// ------------------------------------------------------------------------------------------------
struct Img {
  int w = 0, h = 0;
  std::vector<uint32_t> px;
  void size(int ww, int hh) { w = ww; h = hh; px.assign(size_t(w) * size_t(h), kBg); }
  void fill(int x, int y, int fw, int fh, uint32_t c) {
    int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(w, x + fw), y1 = std::min(h, y + fh);
    for (int j = y0; j < y1; ++j) { uint32_t* r = &px[size_t(j) * size_t(w)]; for (int i = x0; i < x1; ++i) r[i] = c; }
  }
  void rect(int x, int y, int rw, int rh, int t, uint32_t c) {
    fill(x, y, rw, t, c); fill(x, y + rh - t, rw, t, c); fill(x, y, t, rh, c); fill(x + rw - t, y, t, rh, c);
  }
  void dot(int x, int y, uint32_t c) { if (x >= 0 && y >= 0 && x < w && y < h) px[size_t(y) * size_t(w) + size_t(x)] = c; }
  static uint32_t mix(uint32_t a, uint32_t b, int alpha) {  // b over a
    int ia = 255 - alpha;
    uint32_t r = (((a >> 16) & 255) * ia + ((b >> 16) & 255) * alpha) / 255;
    uint32_t g = (((a >> 8) & 255) * ia + ((b >> 8) & 255) * alpha) / 255;
    uint32_t bl = ((a & 255) * ia + (b & 255) * alpha) / 255;
    return (r << 16) | (g << 8) | bl;
  }
  // Text with its top at y. maxw > 0 cuts it with "..". align: 0 left, 1 centre, 2 right (of x .. x+maxw).
  float text(int x, int y, const std::string& s0, int font, bool bold, uint32_t c, int maxw = 0, int align = 0) {
    const Face& f = face(font, bold);
    std::string s = s0;
    if (maxw > 0 && f.width(s) > float(maxw)) {
      while (!s.empty() && f.width(s + "..") > float(maxw)) s.pop_back();
      s += "..";
    }
    float tw = f.width(s);
    float cx = float(x);
    if (maxw > 0 && align == 1) cx = float(x) + (float(maxw) - tw) / 2;
    if (maxw > 0 && align == 2) cx = float(x) + float(maxw) - tw;
    const int base = y + f.ascent;
    for (unsigned char ch : s) {
      if (ch < 32 || ch >= 127) continue;
      const Face::Glyph& gl = f.g[size_t(ch - 32)];
      const int gx = int(std::floor(cx)) + gl.xo, gy = base + gl.yo;
      for (int j = 0; j < gl.h; ++j)
        for (int i = 0; i < gl.w; ++i) {
          int a = gl.a[size_t(j) * size_t(gl.w) + size_t(i)];
          if (!a) continue;
          int px_ = gx + i, py_ = gy + j;
          if (px_ < 0 || py_ < 0 || px_ >= w || py_ >= h) continue;
          uint32_t& d = px[size_t(py_) * size_t(w) + size_t(px_)];
          d = mix(d, c, a);
        }
      cx += gl.adv;
    }
    return tw;
  }
  void blendPx(int x, int y, uint32_t c, int alpha) {
    if (x < 0 || y < 0 || x >= w || y >= h || alpha <= 0) return;
    uint32_t& d = px[size_t(y) * size_t(w) + size_t(x)];
    d = mix(d, c, std::min(255, alpha));
  }
  void fillA(int x, int y, int fw, int fh, uint32_t c, int alpha) {
    int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(w, x + fw), y1 = std::min(h, y + fh);
    for (int j = y0; j < y1; ++j) for (int i = x0; i < x1; ++i) blendPx(i, j, c, alpha);
  }
  // A line th pixels thick, clipped to the box cx..cx+cw, cy..cy+ch.
  void line(int x0, int y0, int x1, int y1, uint32_t c, int th, int cx, int cy, int cw, int ch) {
    const int n = std::max(1, std::max(std::abs(x1 - x0), std::abs(y1 - y0)));
    for (int i = 0; i <= n; ++i) {
      const int x = x0 + (x1 - x0) * i / n, y = y0 + (y1 - y0) * i / n;
      for (int a = 0; a < th; ++a) for (int b = 0; b < th; ++b) {
        const int px_ = x + a - th / 2, py_ = y + b - th / 2;
        if (px_ >= cx && px_ < cx + cw && py_ >= cy && py_ < cy + ch) dot(px_, py_, c);
      }
    }
  }
  void triRight(int x, int y, int s, uint32_t c) {   // ">" pointing right, s tall
    for (int i = 0; i < s / 2 + 1; ++i) fill(x + i, y + i, 1, s - 2 * i, c);
  }
  void triUp(int cx, int y, int s, uint32_t c) {
    for (int i = 0; i < s; ++i) fill(cx - i, y + s - 1 - i, 2 * i + 1, 1, c);
  }
};

// ------------------------------------------------------------------------------------------------
// The menu tree. Extensible: add a Node anywhere, any depth.
// ------------------------------------------------------------------------------------------------
struct Node {
  enum Kind { Menu, Group, Param, Patches, Panel };
  Kind kind = Menu;
  std::string title;
  uint32_t col = 0x4fb4ff;
  std::vector<Node> kids;                  // Menu
  std::array<std::string, 3> id, lab;      // Group: up to three parameter ids and their short names; Param: id[0]
  // Panel (a graphic page, as on the MPC Live): up to four knobs, up to two chips, a picture, a way to the full menu.
  enum Gfx { None, Wave, Filter, Env };
  Gfx gfx = None;
  int gidx = 0;                            // which oscillator / filter / envelope the picture is about
  std::array<std::string, 4> kid, klab;
  std::array<std::string, 2> chip;
  std::vector<std::string> more;           // the titles leading to this module's full menu in tree()
};

inline Node menu(const std::string& t, uint32_t col, std::vector<Node> kids) {
  Node n; n.kind = Node::Menu; n.title = t; n.col = col; n.kids = std::move(kids); return n;
}
inline Node group(const std::string& t, uint32_t col, std::array<std::string, 3> id, std::array<std::string, 3> lab) {
  Node n; n.kind = Node::Group; n.title = t; n.col = col; n.id = std::move(id); n.lab = std::move(lab); return n;
}
inline Node param(const std::string& t, uint32_t col, const std::string& id) {
  Node n; n.kind = Node::Param; n.title = t; n.col = col; n.id[0] = id; n.lab[0] = t; return n;
}

// The macros: what K1-K3 turn while browsing patches.
inline const Node& macroGroup() {
  static const Node n = group("MACROS", 0xffc24a, { "v_macro_control_1", "v_macro_control_2", "v_macro_control_3" }, { "Macro 1", "Macro 2", "Macro 3" });
  return n;
}

inline const Node& tree() {
  static const Node root = [] {
    const uint32_t cOsc = 0x4fb4ff, cFilt = 0xff9a3c, cEnv = 0x5fd68a, cMod = 0xe46bff, cFx = 0x9a8cff, cPatch = 0xffc24a,
                   cPerf = 0xff6b8a, cSys = 0x9aa5b8;
    auto V = [](const std::string& s) { return "v_" + s; };

    std::vector<Node> osc;
    for (int n = 1; n <= 3; ++n) {
      const std::string o = "osc_" + std::to_string(n), N = std::to_string(n);
      osc.push_back(menu("OSC " + N, cOsc, {
        group("WAVETABLE", cOsc, { V(o + "_wave_frame"), V(o + "_distortion_amount"), V(o + "_level") }, { "Position", "Warp", "Level" }),
        group("UNISON", cOsc, { V(o + "_unison_detune"), V(o + "_unison_voices"), V(o + "_spectral_morph_amount") }, { "Detune", "Unison", "Morph" }),
        group("PITCH", cOsc, { V(o + "_transpose"), V(o + "_tune"), V(o + "_on") }, { "Transpose", "Fine", "On" }),
        param("TABLE", cOsc, o + "_table"),
        param("WARP MODE", cOsc, V(o + "_distortion_type")),
        param("POWER", cOsc, V(o + "_on")),
      }));
    }
    osc.push_back(group("MIX", cOsc, { "v_osc_1_level", "v_osc_2_level", "v_osc_3_level" }, { "Osc 1", "Osc 2", "Osc 3" }));
    osc.push_back(group("ON / OFF", cOsc, { "v_osc_1_on", "v_osc_2_on", "v_osc_3_on" }, { "Osc 1", "Osc 2", "Osc 3" }));
    osc.push_back(param("NOISE / SAMPLE", cOsc, "v_sample_on"));

    std::vector<Node> filt;
    for (int n = 1; n <= 2; ++n) {
      const std::string f = "filter_" + std::to_string(n), N = std::to_string(n);
      filt.push_back(menu("FILTER " + N, cFilt, {
        group("CUTOFF", cFilt, { V(f + "_cutoff"), V(f + "_resonance"), V(f + "_drive") }, { "Cutoff", "Reso", "Drive" }),
        group("SHAPE", cFilt, { V(f + "_blend"), V(f + "_keytrack"), V(f + "_mix") }, { "Blend", "Keytrack", "Mix" }),
        param("MODEL", cFilt, V(f + "_model")),
        param("STYLE", cFilt, V(f + "_style")),
        param("POWER", cFilt, V(f + "_on")),
      }));
    }
    filt.push_back(group("VOICE", cFilt, { "v_portamento_time", "v_legato", "v_velocity_track" }, { "Glide", "Legato", "Vel Sens" }));

    std::vector<Node> env;
    env.push_back(group("AMP  A D S", cEnv, { "v_env_1_attack", "v_env_1_decay", "v_env_1_sustain" }, { "Attack", "Decay", "Sustain" }));
    env.push_back(group("AMP  RELEASE", cEnv, { "v_env_1_release", "v_velocity_track", "v_volume" }, { "Release", "Vel Sens", "Volume" }));
    for (int n = 2; n <= 3; ++n) {
      const std::string e = "env_" + std::to_string(n), N = std::to_string(n);
      env.push_back(group("ENV " + N + "  A D S", cEnv, { V(e + "_attack"), V(e + "_decay"), V(e + "_sustain") }, { "Attack", "Decay", "Sustain" }));
      env.push_back(group("ENV " + N + "  RELEASE", cEnv, { V(e + "_release"), "", "" }, { "Release", "", "" }));
    }
    env.push_back(group("MACROS 1-3", cEnv, { "v_macro_control_1", "v_macro_control_2", "v_macro_control_3" }, { "Macro 1", "Macro 2", "Macro 3" }));
    env.push_back(group("MACRO 4", cEnv, { "v_macro_control_4", "", "" }, { "Macro 4", "", "" }));

    std::vector<Node> slots;
    for (int s = 1; s <= 16; ++s) {
      const std::string N = std::to_string(s);
      slots.push_back(group("SLOT " + N, cMod, { "mod_" + N + "_src", "mod_" + N + "_dst", "mod_" + N + "_amt" }, { "Source", "Dest", "Amount" }));
    }
    std::vector<Node> lfos;
    for (int s = 1; s <= 4; ++s) {
      const std::string N = std::to_string(s), L = "lfo_" + std::to_string(s + 4);
      lfos.push_back(group("LFO " + N, cMod, { "mlfo_" + N + "_shape", V(L + "_frequency"), V(L + "_sync") }, { "Shape", "Rate", "Sync" }));
      lfos.push_back(group("LFO " + N + " TIMING", cMod, { V(L + "_tempo"), V(L + "_sync_type"), "" }, { "Tempo", "Mode", "" }));
    }
    std::vector<Node> mod;
    mod.push_back(menu("MOD MATRIX", cMod, std::move(slots)));
    mod.push_back(menu("LFOS", cMod, std::move(lfos)));
    mod.push_back(menu("GEN 1 / 2", cMod, {
      group("GENERATOR", cMod, { "gen_rate", "gen_spread", "gen_bias" }, { "Rate", "Spread", "Bias" }),
      group("PATTERN", cMod, { "gen_steps", "gen_dejavu", "gen_length" }, { "Steps", "Deja Vu", "Length" }),
    }));

    auto fx = [&](const std::string& t, const std::string& on, Node g) { return menu(t, cFx, { param("POWER", cFx, on), std::move(g) }); };
    std::vector<Node> fxs;
    fxs.push_back(fx("DISTORTION", "v_distortion_on", group("SETTINGS", cFx, { "v_distortion_type", "v_distortion_drive", "v_distortion_mix" }, { "Type", "Drive", "Mix" })));
    fxs.push_back(fx("DELAY", "v_delay_on", group("SETTINGS", cFx, { "v_delay_tempo", "v_delay_feedback", "v_delay_dry_wet" }, { "Time", "Feedback", "Mix" })));
    fxs.push_back(fx("REVERB", "v_reverb_on", group("SETTINGS", cFx, { "v_reverb_size", "v_reverb_decay_time", "v_reverb_dry_wet" }, { "Size", "Decay", "Mix" })));
    fxs.push_back(fx("CHORUS", "v_chorus_on", group("SETTINGS", cFx, { "v_chorus_dry_wet", "", "" }, { "Mix", "", "" })));
    fxs.push_back(fx("PHASER", "v_phaser_on", group("SETTINGS", cFx, { "v_phaser_dry_wet", "", "" }, { "Mix", "", "" })));
    fxs.push_back(menu("GRAINZ", cFx, {
      param("POWER", cFx, "gr_on"),
      param("ENGINE", cFx, "gr_mode"),
      group("CLOUD", cFx, { "gr_size", "gr_density", "gr_position" }, { "Size", "Density", "Position" }),
      group("SCATTER", cFx, { "gr_scatter", "gr_spread", "gr_texture" }, { "Scatter", "Spread", "Texture" }),
      group("PITCH", cFx, { "gr_pitch", "gr_pitch_rand", "gr_reverse" }, { "Pitch", "Random", "Reverse" }),
      group("OUTPUT", cFx, { "gr_space", "gr_mix", "gr_feedback" }, { "Space", "Mix", "Feedback" }),
      param("FREEZE", cFx, "gr_freeze"),
      param("SYNC", cFx, "gr_sync"),
    }));

    std::vector<Node> perf;
    perf.push_back(menu("ARPEGGIATOR", cPerf, {
      param("POWER", cPerf, "arp_on"),
      group("PLAY", cPerf, { "arp_mode", "arp_rate", "arp_octaves" }, { "Mode", "Rate", "Octaves" }),
      group("FEEL", cPerf, { "arp_gate", "arp_swing", "arp_accent" }, { "Gate", "Swing", "Accent" }),
      group("GENERATE", cPerf, { "arp_chance", "arp_dejavu", "arp_loop" }, { "Chance", "Deja Vu", "Loop" }),
      group("PATTERN", cPerf, { "arp_length", "arp_latch", "" }, { "Length", "Latch", "" }),
    }));
    perf.push_back(menu("CHORD", cPerf, {
      group("CHORD", cPerf, { "chord", "chord_voicing", "chord_strum" }, { "Chord", "Voicing", "Strum" }),
      param("STRUM DIRECTION", cPerf, "strum_direction"),
    }));

    std::vector<Node> sys;
    sys.push_back(group("OUTPUT", cSys, { "v_volume", "max_voices", "max_unison" }, { "Volume", "Voices", "Unison" }));
    sys.push_back(param("QUALITY", cSys, "quality"));
    sys.push_back(param("ENGINE THREAD", cSys, "engine_thread"));
    sys.push_back(menu("SAVE PATCH", cSys, {}));

    Node p; p.kind = Node::Patches; p.title = "PATCHES"; p.col = cPatch;
    return menu("WARPLINE", cPatch, {
      p,
      menu("OSCILLATORS", cOsc, std::move(osc)),
      menu("FILTER", cFilt, std::move(filt)),
      menu("ENVELOPES", cEnv, std::move(env)),
      menu("MODULATION", cMod, std::move(mod)),
      menu("EFFECTS", cFx, std::move(fxs)),
      menu("PERFORM", cPerf, std::move(perf)),
      menu("SYSTEM", cSys, std::move(sys)),
    });
  }();
  return root;
}

// The graphic pages. Each one is a module of the Live skin: a picture, up to four knobs and up to two chips.
inline Node panel(const std::string& t, uint32_t col, Node::Gfx gfx, int gidx, std::array<std::string, 4> kid,
                  std::array<std::string, 4> klab, std::array<std::string, 2> chip, std::vector<std::string> more) {
  Node n; n.kind = Node::Panel; n.title = t; n.col = col; n.gfx = gfx; n.gidx = gidx;
  n.kid = std::move(kid); n.klab = std::move(klab); n.chip = std::move(chip); n.more = std::move(more);
  return n;
}

inline const std::vector<Node>& panels() {
  static const std::vector<Node> v = [] {
    const uint32_t cOsc[3] = { 0x3fe0b0, 0x6fa8ff, 0xffa24a };      // OSC 1 green, OSC 2 blue, OSC 3 orange: as the Live skin
    const uint32_t cFilt = 0xe58aff, cFx = 0x9a8cff, cPerf = 0xff6b8a, cMac = 0xcfd6e4;
    const uint32_t cEnv[3] = { 0x3fe0b0, 0x6fa8ff, 0xffa24a };
    std::vector<Node> r;
    r.push_back(panel("ARP", 0xffa24a, Node::None, 0, { "arp_rate", "arp_gate", "arp_octaves", "arp_swing" }, { "RATE", "GATE", "OCTAVES", "SWING" },
                      { "arp_on", "arp_mode" }, { "PERFORM", "ARPEGGIATOR" }));
    r.push_back(panel("GRAINZ", 0xe46bff, Node::None, 0, { "gr_size", "gr_density", "gr_position", "gr_mix" }, { "SIZE", "DENSITY", "POSITION", "MIX" },
                      { "gr_on", "gr_mode" }, { "EFFECTS", "GRAINZ" }));
    for (int n = 1; n <= 3; ++n) {
      const std::string o = "osc_" + std::to_string(n);
      r.push_back(panel("OSC " + std::to_string(n), cOsc[n - 1], Node::Wave, n - 1,
                        { "v_" + o + "_wave_frame", "v_" + o + "_unison_voices", "v_" + o + "_unison_detune", "v_" + o + "_level" },
                        { "WT POS", "UNISON", "DETUNE", "LEVEL" }, { o + "_table", "v_" + o + "_distortion_type" }, { "OSCILLATORS", "OSC " + std::to_string(n) }));
    }
    r.push_back(panel("FILTER 1", cFilt, Node::Filter, 0, { "v_filter_1_cutoff", "v_filter_1_resonance", "v_filter_1_drive", "v_filter_1_blend" },
                      { "CUTOFF", "RESO", "DRIVE", "BLEND" }, { "v_filter_1_model", "v_filter_1_style" }, { "FILTER", "FILTER 1" }));
    const char* envName[3] = { "ENV 1 AMP", "ENV 2", "ENV 3" };
    for (int n = 1; n <= 3; ++n) {
      const std::string e = "v_env_" + std::to_string(n) + "_";
      r.push_back(panel(envName[n - 1], cEnv[n - 1], Node::Env, n - 1, { e + "attack", e + "decay", e + "sustain", e + "release" },
                        { "ATTACK", "DECAY", "SUSTAIN", "RELEASE" }, { "", "" }, { "ENVELOPES" }));
    }
    r.push_back(panel("MACROS", cMac, Node::None, 0, { "v_macro_control_1", "v_macro_control_2", "v_macro_control_3", "v_macro_control_4" },
                      { "MACRO 1", "MACRO 2", "MACRO 3", "MACRO 4" }, { "quality", "max_voices" }, {}));
    (void)cPerf; (void)cFx;
    return r;
  }();
  return v;
}
inline const Node* panelFor(const std::string& title) {
  for (const Node& n : panels()) if (n.title == title) return &n;
  return nullptr;
}
inline const Node* findLegacy(const std::vector<std::string>& path) {   // a node of tree() by its titles
  const Node* n = &tree();
  for (const std::string& t : path) {
    const Node* next = nullptr;
    for (const Node& k : n->kids) if (k.title == t) { next = &k; break; }
    if (!next) return nullptr;
    n = next;
  }
  return n;
}

// The stops of the main page, in the order the encoder visits them (left to right, top to bottom).
struct HomeStop { const char* key; };
constexpr HomeStop kHomeStops[] = { { "PATCH" }, { "ARP" }, { "GRAINZ" }, { "MOD" }, { "MENU" }, { "OSC 1" }, { "OSC 2" }, { "OSC 3" },
                                    { "FILTER 1" }, { "ENV 1 AMP" }, { "ENV 2" }, { "ENV 3" }, { "MACROS" } };
constexpr int kNumHomeStops = int(sizeof(kHomeStops) / sizeof(kHomeStops[0]));

inline const Node* quickGroup(const Node& n) {   // the group K1-K3 follow while a module is under the frame
  if (n.kind == Node::Group) return &n;
  if (n.kind == Node::Patches) return &macroGroup();
  for (const Node& k : n.kids) if (const Node* g = quickGroup(k)) return g;
  return nullptr;
}

inline int groupCount(const Node& g) { int c = 0; for (int i = 0; i < 3; ++i) if (!g.id[size_t(i)].empty()) ++c; return c; }

// ------------------------------------------------------------------------------------------------
// One screen per plug-in instance
// ------------------------------------------------------------------------------------------------
struct PatchType { const char* code; const char* name; };
constexpr PatchType kPatchTypes[] = { { "", "ALL" }, { "AR", "Arp" }, { "BS", "Bass" }, { "BL", "Bell" }, { "BR", "Brass" }, { "DY", "Dreamy" },
  { "FX", "FX" }, { "KY", "Keys" }, { "LD", "Lead" }, { "PD", "Pad" }, { "PC", "Perc" }, { "PL", "Pluck" }, { "RH", "Rhodes" },
  { "ST", "Strings" }, { "VX", "Vocal" }, { "SY", "Other" } };
constexpr int kNumPatchTypes = int(sizeof(kPatchTypes) / sizeof(kPatchTypes[0]));

// Oscillator osc's wavetable for the picture: (ghosts + 1) rows of pts samples. See Warpline::pocketWave.
using WaveFn = std::function<bool(int osc, float frame01, int ghosts, int pts, float* out, int* num_frames)>;

struct Hooks {
  Viz* viz = nullptr;
  std::function<std::string()> save;          // writes the patch in use, returns what to tell the player
  std::function<std::string(int)> name;       // the name in patch slot i, "" = empty
};

class Screen {
 public:
  Screen(mpc::Plugin* p, WaveFn wave, Hooks hooks = {}) : hooks_(std::move(hooks)), p_(p), wave_(std::move(wave)) {
    for (int i = 0; i < p_->numParams(); ++i) byId_[p_->param(i).id] = i;
    patchIdx_ = idx("patch");
    st_.push_back(Frame{ Frame::Home, nullptr, -1, 0, 0, 0 });
    collectWatched(tree());
    for (const Node& pn : panels()) {
      for (const std::string& k : pn.kid) { int i = idx(k); if (i >= 0) watched_.push_back(i); }
      for (const std::string& c : pn.chip) { int i = idx(c); if (i >= 0) watched_.push_back(i); }
    }
    for (const char* k : { "arp_on", "arp_mode", "arp_rate", "gr_on", "gr_mix", "macro_name_1", "macro_name_2", "macro_name_3", "macro_name_4" }) { int i = idx(k); if (i >= 0) watched_.push_back(i); }
    for (int n = 1; n <= 16; ++n) { int i = idx("mod_" + std::to_string(n) + "_src"); if (i >= 0) watched_.push_back(i); }
    if (patchIdx_ >= 0) watched_.push_back(patchIdx_);
    if (std::getenv("WARPLINE_POCKET_CHECK")) {   // developer check: every id the menu names must exist
      int missing = 0;
      checkIds(tree(), missing);
      std::fprintf(stderr, "Warpline Pocket: %d parameter ids missing, %d params\n", missing, p_->numParams());
    }
  }

  int idx(const std::string& id) const {
    if (id.empty()) return -1;
    auto it = byId_.find(id);
    return it == byId_.end() ? -1 : it->second;
  }

  // ----- the three SDK calls -------------------------------------------------------------------
  void controls(uint32_t ids[3]) const {
    const Bind b = bind(int(st_.size()) - 1);
    for (int k = 0; k < 3; ++k) ids[k] = b.i[size_t(k)] >= 0 ? uint32_t(b.i[size_t(k)]) : SAMPLE_SCREEN_NO_CONTROL;
  }

  int wantsKeys() const { return st_.size() > 1 ? SAMPLE_SCREEN_KEY_ERASE : 0; }

  bool input(const sample_screen_input_t& in) {
    switch (in.kind) {
      case SAMPLE_SCREEN_WHEEL: {
        // Turning left past the first item selects BACK.
        Frame& f = st_.back();
        const bool canBack = st_.size() > 1 && f.t != Frame::Value;
        if (backSel_) { if (in.value > 0) backSel_ = false; }
        else if (canBack && in.value < 0 && f.cur == 0) backSel_ = true;
        else wheel(in.value, in.shift != 0);
        return true;
      }
      case SAMPLE_SCREEN_PUSH: if (backSel_) back(); else enter(); return true;
      case SAMPLE_SCREEN_ERASE: if (in.shift) home(); else back(); return true;
      case SAMPLE_SCREEN_STEP:   // - / + : the pads' octave, as everywhere else on the machine
        if (hooks_.viz) hooks_.viz->octave.store(std::max(-3, std::min(3, hooks_.viz->octave.load() + (in.value > 0 ? 1 : -1))));
        return true;
      default: return false;
    }
  }

  bool draw(const sample_screen_frame_t& f) {
    beginFrame(f.time_ms);
    const int W = int(f.width), H = int(f.height);
    if (cur_.w != W || cur_.h != H) { cur_.size(W, H); last_.size(W, H); snap_.size(W, H); first_ = true; }
    render(cur_, f);

    // Slide between levels (140 ms).
    const uint64_t now = f.time_ms;
    bool animating = false;
    Img* out = &cur_;
    static const bool noAnim = std::getenv("WARPLINE_POCKET_NOANIM") != nullptr;   // for screenshots
    if (!noAnim && animT0_ != 0 && now >= animT0_ && now - animT0_ < kAnimMs && snap_.w == W && snap_.h == H) {
      float t = float(now - animT0_) / float(kAnimMs);
      t = 1.0f - (1.0f - t) * (1.0f - t);
      const int shift = int(std::lround(t * float(W)));
      mix_.size(W, H);
      for (int y = 0; y < H; ++y) {
        uint32_t* d = &mix_.px[size_t(y) * size_t(W)];
        const uint32_t* a = &snap_.px[size_t(y) * size_t(W)];
        const uint32_t* b = &cur_.px[size_t(y) * size_t(W)];
        for (int x = 0; x < W; ++x) {
          if (animDir_ > 0) d[x] = x < W - shift ? a[x + shift] : b[x - (W - shift)];   // old slides left, new comes in from the right
          else              d[x] = x >= shift ? a[x - shift] : b[x + (W - shift)];      // old slides right, new comes in from the left
        }
      }
      out = &mix_; animating = true;
    } else animT0_ = 0;

    bool same = !first_ && !f.redraw_all && out->px == last_.px;
    if (animating) animNeeded_.store(true, std::memory_order_relaxed);
    if (same && !animating) return false;
    for (int y = 0; y < H; ++y)
      std::memcpy(f.pixels + size_t(y) * f.stride, &out->px[size_t(y) * size_t(W)], size_t(W) * sizeof(uint32_t));
    last_.px = out->px;
    // The still picture (not the animation's mix) is what the next slide starts from.
    if (!animating) lastStill_ = cur_.px;
    first_ = false;
    return true;
  }

  bool busy() const { return lastTime_ < busyUntil_; }
  bool wantsAnimationFrame() { return animNeeded_.exchange(false, std::memory_order_relaxed); }

  // Signature of what the screen shows, for the periodic redraw request (cheap, any thread, reads atomics).
  uint64_t signature() const {
    uint64_t h = 1469598103934665603ull;
    if (hooks_.viz)   // the pictures move with the sound
      h ^= (uint64_t(hooks_.viz->tick.load()) << 8) ^ uint64_t(uint32_t(hooks_.viz->octave.load() + 8)) ^ (uint64_t(hooks_.viz->cap.load()) << 48);
    for (int i : watched_) {
      uint32_t bits; float v = p_->getNormalised(i); std::memcpy(&bits, &v, 4);
      h = (h ^ bits) * 1099511628211ull;
    }
    return h;
  }

 private:
  static constexpr uint64_t kAnimMs = 140;

  struct Frame {
    enum Type { Home, Nav, Panel, Choice, Value } t = Nav;
    const Node* n = nullptr;
    int param = -1;     // Choice, Value: the parameter
    int cur = 0, top = 0;
    int filter = 0;     // Patches: the type filter
  };

  mpc::Plugin* p_;
  WaveFn wave_;
  static constexpr int kGhosts = 8, kPts = 64;
  std::array<std::vector<float>, 3> waveCache_;
  std::vector<float> waveTmp_;
  std::unordered_map<std::string, int> byId_;
  int patchIdx_ = -1;
  std::vector<Frame> st_;
  std::vector<int> watched_;
  std::vector<int> patchList_;      // Patches: indices into the Patch choices that pass the filter
  Img cur_, last_, snap_, mix_;
  std::vector<uint32_t> lastStill_;
  bool first_ = true;
  uint64_t animT0_ = 0;
  Hooks hooks_;
  bool backSel_ = false;
  float lastLevel_ = 0.0f;
  uint64_t hitAt_ = 0, toastUntil_ = 0;
  unsigned hitNo_ = 0;
  std::string toast_;
  int animDir_ = 1;
  bool animPending_ = false;
  std::atomic<bool> animNeeded_{ false };
  uint64_t lastTime_ = 0, busyUntil_ = 0;
  int rowsVisible_ = 4;

  void checkIds(const Node& n, int& missing) const {
    if (n.kind == Node::Group || n.kind == Node::Param)
      for (const std::string& s : n.id) if (!s.empty() && idx(s) < 0) { ++missing; std::fprintf(stderr, "  missing id: %s (%s)\n", s.c_str(), n.title.c_str()); }
    for (const Node& k : n.kids) checkIds(k, missing);
  }
  void collectWatched(const Node& n) {
    if (n.kind == Node::Group || n.kind == Node::Param)
      for (const std::string& s : n.id) { int i = idx(s); if (i >= 0) watched_.push_back(i); }
    for (const Node& k : n.kids) collectWatched(k);
  }

  // ----- binding: K1-K3 follow what is under the white frame ------------------------------------
  struct Bind { std::array<int, 3> i{ -1, -1, -1 }; std::array<std::string, 3> lab; uint32_t col = kDim; };

  Bind groupBind(const Node* g) const {
    Bind b;
    if (!g) return b;
    for (int k = 0; k < 3; ++k) { b.i[size_t(k)] = idx(g->id[size_t(k)]); b.lab[size_t(k)] = g->lab[size_t(k)]; }
    b.col = g->col;
    return b;
  }

  // What the white frame can rest on in a graphic page: chips, the way to the full menu, then the knobs.
  struct PStop { int kind; int n; };   // kind 0 chip n, 1 "more", 2 knob n
  std::vector<PStop> panelStops(const Node& p) const {
    std::vector<PStop> r;
    for (int c = 0; c < 2; ++c) if (idx(p.chip[size_t(c)]) >= 0) r.push_back({ 0, c });
    if (!p.more.empty() && findLegacy(p.more)) r.push_back({ 1, 0 });
    for (int k = 0; k < 4; ++k) if (idx(p.kid[size_t(k)]) >= 0) r.push_back({ 2, k });
    return r;
  }
  int firstKnobStop(const Node& p) const {
    const std::vector<PStop> ps = panelStops(p);
    for (size_t i = 0; i < ps.size(); ++i) if (ps[i].kind == 2) return int(i);
    return 0;
  }
  // K1-K3 take a window of three of the (up to four) knobs: the first three, or the last three when the frame is on
  // the fourth. The K tags under the knobs always show which ones are bound.
  int panelWindow(const Node& p, int cur) const {
    const std::vector<PStop> ps = panelStops(p);
    int nk = 0, pos = 0;
    for (size_t i = 0; i < ps.size(); ++i) if (ps[i].kind == 2) { if (int(i) == cur) pos = nk; ++nk; }
    if (cur < 0 || cur >= int(ps.size()) || ps[size_t(cur)].kind != 2) return 0;
    return std::max(0, std::min(pos, nk - 3));
  }
  Bind panelBind(const Node& p, int cur) const {
    Bind b;
    std::vector<int> knobs;
    for (int k = 0; k < 4; ++k) if (idx(p.kid[size_t(k)]) >= 0) knobs.push_back(k);
    const int start = panelWindow(p, cur);
    for (int j = 0; j < 3; ++j) {
      if (start + j >= int(knobs.size())) break;
      const int k = knobs[size_t(start + j)];
      b.i[size_t(j)] = idx(p.kid[size_t(k)]);
      b.lab[size_t(j)] = knobLabel(p, k);
    }
    b.col = p.col;
    return b;
  }
  std::string knobLabel(const Node& p, int k) const {
    if (p.title == "MACROS") {                       // the patch names its macros
      const int ni = idx("macro_name_" + std::to_string(k + 1));
      if (ni >= 0) { std::string nm = upper(p_->displayText(ni)); if (!nm.empty() && nm != "0.00") return nm; }
    }
    return p.klab[size_t(k)];
  }

  Bind homeBind(const std::string& key) const {
    if (key == "MOD") return groupBind(quickGroup(*findLegacy({ "MODULATION" })));
    if (key == "PATCH" || key == "MENU") return groupBind(&macroGroup());
    if (const Node* p = panelFor(key)) return panelBind(*p, firstKnobStop(*p));
    return Bind();
  }

  Bind bind(int level) const {
    Bind r;
    if (level < 0) return r;
    const Frame& f = st_[size_t(level)];
    switch (f.t) {
      case Frame::Choice: case Frame::Value: return bind(level - 1);      // a list or a value edit keeps the pots
      case Frame::Home: return homeBind(kHomeStops[std::max(0, std::min(kNumHomeStops - 1, f.cur))].key);
      case Frame::Panel: return panelBind(*f.n, f.cur);
      case Frame::Nav: break;
    }
    const Node* g = nullptr;
    if (f.n->kind == Node::Group) g = f.n;
    else if (f.n->kind == Node::Patches) g = &macroGroup();
    else if (f.cur >= 0 && f.cur < int(f.n->kids.size())) g = quickGroup(f.n->kids[size_t(f.cur)]);
    if (g) return groupBind(g);
    if (!f.n->kids.empty()) {
      const Node& k = f.n->kids[size_t(std::min<int>(f.cur, int(f.n->kids.size()) - 1))];
      if (k.kind == Node::Param) { r.i[0] = idx(k.id[0]); r.lab[0] = k.title; r.col = k.col; return r; }
    }
    return level > 0 ? bind(level - 1) : r;
  }

  // ----- navigation ---------------------------------------------------------------------------
  int count(const Frame& f) const {
    switch (f.t) {
      case Frame::Choice: return int(p_->param(f.param).choices.size());
      case Frame::Value: return 1;
      case Frame::Home: return kNumHomeStops;
      case Frame::Panel: return int(panelStops(*f.n).size());
      default: break;
    }
    if (f.n->kind == Node::Group) return std::max(1, groupCount(*f.n));
    if (f.n->kind == Node::Patches) return int(patchList_.size());
    return int(f.n->kids.size());
  }

  void keepVisible(Frame& f) const {
    if (f.t == Frame::Home || f.t == Frame::Panel) return;
    const int rows = std::max(1, rowsVisible_);
    if (f.cur < f.top) f.top = f.cur;
    if (f.cur >= f.top + rows) f.top = f.cur - rows + 1;
    f.top = std::max(0, std::min(f.top, std::max(0, count(f) - rows)));
  }

  void slide(int dir) { animPending_ = true; animDir_ = dir; }

  void push(Frame f) {
    backSel_ = false;
    st_.push_back(f);
    if (st_.back().t == Frame::Nav && st_.back().n->kind == Node::Patches) {
      rebuildPatchList(st_.back());
      st_.back().cur = patchPosition();
      keepVisible(st_.back());
    }
    slide(+1);
  }

  void back() {
    backSel_ = false;
    if (st_.size() <= 1) return;      // the main screen: nothing
    st_.pop_back();                    // the frame below still holds its cursor, scroll and group: nothing to restore
    slide(-1);
  }
  void home() {
    backSel_ = false;
    if (st_.size() <= 1) return;
    st_.resize(1);
    slide(-1);
  }

  void wheel(int v, bool shift) {
    Frame& f = st_.back();
    if (f.t == Frame::Value) { editValue(f, v, shift); return; }
    if (f.t == Frame::Nav && f.n->kind == Node::Patches && shift) {   // SHIFT + wheel: the type filter
      int old = f.filter;
      f.filter = ((f.filter + (v > 0 ? 1 : -1)) % kNumPatchTypes + kNumPatchTypes) % kNumPatchTypes;
      if (f.filter != old) { rebuildPatchList(f); f.cur = std::min(patchPosition(), std::max(0, int(patchList_.size()) - 1)); f.top = 0; keepVisible(f); }
      return;
    }
    const int n = count(f);
    if (n <= 0) return;
    f.cur = std::max(0, std::min(n - 1, f.cur + v * (shift ? 5 : 1)));
    keepVisible(f);
  }

  void enter() {
    Frame& f = st_.back();
    switch (f.t) {
      case Frame::Home: enterHome(f.cur); return;
      case Frame::Panel: enterPanel(f); return;
      case Frame::Value: back(); return;
      case Frame::Choice: {
        p_->set(f.param, float(f.cur));
        back();
        return;
      }
      case Frame::Nav: break;
    }
    if (f.n->kind == Node::Patches) {
      if (patchIdx_ >= 0 && f.cur >= 0 && f.cur < int(patchList_.size())) {
        p_->set(patchIdx_, float(patchList_[size_t(f.cur)]));
        busyUntil_ = lastTime_ + 3000;   // the load takes up to a second: keep redrawing until the new values are in
      }
      return;
    }
    if (f.n->kind == Node::Group) {
      int k = 0, want = f.cur;
      for (int i = 0; i < 3; ++i) if (!f.n->id[size_t(i)].empty()) { if (k++ == want) { paramAction(idx(f.n->id[size_t(i)])); return; } }
      return;
    }
    if (f.cur < 0 || f.cur >= int(f.n->kids.size())) return;
    const Node& c = f.n->kids[size_t(f.cur)];
    if (c.kind == Node::Param) { paramAction(idx(c.id[0])); return; }
    if (c.title == "SAVE PATCH") {
      if (hooks_.save) { toast_ = hooks_.save(); toastUntil_ = lastTime_ + 2500; busyUntil_ = toastUntil_ + 100; }
      return;
    }
    Frame nf; nf.t = Frame::Nav; nf.n = &c;
    push(nf);
  }

  void enterHome(int cur) {
    const std::string key = kHomeStops[std::max(0, std::min(kNumHomeStops - 1, cur))].key;
    Frame nf;
    if (key == "PATCH") { nf.t = Frame::Nav; nf.n = findLegacy({ "PATCHES" }); }
    else if (key == "MOD") { nf.t = Frame::Nav; nf.n = findLegacy({ "MODULATION" }); }
    else if (key == "MENU") { nf.t = Frame::Nav; nf.n = &tree(); }
    else { nf.t = Frame::Panel; nf.n = panelFor(key); if (nf.n) nf.cur = firstKnobStop(*nf.n); }
    if (nf.n) push(nf);
  }
  void enterPanel(const Frame& f) {
    const std::vector<PStop> ps = panelStops(*f.n);
    if (f.cur < 0 || f.cur >= int(ps.size())) return;
    const PStop s = ps[size_t(f.cur)];
    if (s.kind == 0) paramAction(idx(f.n->chip[size_t(s.n)]));
    else if (s.kind == 2) paramAction(idx(f.n->kid[size_t(s.n)]));
    else if (const Node* m = findLegacy(f.n->more)) { Frame nf; nf.t = Frame::Nav; nf.n = m; push(nf); }
  }

  void paramAction(int i) {
    if (i < 0) return;
    const mpc::Param& pr = p_->param(i);
    if (pr.kind == mpc::Param::Kind::Bool) { p_->set(i, p_->get(i) >= 0.5f ? 0.0f : 1.0f); return; }
    if (pr.kind == mpc::Param::Kind::Choice) {
      if (pr.choices.size() <= 3) {          // a short list is cycled, no list to open
        int n = int(pr.choices.size());
        p_->set(i, float((int(std::lround(p_->get(i))) + 1) % std::max(1, n)));
        return;
      }
      Frame nf; nf.t = Frame::Choice; nf.param = i; nf.n = st_.back().n;
      nf.cur = std::max(0, std::min(int(pr.choices.size()) - 1, int(std::lround(p_->get(i)))));
      rowsVisible_ = std::max(1, rowsVisible_);
      keepVisibleFor(nf);
      push(nf);
      return;
    }
    Frame nf; nf.t = Frame::Value; nf.param = i; nf.n = st_.back().n;
    push(nf);
  }
  void keepVisibleFor(Frame& f) { keepVisible(f); }

  void editValue(const Frame& f, int v, bool shift) {
    const mpc::Param& pr = p_->param(f.param);
    if (pr.kind == mpc::Param::Kind::Int) {
      p_->set(f.param, p_->get(f.param) + float(v * (shift ? 5 : 1)));
    } else {
      const float step = shift ? 0.05f : 0.005f;
      p_->setNormalised(f.param, p_->getNormalised(f.param) + step * float(v));
    }
  }

  std::string patchName(int i) const {
    if (hooks_.name) return hooks_.name(i);
    return p_->param(patchIdx_).choices[size_t(i)];
  }

  void rebuildPatchList(Frame& f) {
    patchList_.clear();
    if (patchIdx_ < 0) return;
    const mpc::Param& pr = p_->param(patchIdx_);
    const char* code = kPatchTypes[f.filter].code;
    for (int i = 0; i < int(pr.choices.size()); ++i) {
      const std::string nm = patchName(i);
      if (nm.empty()) continue;
      if (nm.rfind("User ", 0) == 0 && nm.size() > 5 && std::isdigit(static_cast<unsigned char>(nm[5]))) continue;   // an empty user slot
      if (code[0]) {
        const bool coded = nm.size() > 3 && nm[2] == ' ';
        if (std::strcmp(code, "SY") == 0) { if (coded && nm.compare(0, 2, "SY") != 0 && std::strstr("AR BS BL BR DY FX KY LD PD PC PL RH ST VX", nm.substr(0, 2).c_str())) continue; }
        else if (!coded || nm.compare(0, 2, code) != 0) continue;
      }
      patchList_.push_back(i);
    }
  }
  int patchPosition() const {
    if (patchIdx_ < 0) return 0;
    const int now = int(std::lround(p_->get(patchIdx_)));
    for (size_t i = 0; i < patchList_.size(); ++i) if (patchList_[i] == now) return int(i);
    return 0;
  }

  // ----- drawing ----------------------------------------------------------------------------------
  std::string valueText(int i) const {
    if (i < 0) return "";
    std::string s = p_->displayText(i);
    const std::string& u = p_->param(i).unit;
    if (!u.empty() && s.find(u) == std::string::npos) s += " " + u;
    return s;
  }

  static std::string upper(std::string s) { for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c))); return s; }

  void breadcrumb(std::string& out) const {
    out.clear();
    std::vector<std::string> parts;
    for (const Frame& f : st_) {
      if ((f.t == Frame::Nav || f.t == Frame::Panel) && (parts.empty() || parts.back() != f.n->title)) parts.push_back(f.n->title);
    }
    const Frame& top = st_.back();
    if (top.t == Frame::Choice || top.t == Frame::Value) parts.push_back(upper(p_->param(top.param).name));
    size_t from = parts.size() > 2 ? parts.size() - 2 : 0;
    for (size_t i = from; i < parts.size(); ++i) { if (i > from) out += "  >  "; out += parts[i]; }
    if (from > 0) out = ".. > " + out;
  }

  void bar(Img& g, int x, int y, int w, int h, float v, uint32_t col, int pot, bool live) const {
    g.fill(x, y, w, h, kLine);
    g.fill(x, y, int(std::lround(float(w) * std::max(0.0f, std::min(1.0f, v)))), h, col);
    if (!live && pot >= 0) {   // where the pot sits, until it catches the value
      const int px = x + int(std::lround(float(w) * float(pot) / 127.0f));
      g.triUp(px, y + h, 5, kWhite);
      g.fill(px, y - 2, 1, h + 4, kWhite);
    }
  }

  // The strip with the three pots' names and values: always on the screen outside a group's own page.
  void kstrip(Img& g, int y, int h, const sample_screen_frame_t& f) const {
    const Bind bd = bind(int(st_.size()) - 1);
    const int W = g.w, cw = W / 3;
    g.fill(0, y, W, h, kPanel);
    g.fill(0, y, W, 1, kLine);
    for (int k = 0; k < 3; ++k) {
      const int x = k * cw;
      const int i = bd.i[size_t(k)];
      g.text(x + 6, y + 4, "K" + std::to_string(k + 1), kSmall, true, bd.col);
      if (i < 0) { g.text(x + 28, y + 4, "-", kSmall, false, kDim); continue; }
      const std::string nm = !bd.lab[size_t(k)].empty() ? bd.lab[size_t(k)] : p_->param(i).name;
      g.text(x + 26, y + 4, nm, kSmall, false, kDim, cw - 30);
      g.text(x + 6, y + 19, valueText(i), kMedium, true, kText, cw - 12);
      bar(g, x + 6, y + h - 9, cw - 14, 4, p_->getNormalised(i), bd.col, f.pots[k], f.pots_live[k] != 0);
    }
  }

  void header(Img& g, const sample_screen_frame_t& f) const {
    const uint32_t col = st_.back().n ? st_.back().n->col : kDim;
    g.fill(0, 0, g.w, 22, kPanel);
    g.fill(0, 21, g.w, 1, col);
    std::string bc; breadcrumb(bc);
    const bool atRoot = st_.size() <= 1;
    const int hintW = atRoot ? 0 : 62;
    g.text(8, 3, bc, kMedium, true, kText, g.w - 16 - hintW);
    if (!atRoot) backTag(g, g.w - 62, 2);
  }

  void backTag(Img& g, int x, int y) const {
    g.fill(x, y, 58, 18, backSel_ ? 0xffe135 : kPanelHi);
    g.rect(x, y, 58, 18, 2, backSel_ ? kWhite : 0x000000);
    g.text(x, y + 3, "< BACK", kSmall, true, backSel_ ? 0x000000 : kText, 58, 1);
  }

  void row(Img& g, int x, int y, int w, int h, const Node& c, bool sel, const sample_screen_frame_t& fr) const {
    g.fill(x, y, w, h, sel ? kPanelHi : kPanel);
    g.fill(x, y, 4, h, c.col);
    int tx = x + 12;
    const int tw = (c.kind == Node::Group) ? 104 : w / 2 - 20;
    g.text(tx, y + (h - face(kMedium, true).height) / 2, c.title, kMedium, true, kText, tw);
    if (c.kind == Node::Group) {
      int cx = x + 12 + tw + 8;
      const int cw = (x + w - 10 - cx) / 3;
      for (int k = 0; k < 3; ++k) {
        if (c.id[size_t(k)].empty()) continue;
        const int i = idx(c.id[size_t(k)]);
        g.text(cx + k * cw, y + 3, c.lab[size_t(k)], kSmall, false, kDim, cw - 4);
        g.text(cx + k * cw, y + 16, i >= 0 ? valueText(i) : "n/a", kSmall, true, kText, cw - 4);
      }
    } else if (c.kind == Node::Param) {
      const int i = idx(c.id[0]);
      if (i >= 0) {
        const bool isBool = p_->param(i).kind == mpc::Param::Kind::Bool;
        const std::string v = isBool ? (p_->get(i) >= 0.5f ? "ON" : "OFF") : valueText(i);
        const uint32_t vc = isBool ? (p_->get(i) >= 0.5f ? kOk : kDim) : kText;
        g.text(x + w / 2 - 6, y + (h - face(kMedium, true).height) / 2, v, kMedium, true, vc, w / 2 - 22, 2);
      }
      g.triRight(x + w - 14, y + h / 2 - 5, 10, kDim);
    } else if (c.kind == Node::Patches) {
      const std::string nm = patchIdx_ >= 0 ? p_->displayText(patchIdx_) : "";
      g.text(x + w / 2 - 6, y + (h - face(kMedium, true).height) / 2, nm, kMedium, false, kText, w / 2 - 22, 2);
      g.triRight(x + w - 14, y + h / 2 - 5, 10, kDim);
    } else {
      g.triRight(x + w - 14, y + h / 2 - 5, 10, c.col);
    }
    if (sel) g.rect(x, y, w, h, 2, kWhite);   // the white frame
  }

  void scrollbar(Img& g, int x, int y, int h, int total, int top, int rows) const {
    if (total <= rows) return;
    g.fill(x, y, 3, h, kLine);
    const int th = std::max(8, h * rows / total);
    const int ty = y + (h - th) * top / std::max(1, total - rows);
    g.fill(x, ty, 3, th, kDim);
  }

  void render(Img& g, const sample_screen_frame_t& fr) {
    g.fill(0, 0, g.w, g.h, kBg);
    halftone(g, 0, 0, g.w, g.h, 0x3a2a78);
    renderLevel(g, int(st_.size()) - 1, fr);
    if (lastTime_ < toastUntil_) {
      g.fill(20, g.h / 2 - 18, g.w - 40, 36, kAcid);
      comicBox(g, 20, g.h / 2 - 18, g.w - 40, 36);
      g.text(20, g.h / 2 - 8, toast_, kMedium, true, kInk, g.w - 40, 1);
    }
  }

  void renderLevel(Img& g, int level, const sample_screen_frame_t& fr) {
    Frame& f = st_[size_t(level)];
    switch (f.t) {
      case Frame::Home: renderHome(g, f, fr); return;
      case Frame::Panel: renderPanel(g, f, fr); return;
      case Frame::Value: renderLevel(g, level - 1, fr); popup(g, f, fr); return;   // the value edit floats over the page
      default: renderLegacy(g, f, fr); return;
    }
  }

  void renderLegacy(Img& g, Frame& f, const sample_screen_frame_t& fr) {
    const bool big = g.h >= 200;
    const int artH = big && f.t != Frame::Choice && !(f.n->kind == Node::Group) ? (f.n->title == "SYSTEM" ? 42 : 32) : 0;
    const int footH = big ? 50 : 42;
    const int rowH = big ? 34 : 30;
    header(g, fr);

    if (f.t == Frame::Nav && f.n->kind == Node::Group) {
      renderGroup(g, f, fr);
      return;
    }

    const int areaY = 26 + artH, areaH = g.h - areaY - footH - 2;
    if (artH) banner(g, 6, 25, g.w - 12, artH - 3, f.n->title, f.n->col, fr);
    rowsVisible_ = std::max(1, areaH / rowH);
    keepVisible(f);
    const int rows = rowsVisible_;
    const int rw = g.w - 12;

    if (f.t == Frame::Choice) {
      const mpc::Param& pr = p_->param(f.param);
      const int now = int(std::lround(p_->get(f.param)));
      for (int r = 0; r < rows; ++r) {
        const int k = f.top + r;
        if (k >= int(pr.choices.size())) break;
        const int y = areaY + r * rowH;
        const bool sel = k == f.cur;
        g.fill(6, y, rw, rowH - 2, sel ? kPanelHi : kPanel);
        g.text(18, y + (rowH - 2 - face(kMedium, true).height) / 2, pr.choices[size_t(k)], kMedium, sel, kText, rw - 50);
        if (k == now) g.fill(rw - 6, y + (rowH - 2) / 2 - 4, 8, 8, kOk);
        if (sel) g.rect(6, y, rw, rowH - 2, 2, kWhite);
      }
      scrollbar(g, g.w - 4, areaY, rows * rowH, int(pr.choices.size()), f.top, rows);
    } else if (f.n->kind == Node::Patches) {
      const int now = patchIdx_ >= 0 ? int(std::lround(p_->get(patchIdx_))) : -1;
      g.text(8, areaY, std::string("TYPE: ") + kPatchTypes[f.filter].name + "   (" + std::to_string(patchList_.size()) + ")", kSmall, true, f.n->col);
      g.text(0, areaY, "SHIFT+TURN = type", kSmall, false, kDim, g.w - 8, 2);
      const int py = areaY + 16;
      const int prowH = rowH - 4;
      const int prow = std::max(1, (g.h - py - footH - 2) / prowH);
      rowsVisible_ = prow;
      keepVisible(f);
      for (int r = 0; r < prow; ++r) {
        const int k = f.top + r;
        if (k >= int(patchList_.size())) break;
        const int pi = patchList_[size_t(k)];
        const std::string nm = patchName(pi);
        const int y = py + r * prowH;
        const bool sel = k == f.cur;
        g.fill(6, y, rw, prowH - 2, sel ? kPanelHi : kPanel);
        const bool coded = nm.size() > 3 && nm[2] == ' ';
        if (coded) g.text(14, y + (prowH - 2 - face(kSmall, true).height) / 2, nm.substr(0, 2), kSmall, true, f.n->col);
        g.text(coded ? 38 : 14, y + (prowH - 2 - face(kMedium, true).height) / 2, coded ? nm.substr(3) : nm, kMedium, sel, kText, rw - 70);
        if (pi == now) g.fill(rw - 6, y + (prowH - 2) / 2 - 4, 8, 8, kOk);
        if (sel) g.rect(6, y, rw, prowH - 2, 2, kWhite);
      }
      scrollbar(g, g.w - 4, py, prow * prowH, int(patchList_.size()), f.top, prow);
    } else {
      for (int r = 0; r < rows; ++r) {
        const int k = f.top + r;
        if (k >= int(f.n->kids.size())) break;
        row(g, 6, areaY + r * rowH, rw, rowH - 2, f.n->kids[size_t(k)], k == f.cur, fr);
      }
      scrollbar(g, g.w - 4, areaY, rows * rowH, int(f.n->kids.size()), f.top, rows);
    }
    kstrip(g, g.h - footH, footH, fr);
  }

  // ----- the pictures ------------------------------------------------------------------------------
  float N(const std::string& id) const { const int i = idx(id); return i >= 0 ? p_->getNormalised(i) : 0.0f; }

  static void dial(Img& g, int cx, int cy, int R, float v, uint32_t col, bool tracked = true) {
    v = std::max(0.0f, std::min(1.0f, v));
    const float a0 = -2.356f, span = 4.712f;
    const float thick = R >= 22 ? 5.0f : 4.0f;
    for (int y = cy - R - 1; y <= cy + R + 1; ++y)
      for (int x = cx - R - 1; x <= cx + R + 1; ++x) {
        const float dx = float(x - cx), dy = float(y - cy), r = std::sqrt(dx * dx + dy * dy);
        if (r > float(R) + 1.0f) continue;
        if (r >= float(R) - thick - 0.5f) {                       // the ring
          const float ang = std::atan2(dx, -dy);
          if (ang < a0 - 0.02f || ang > a0 + span + 0.02f) continue;
          const float cov = std::min(std::min(1.0f, float(R) + 0.5f - r), std::min(1.0f, r - (float(R) - thick) + 0.5f));
          const uint32_t c = tracked && (ang - a0) / span <= v ? col : 0x2a3140;
          g.blendPx(x, y, c, int(255.0f * std::max(0.0f, cov)));
        } else if (r < float(R) - thick - 2.0f) {                  // the cap
          g.blendPx(x, y, 0x10141b, 255);
        }
      }
    const float ang = a0 + v * span;                                // the pointer
    const float r0 = float(R) * 0.15f, r1 = float(R) - thick - 3.0f;
    g.line(cx + int(std::lround(std::sin(ang) * r0)), cy - int(std::lround(std::cos(ang) * r0)),
           cx + int(std::lround(std::sin(ang) * r1)), cy - int(std::lround(std::cos(ang) * r1)), kText, 2, cx - R, cy - R, 2 * R + 1, 2 * R + 1);
  }

  void gfxWave(Img& g, int x, int y, int w, int h, uint32_t col, int osc, bool small) {
    g.fill(x, y, w, h, 0x0a0d12);
    const int fi = idx("v_osc_" + std::to_string(osc + 1) + "_wave_frame");
    const float f01 = fi >= 0 ? std::max(0.0f, std::min(1.0f, p_->get(fi) / 255.0f)) : 0.0f;
    std::vector<float>& c = waveCache_[size_t(osc)];
    if (wave_) {
      waveTmp_.assign(size_t(kGhosts + 1) * size_t(kPts), 0.0f);
      int nf = 0;
      if (wave_(osc, f01, kGhosts, kPts, waveTmp_.data(), &nf)) c = waveTmp_;
    }
    if (c.size() != size_t(kGhosts + 1) * size_t(kPts)) {                 // nothing to read yet: a sine, so the box is not empty
      c.assign(size_t(kGhosts + 1) * size_t(kPts), 0.0f);
      for (int r = 0; r <= kGhosts; ++r) for (int i = 0; i < kPts; ++i) c[size_t(r) * kPts + size_t(i)] = std::sin(float(i) / float(kPts - 1) * 6.2832f);
    }
    const float totalDx = float(w) * 0.17f, totalDy = float(h) * 0.30f;
    const float amp = float(h) * (small ? 0.20f : 0.21f), base = float(y) + float(h) * 0.68f;
    const int wid = int(float(w) - totalDx - 8.0f), x0 = x + 4;
    auto pt = [&](int row, int i, float depth, int& px, int& py) {
      px = x0 + (i * wid) / (kPts - 1) + int(totalDx * depth);
      py = int(std::lround(base - totalDy * depth - c[size_t(row) * size_t(kPts) + size_t(i)] * amp));
    };
    for (int gi = kGhosts - 1; gi >= 0; --gi) {                            // the frames behind, grey, back to front
      const float depth = float(gi + 1) / float(kGhosts + 1);
      for (int i = 0; i + 1 < kPts; ++i) {
        int ax, ay, bx, by; pt(gi, i, depth, ax, ay); pt(gi, i + 1, depth, bx, by);
        g.line(ax, ay, bx, by, 0x465064, 1, x, y, w, h);
      }
    }
    int prevx = 0, prevy = 0;                                              // the frame in use, in front: filled, bright
    for (int i = 0; i < kPts; ++i) {
      int px, py; pt(kGhosts, i, 0.0f, px, py);
      if (i > 0) {
        for (int xx = prevx + 1; xx <= px; ++xx) {
          const int yy = prevx == px ? py : prevy + (py - prevy) * (xx - prevx) / (px - prevx);
          const int yb = int(base);
          g.fillA(xx, std::min(yy, yb), 1, std::abs(yb - yy) + 1, col, 70);
        }
        g.line(prevx, prevy, px, py, col, small ? 1 : 2, x, y, w, h);
      }
      prevx = px; prevy = py;
    }
  }

  void gfxFilter(Img& g, int x, int y, int w, int h, uint32_t col, bool small) {
    g.fill(x, y, w, h, 0x0a0d12);
    if (!small) {
      for (int k = 0; k < 4; ++k) g.fill(x + (w * (k + 1)) / 5, y, 1, h, 0x141a24);
      g.fill(x, y + h * 2 / 5, w, 1, 0x141a24);
    }
    const float note = 8.0f + N("v_filter_1_cutoff") * 128.0f;
    const float fc = std::max(30.0f, std::min(18000.0f, 440.0f * std::pow(2.0f, (note - 69.0f) / 12.0f)));
    const float res = N("v_filter_1_resonance"), blend = N("v_filter_1_blend");
    const float Q = 0.55f + res * res * 9.0f;
    int prevy = 0;
    for (int px = 0; px < w; ++px) {
      const float f = 20.0f * std::pow(1000.0f, float(px) / float(std::max(1, w - 1)));
      const float wn = f / fc, d1 = 1.0f - wn * wn, den = std::sqrt(d1 * d1 + (wn / Q) * (wn / Q));
      const float lp = 1.0f / den, bp = (wn / Q) / den, hp = wn * wn / den, b = blend * 2.0f;
      float mag = b < 1.0f ? lp * (1.0f - b) + bp * b : bp * (2.0f - b) + hp * (b - 1.0f);
      mag *= mag;                                                          // 24 dB per octave
      const float db = 20.0f * std::log10(std::max(mag, 1e-4f));
      const float t = std::max(0.0f, std::min(1.0f, (db + 40.0f) / 58.0f));
      const int yy = y + h - 3 - int(t * float(h - 8));
      g.fillA(x + px, yy, 1, y + h - yy, col, 55);
      if (px > 0) g.line(x + px - 1, prevy, x + px, yy, col, small ? 1 : 2, x, y, w, h);
      prevy = yy;
    }
  }

  void gfxEnv(Img& g, int x, int y, int w, int h, uint32_t col, int env, bool small) {
    g.fill(x, y, w, h, 0x0a0d12);
    const std::string e = "v_env_" + std::to_string(env + 1) + "_";
    const float an = N(e + "attack"), dn = N(e + "decay"), sn = N(e + "sustain"), rn = N(e + "release");
    float wa = 0.02f + 0.30f * std::sqrt(an), wd = 0.03f + 0.34f * std::sqrt(dn), wh = 0.20f, wr = 0.03f + 0.34f * std::sqrt(rn);
    const float tot = wa + wd + wh + wr;
    const int m = 5, iw = w - 2 * m, top = y + 6, bot = y + h - 5;
    const int xs[5] = { x + m, x + m + int(iw * wa / tot), x + m + int(iw * (wa + wd) / tot), x + m + int(iw * (wa + wd + wh) / tot), x + m + iw };
    const int ys[5] = { bot, top, bot - int(sn * float(bot - top)), bot - int(sn * float(bot - top)), bot };
    for (int s = 0; s < 4; ++s)
      for (int xx = xs[s]; xx <= xs[s + 1]; ++xx) {
        const int yy = xs[s + 1] == xs[s] ? ys[s + 1] : ys[s] + (ys[s + 1] - ys[s]) * (xx - xs[s]) / (xs[s + 1] - xs[s]);
        g.fillA(xx, yy, 1, bot - yy + 1, col, 60);
      }
    for (int s = 0; s < 4; ++s) g.line(xs[s], ys[s], xs[s + 1], ys[s + 1], col, small ? 1 : 2, x, y, w, h);
    if (!small) for (int s = 1; s < 4; ++s) { g.fill(xs[s] - 3, ys[s] - 3, 7, 7, col); g.fill(xs[s] - 1, ys[s] - 1, 3, 3, 0x0a0d12); }
  }

  void chip(Img& g, int x, int y, int w, int h, const std::string& label, const std::string& value, uint32_t col, bool sel, bool off = false) const {
    g.fill(x, y, w, h, sel ? kPanelHi : kPanel);
    g.rect(x, y, w, h, 1, kLine);
    int tx = x + 5;
    if (!label.empty()) tx += int(g.text(tx, y + (h - face(kSmall, true).height) / 2, label, kSmall, true, off ? kDim : col)) + 5;
    if (!value.empty()) g.text(tx, y + (h - face(kSmall, false).height) / 2, value, kSmall, false, off ? kDim : kText, x + w - 4 - tx);
    if (sel) g.rect(x - 1, y - 1, w + 2, h + 2, 2, kWhite);
  }

  std::string chipText(const std::string& id) const {
    const int i = idx(id);
    if (i < 0) return "";
    const mpc::Param& pr = p_->param(i);
    if (pr.kind == mpc::Param::Kind::Bool) return p_->get(i) >= 0.5f ? "ON" : "OFF";
    if (id == "quality") return valueText(i) + " MODE";
    if (id == "max_voices") return valueText(i) + " VOICES";
    return valueText(i);
  }

  // ----- the main page: the Live's main screen, on 320 x 218 -----------------------------------------
  struct R4 { int x, y, w, h; };
  R4 homeRect(int stop, int W, int H) const {
    const float sx = float(W) / 320.0f, sy = float(H) / 218.0f;
    auto S = [&](int x, int y, int w, int h) { return R4{ int(x * sx), int(y * sy), int(w * sx), int(h * sy) }; };
    switch (stop) {
      case 0: return S(126, 3, 190, 22);
      case 1: return S(4, 30, 66, 18);
      case 2: return S(74, 30, 92, 18);
      case 3: return S(170, 30, 72, 18);
      case 4: return S(246, 30, 70, 18);
      case 5: case 6: case 7: case 8: return S(4 + (stop - 5) * 79, 51, 76, 58);
      case 9: case 10: case 11: return S(4 + (stop - 9) * 63, 112, 60, 42);
      default: return S(196, 112, 120, 42);
    }
  }

  void renderHome(Img& g, Frame& f, const sample_screen_frame_t& fr) {
    const int W = g.w, H = g.h;
    const int cur = std::max(0, std::min(kNumHomeStops - 1, f.cur));
    // title and patch chip
    g.text(6, 1, "WARPLINE", kMedium, true, kText);
    const float pw = g.text(6, 14, "POCKET", kSmall, true, 0x3fe0b0);
    g.text(6 + int(pw) + 5, 14, "by ZTM", kSmall, false, kDim);
    {
      const R4 r = homeRect(0, W, H);
      g.fill(r.x, r.y, r.w, r.h, cur == 0 ? kPanelHi : kPanel);
      g.rect(r.x, r.y, r.w, r.h, 1, kLine);
      std::string nm = patchIdx_ >= 0 ? p_->displayText(patchIdx_) : "";
      const bool coded = nm.size() > 3 && nm[2] == ' ';
      int tx = r.x + 6;
      if (coded) { tx += int(g.text(tx, r.y + 4, nm.substr(0, 2), kSmall, true, 0x3fe0b0)) + 6; nm = nm.substr(3); }
      g.text(tx, r.y + 3, nm, kMedium, true, kText, r.x + r.w - 6 - tx);
      if (cur == 0) g.rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, 2, kWhite);
    }
    // chips: ARP, GRAINZ, MOD, MENU
    {
      const bool arpOn = N("arp_on") >= 0.5f;
      std::string arpV = arpOn ? valueText(idx("arp_mode")) : "OFF";
      const bool grOn = N("gr_on") >= 0.5f;
      std::string grV = grOn ? valueText(idx("gr_mix")) : "OFF";
      int used = 0;
      for (int n = 1; n <= 16; ++n) { const int i = idx("mod_" + std::to_string(n) + "_src"); if (i >= 0 && p_->get(i) >= 0.5f) ++used; }
      const std::string modV = used ? std::to_string(used) : "OFF";
      const R4 a = homeRect(1, W, H), b = homeRect(2, W, H), c = homeRect(3, W, H), d = homeRect(4, W, H);
      chip(g, a.x, a.y, a.w, a.h, "ARP", arpV, 0xffa24a, cur == 1, !arpOn);
      chip(g, b.x, b.y, b.w, b.h, "GRAINZ", grV, 0xe46bff, cur == 2, !grOn);
      chip(g, c.x, c.y, c.w, c.h, "MOD", modV, 0x3fe0b0, cur == 3, used == 0);
      chip(g, d.x, d.y, d.w, d.h, "", "", kText, cur == 4);
      g.text(d.x, d.y + (d.h - face(kSmall, true).height) / 2, "MENU", kSmall, true, kText, d.w, 1);
    }
    // the four oscillator / filter cards
    for (int stop = 5; stop <= 8; ++stop) {
      const R4 r = homeRect(stop, W, H);
      const Node* p = panelFor(kHomeStops[stop].key);
      if (!p) continue;
      g.fill(r.x, r.y, r.w, r.h, kPanel);
      g.rect(r.x, r.y, r.w, r.h, 1, kLine);
      g.text(r.x + 5, r.y + 2, p->title, kSmall, true, p->col, r.w - 8);
      const int gy = r.y + 18, gh = r.h - 36;
      std::string val;
      if (p->gfx == Node::Wave) { gfxWave(g, r.x + 3, gy, r.w - 6, gh, p->col, p->gidx, true); val = "WT " + valueText(idx(p->kid[0])); }
      else { gfxFilter(g, r.x + 3, gy, r.w - 6, gh, p->col, true); val = valueText(idx(p->kid[0])); }
      g.text(r.x + 2, r.y + r.h - 16, val, kSmall, true, kText, r.w - 4, 1);
      if (cur == stop) g.rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, 2, kWhite);
    }
    // modulation: the three envelopes
    for (int stop = 9; stop <= 11; ++stop) {
      const R4 r = homeRect(stop, W, H);
      const Node* p = panelFor(kHomeStops[stop].key);
      if (!p) continue;
      g.fill(r.x, r.y, r.w, r.h, kPanel);
      g.rect(r.x, r.y, r.w, r.h, 1, kLine);
      g.text(r.x + 5, r.y + 2, p->title.substr(0, 5), kSmall, true, p->col, r.w - 8);
      gfxEnv(g, r.x + 3, r.y + 17, r.w - 6, r.h - 19, p->col, p->gidx, true);
      if (cur == stop) g.rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, 2, kWhite);
    }
    // macros: four small dials
    {
      const R4 r = homeRect(12, W, H);
      const Node* p = panelFor("MACROS");
      g.fill(r.x, r.y, r.w, r.h, kPanel);
      g.rect(r.x, r.y, r.w, r.h, 1, kLine);
      g.text(r.x + 5, r.y + 2, "MACROS", kSmall, true, p ? p->col : kText);
      if (p)
        for (int k = 0; k < 4; ++k) {
          dial(g, r.x + 16 + k * 29, r.y + 29, 10, N(p->kid[size_t(k)]), p->col);
        }
      if (cur == 12) g.rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, 2, kWhite);
    }
    // the sound, live: waveform on the left, spectrum on the right
    {
      const int y = int(158.0f * float(H) / 218.0f), h = H - 28 - y - 4;
      g.fill(4, y, W - 8, h, 0x0a0718);
      halftone(g, 4, y, W - 8, h, 0x6a4cc0);
      scope(g, 4, y, W * 5 / 8, h, kCyan);
      spectrum(g, W * 5 / 8 + 10, y + 2, W * 3 / 8 - 16, h - 2, 14);
      comicBox(g, 4, y, W - 8, h);
      const int oct = hooks_.viz ? hooks_.viz->octave.load() : 0;
      if (oct) g.text(8, y + 2, std::string("OCT ") + (oct > 0 ? "+" : "") + std::to_string(oct), kSmall, true, kAcid);
      onomatopoeia(g, W / 2, y + h / 2, fr.time_ms);
    }
    // K1-K3: one compact line
    {
      const Bind bd = bind(int(st_.size()) - 1);
      const int y = H - 28, cw = W / 3;
      g.fill(0, y, W, 28, kPanel);
      g.fill(0, y, W, 1, kLine);
      for (int k = 0; k < 3; ++k) {
        const int x = k * cw, i = bd.i[size_t(k)];
        g.text(x + 5, y + 3, "K" + std::to_string(k + 1), kSmall, true, bd.col);
        if (i < 0) continue;
        const std::string vt = valueText(i);
        g.text(x + 24, y + 3, bd.lab[size_t(k)].empty() ? p_->param(i).name : bd.lab[size_t(k)], kSmall, false, kDim, cw - 24 - 50);
        g.text(x + cw - 56, y + 3, vt, kSmall, true, kText, 50, 2);
        bar(g, x + 5, y + 21, cw - 12, 4, p_->getNormalised(i), bd.col, fr.pots[k], fr.pots_live[k] != 0);
      }
    }
  }

  // ----- a module's page: the Live's panel (picture, up to four knobs) ---------------------------------
  void renderPanel(Img& g, Frame& f, const sample_screen_frame_t& fr) {
    const Node& p = *f.n;
    const int W = g.w, H = g.h;
    const std::vector<PStop> ps = panelStops(p);
    const int cur = std::max(0, std::min(int(ps.size()) - 1, f.cur));
    const int start = panelWindow(p, cur);
    g.fill(0, 0, W, 24, kPanel);
    g.fill(0, 23, W, 1, p.col);
    if (backSel_) backTag(g, 6, 3); else g.text(8, 3, p.title, kMedium, true, p.col, 96);
    // chips on the right, drawn from the right edge
    int right = W - 4;
    std::vector<std::pair<int, R4>> boxes;
    for (int s = int(ps.size()) - 1; s >= 0; --s) {
      if (ps[size_t(s)].kind == 2) continue;
      const bool more = ps[size_t(s)].kind == 1;
      const int cw = more ? 52 : ((W - 112 - 56) / std::max(1, int(p.chip[0].empty() || p.chip[1].empty() ? 1 : 2)) - 4);
      const int x = right - std::min(cw, more ? 52 : 104);
      const R4 r{ x, 3, right - x, 18 };
      right = x - 4;
      if (more) { chip(g, r.x, r.y, r.w, r.h, "", "", kText, s == cur); g.text(r.x, r.y + (r.h - face(kSmall, true).height) / 2, "MORE", kSmall, true, kText, r.w - 8, 1); g.triRight(r.x + r.w - 9, r.y + 5, 8, kText); }
      else chip(g, r.x, r.y, r.w, r.h, "", chipText(p.chip[size_t(ps[size_t(s)].n)]), kText, s == cur);
    }
    const bool hasGfx = p.gfx != Node::None;
    const int ky = hasGfx ? 142 : 122, R = hasGfx ? 19 : 28;
    if (hasGfx) {
      if (p.gfx == Node::Wave) gfxWave(g, 6, 28, W - 12, 78, p.col, p.gidx, false);
      else if (p.gfx == Node::Filter) gfxFilter(g, 6, 28, W - 12, 78, p.col, false);
      else gfxEnv(g, 6, 28, W - 12, 78, p.col, p.gidx, false);
      liveOverlay(g, 6, 28, W - 12, 78, p, fr);
      comicBox(g, 6, 28, W - 12, 78);
    } else banner(g, 6, 28, W - 12, 44, p.title, p.col, fr);
    // knobs
    std::vector<int> knobs, stopOfKnob;
    for (int k = 0; k < 4; ++k) if (idx(p.kid[size_t(k)]) >= 0) knobs.push_back(k);
    for (size_t s = 0; s < ps.size(); ++s) if (ps[s].kind == 2) stopOfKnob.push_back(int(s));
    const int nk = int(knobs.size());
    for (int j = 0; j < nk; ++j) {
      const int k = knobs[size_t(j)], i = idx(p.kid[size_t(k)]);
      const int cx = (W / nk) * j + W / (2 * nk);
      const bool sel = stopOfKnob[size_t(j)] == cur;
      dial(g, cx, ky, R, p_->getNormalised(i), p.col);
      g.text(cx - 40, ky + R + 5, knobLabel(p, k), kSmall, true, kDim, 80, 1);
      g.text(cx - 40, ky + R + 19, valueText(i), kMedium, true, kText, 80, 1);
      if (j >= start && j < start + 3) {
        const int slot = j - start;
        const bool live = fr.pots_live[slot] != 0;
        g.text(cx - 20, ky - R - 14, "K" + std::to_string(slot + 1), kSmall, true, p.col, 40, 1);
        if (!live && fr.pots[slot] >= 0) g.triUp(cx, ky - R - 1, 4, kWhite);   // a pot that has not caught the value yet
      }
      if (sel) g.rect(cx - 38, ky - R - 16, 76, 2 * R + 56, 2, kWhite);
    }
    g.text(0, H - 14, "PUSH = edit    ERASE = back    -/+ = octave", kSmall, false, kDim, W, 1);
    (void)fr;
  }

  void popup(Img& g, Frame& f, const sample_screen_frame_t& fr) {
    const Bind bd = bind(int(st_.size()) - 1);
    const mpc::Param& pr = p_->param(f.param);
    const int w = 232, h = 88, x = (g.w - w) / 2, y = (g.h - h) / 2;
    g.fillA(0, 0, g.w, g.h, 0x000000, 150);
    g.fill(x, y, w, h, kPanelHi);
    g.rect(x, y, w, h, 2, kWhite);
    g.text(x, y + 5, pr.name, kSmall, false, kDim, w, 1);
    g.text(x, y + 20, valueText(f.param), kLarge, true, kText, w, 1);
    bar(g, x + 16, y + 56, w - 32, 8, p_->getNormalised(f.param), bd.col == kDim ? kWhite : bd.col, -1, true);
    g.text(x, y + h - 17, "TURN=fine  SHIFT=coarse  PUSH=ok", kSmall, false, kDim, w, 1);
    (void)fr;
  }

  // A group opened: its three parameters as K1 / K2 / K3 columns; the white frame picks the one the encoder acts on.
  void renderGroup(Img& g, Frame& f, const sample_screen_frame_t& fr) {
    const Node& n = *f.n;
    const int cw = (g.w - 8) / 3, top = 30, hh = g.h - top - 22;
    int k = 0;
    for (int i = 0; i < 3; ++i) {
      const int x = 4 + i * cw;
      g.fill(x + 2, top, cw - 4, hh, kPanel);
      g.fill(x + 2, top, cw - 4, 3, n.col);
      g.text(x + 8, top + 8, "K" + std::to_string(i + 1), kMedium, true, n.col);
      const int pi = idx(n.id[size_t(i)]);
      if (n.id[size_t(i)].empty() || pi < 0) { g.text(x + 2, top + hh / 2 - 8, "-", kMedium, false, kDim, cw - 4, 1); continue; }
      const mpc::Param& pr = p_->param(pi);
      g.text(x + 8, top + 30, n.lab[size_t(i)].empty() ? pr.name : n.lab[size_t(i)], kSmall, false, kDim, cw - 16);
      g.text(x + 4, top + 54, valueText(pi), pr.kind == mpc::Param::Kind::Choice ? kMedium : kLarge, true, kText, cw - 8, 1);
      const bool live = fr.pots_live[i] != 0;
      bar(g, x + 10, top + hh - 34, cw - 24, 8, p_->getNormalised(pi), n.col, fr.pots[i], live);
      if (!live && fr.pots[i] >= 0) g.text(x + 4, top + hh - 20, "turn K" + std::to_string(i + 1) + " to catch", kSmall, false, kDim, cw - 8, 1);
      if (k++ == f.cur) g.rect(x, top - 2, cw, hh + 4, 2, kWhite);   // the white frame
    }
    g.text(0, g.h - 18, "PUSH = edit    ERASE = back    -/+ = octave", kSmall, false, kDim, g.w, 1);
  }

 #include "PocketArt.h"

 public:
  // Called by the host's thread before each draw: begin a slide if a navigation happened.
  void beginFrame(uint64_t now) {
    lastTime_ = now;
    if (animPending_) {
      animPending_ = false;
      if (!lastStill_.empty() && int(lastStill_.size()) == snap_.w * snap_.h) { snap_.px = lastStill_; animT0_ = now; }
    }
  }
};

}  // namespace pocket
