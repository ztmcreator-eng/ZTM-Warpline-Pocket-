// PocketArt.h - the comics / cyberpunk drawings of Warpline Pocket: halftone, ink frames, live scope and spectrum,
// onomatopoeia on hits, one animated banner per family of pages. All drawn in code, no image files.
// Included inside pocket::Screen (PocketUI.h). Part of Warpline. GPLv3 (see LICENSE).

  static constexpr uint32_t kCyan = 0x22e4ff, kPink = 0xff2d95, kAcid = 0xffe135, kInk = 0x000000;

  void halftone(Img& g, int x, int y, int w, int h, uint32_t col) const {
    for (int j = 0; j * 6 < h; ++j)
      for (int i = (j & 1) * 3; i < w; i += 6) {
        g.blendPx(x + i, y + j * 6, col, 40 + 110 * i / std::max(1, w));
        if (i > w * 2 / 3) g.blendPx(x + i + 1, y + j * 6, col, 90);
      }
  }
  void comicBox(Img& g, int x, int y, int w, int h) const {
    g.rect(x - 2, y - 2, w + 4, h + 4, 2, kInk);
    g.fill(x + 2, y + h + 2, w + 1, 2, kPink);
    g.fill(x + w + 2, y + 2, 2, h + 2, kPink);
    g.fill(x - 2, y - 2, 12, 3, kAcid);
  }

  float sampleAt(int back) const {   // `back` samples before now
    const uint32_t w = hooks_.viz->write.load(std::memory_order_relaxed);
    return hooks_.viz->ring[(w - 1u - uint32_t(back)) % Viz::kN].load(std::memory_order_relaxed);
  }
  float level() const { return hooks_.viz ? std::min(1.0f, hooks_.viz->level.load()) : 0.0f; }

  void scope(Img& g, int x, int y, int w, int h, uint32_t col) const {
    if (!hooks_.viz) return;
    int start = 300;   // steady picture: start on a rising zero crossing
    for (int b = 300; b < 700; ++b) if (sampleAt(b) >= 0 && sampleAt(b + 1) < 0) { start = b; break; }
    const float gain = 0.46f * float(h) / std::max(0.12f, level());
    const int mid = y + h / 2;
    int px = 0, py = mid;
    for (int i = 0; i < w; i += 2) {
      const int yy = std::max(y + 1, std::min(y + h - 2, mid - int(sampleAt(start - i * 300 / w) * gain)));
      if (i) {
        g.line(x + px, py + 3, x + i, yy + 3, kPink, 1, x, y, w, h);
        g.line(x + px, py, x + i, yy, col, 2, x, y, w, h);
      }
      px = i; py = yy;
    }
  }

  void spectrum(Img& g, int x, int y, int w, int h, int bands) const {
    if (!hooks_.viz) return;
    constexpr int N = 192;
    float s[N];
    for (int i = 0; i < N; ++i) s[i] = sampleAt(N - 1 - i) * (0.5f - 0.5f * std::cos(6.2832f * float(i) / (N - 1)));
    for (int b = 0; b < bands; ++b) {
      const float hz = 60.0f * std::pow(80.0f, float(b) / float(bands - 1));       // 60 Hz .. 4.8 kHz
      const float k = 2.0f * std::cos(6.2832f * hz / 11025.0f);
      float a = 0, c = 0;
      for (int i = 0; i < N; ++i) { const float t = s[i] + k * a - c; c = a; a = t; }
      const float mag = std::sqrt(std::max(0.0f, a * a + c * c - k * a * c)) / (N * 0.25f);
      const int bh = int(std::min(1.0f, std::sqrt(mag) * 1.8f) * float(h));
      const int bx = x + b * w / bands, bw = std::max(2, w / bands - 2);
      for (int yy = 0; yy < bh; yy += 4)
        g.fill(bx, y + h - 3 - yy, bw, 3, yy > h * 2 / 3 ? kPink : yy > h / 3 ? kAcid : kCyan);
    }
  }

  // A comic starburst with a word, on each new attack.
  void onomatopoeia(Img& g, int cx, int cy, uint64_t now) {
    const float l = level();
    if (l > 0.08f && l > lastLevel_ * 1.6f + 0.05f) { hitAt_ = now; ++hitNo_; }
    lastLevel_ = l;
    if (!hitAt_ || now - hitAt_ > 280) return;
    static const char* const word[] = { "BAM!", "ZAP!", "WHAM!", "VOOM!" };
    int px = 0, py = 0;
    for (int i = 0; i <= 18; ++i) {
      const float a = float(i) * 0.34907f, r = (i & 1) ? 13.0f : 27.0f;
      const int nx = cx + int(std::cos(a) * r * 1.3f), ny = cy + int(std::sin(a) * r * 0.62f);
      if (i) g.line(px, py, nx, ny, kAcid, 2, 0, 0, g.w, g.h);
      px = nx; py = ny;
    }
    g.fill(cx - 22, cy - 7, 44, 14, kAcid);
    g.text(cx - 24, cy - 8, word[hitNo_ & 3], kSmall, true, kInk, 48, 1);
  }

  // An instrument drawn for the patch's type code, about 36 x 32.
  void typeIcon(Img& g, int x, int y, const std::string& code) const {
    auto L = [&](int a, int b, int c, int d, uint32_t col, int t = 2) { g.line(x + a, y + b, x + c, y + d, col, t, 0, 0, g.w, g.h); };
    auto O = [&](int cx, int cy, int r, uint32_t col) {
      for (int dy = -r; dy <= r; ++dy) { const int dx = int(std::sqrt(float(r * r - dy * dy))); g.fill(x + cx - dx, y + cy + dy, 2 * dx + 1, 1, col); }
    };
    if (code == "KY" || code == "RH") {
      g.fill(x, y + 6, 36, 24, kWhite);
      for (int i = 1; i < 6; ++i) g.fill(x + i * 6, y + 6, 1, 24, kInk);
      for (int i : { 1, 2, 4, 5 }) g.fill(x + i * 6 - 2, y + 6, 5, 14, kInk);
    } else if (code == "ST" || code == "PL" || code == "BS") {
      O(12, 22, 9, kPink); O(18, 15, 6, kPink); L(18, 15, 34, 0, kAcid, 3); L(8, 27, 34, 0, kWhite, 1); O(14, 20, 2, kInk);
    } else if (code == "BR") {
      L(0, 14, 26, 14, kAcid, 3); L(26, 14, 35, 6, kAcid); L(26, 16, 35, 26, kAcid); L(35, 6, 35, 26, kAcid, 3);
      L(8, 22, 22, 22, kAcid); L(8, 14, 8, 22, kAcid); L(22, 14, 22, 22, kAcid);
      for (int i = 0; i < 3; ++i) L(11 + i * 5, 7, 11 + i * 5, 14, kWhite);
    } else if (code == "LD") {
      L(1, 29, 34, 3, kCyan, 5); for (int i = 0; i < 4; ++i) O(9 + i * 6, 23 - i * 5, 2, kInk);
    } else if (code == "BL" || code == "PC") {
      O(18, 14, 11, kAcid); g.fill(x + 7, y + 14, 23, 11, kAcid); L(3, 26, 33, 26, kAcid, 3); O(18, 30, 3, kPink);
    } else if (code == "VX") {
      O(18, 9, 8, kCyan); L(18, 17, 18, 29, kWhite, 3); L(10, 30, 26, 30, kWhite, 3);
    } else {
      for (int i = 0; i < 36; i += 6) { L(i, 26 - (i % 12), i + 6, 6 + (i % 12), kCyan); }
    }
  }

  void banner(Img& g, int x, int y, int w, int h, const std::string& title, uint32_t col, const sample_screen_frame_t& fr) {
    const float l = level();
    const int t = int(fr.time_ms / 40 % 100000);
    g.fill(x, y, w, h, 0x0a0718);
    halftone(g, x, y, w, h, col);
    auto has = [&](const char* k) { return title.find(k) != std::string::npos; };
    const int ax = x + 52, aw = w - 58;
    if (has("PATCH")) {
      const std::string nm = patchIdx_ >= 0 ? patchName(int(std::lround(p_->get(patchIdx_)))) : std::string();
      typeIcon(g, x + 8, y + (h - 32) / 2, nm.substr(0, 2));
      scope(g, ax, y, aw, h, kCyan);
    } else if (title.rfind("ARP", 0) == 0) {
      typeIcon(g, x + 8, y + (h - 32) / 2, "KY");
      const int step = hooks_.viz ? hooks_.viz->step.load() : -1;
      for (int i = 0; i < 16; ++i) {
        const int sh = 8 + (i * 7 % 5) * 5;
        g.fill(ax + i * aw / 16, y + h - sh - 4, aw / 16 - 3, sh, i == step ? kAcid : 0x4a3a86);
        g.rect(ax + i * aw / 16, y + h - sh - 4, aw / 16 - 3, sh, 1, kInk);
      }
    } else if (has("GRAINZ")) {
      for (int i = 0; i < 70; ++i) {
        const int px = x + (i * 53 + t * (1 + i % 3)) % (w - 6);
        const int py = y + h / 2 + int(std::sin(float(i * 17 + t) * 0.11f) * (3.0f + l * float(h) * 0.45f));
        const int s = 1 + int(l * float(i % 5) * 1.4f);
        g.fill(px, std::max(y, std::min(y + h - s, py)), s, s, i % 3 == 0 ? kPink : i % 3 == 1 ? kCyan : kAcid);
      }
    } else if (has("MOD") || has("LFO") || has("GEN") || has("SLOT")) {
      for (int c = 0; c < 3; ++c) {
        int px = x, py = y + 8 + c * (h - 16) / 2;
        const uint32_t cc = c == 0 ? kCyan : c == 1 ? kPink : kAcid;
        for (int i = 6; i <= w; i += 6) {
          const int ny = y + h / 2 + int(std::sin(float(i) * 0.035f + float(c) * 2.1f) * float(h) * 0.36f);
          g.line(px, py, x + i, ny, cc, 2, x, y, w, h);
          if ((i / 6 + c * 9 - t / 2) % 24 == 0) g.fill(x + i - 3, ny - 3, 6, 6, kWhite);
          px = x + i; py = ny;
        }
      }
    } else if (has("SYSTEM") || has("OUTPUT")) {
      const float load = hooks_.viz ? hooks_.viz->load.load() : 0.0f;
      g.text(x + 8, y + 4, "DSP " + std::to_string(int(load * 100.0f)) + "%", kMedium, true, kAcid);
      g.text(x + 8, y + 24, "Voice limit " + std::to_string(hooks_.viz ? hooks_.viz->cap.load() : 8), kSmall, false, kText);
      for (int i = 0; i < 16; ++i)
        g.fill(x + 120 + i * (w - 128) / 16, y + 8, (w - 128) / 16 - 2, h - 16, float(i) / 16.0f < load ? (i > 11 ? kPink : kCyan) : 0x241b4a);
    } else if (has("FILTER")) {
      spectrum(g, x + 6, y + 3, w - 12, h - 4, 28);
    } else if (has("EFFECT") || has("DELAY") || has("REVERB") || has("CHORUS") || has("PHASER") || has("DIST")) {
      for (int k = 0; k < 6; ++k) {
        const int r = 6 + (k * 24 + t * 2) % 144;
        int px = x + w / 2 + r, py = y + h / 2;
        for (int i = 1; i <= 24; ++i) {
          const float a = float(i) * 0.2618f;
          const int nx = x + w / 2 + int(std::cos(a) * float(r)), ny = y + h / 2 + int(std::sin(a) * float(r) * 0.3f);
          g.line(px, py, nx, ny, k & 1 ? kPink : kCyan, 1, x, y, w, h);
          px = nx; py = ny;
        }
      }
      scope(g, x, y + h / 4, w, h / 2, kAcid);
    } else if (has("OSC") || has("WAVE")) {
      scope(g, x, y, w, h, col);
    } else {   // menus: a night city whose windows light with the sound
      for (int i = 0; i * 22 < w; ++i) {
        const int bh = 14 + (i * 37 % 23), bx = x + i * 22;
        g.fill(bx, y + h - bh, 19, bh, 0x1c1445);
        g.rect(bx, y + h - bh, 19, bh, 1, i & 1 ? kPink : kCyan);
        for (int j = 0; j < bh - 8; j += 6)
          for (int k = 0; k < 2; ++k)
            if (float((i * 7 + j + k * 3) % 11) / 11.0f < l * 1.6f + 0.12f) g.fill(bx + 4 + k * 7, y + h - bh + 4 + j, 4, 3, kAcid);
      }
    }
    comicBox(g, x, y, w, h);
    onomatopoeia(g, x + w - 40, y + h / 2, fr.time_ms);
  }

  // Over a module's picture: the sound itself (oscillators), its spectrum (filter), a playhead (envelopes).
  void liveOverlay(Img& g, int x, int y, int w, int h, const Node& p, const sample_screen_frame_t& fr) {
    if (p.gfx == Node::Wave) scope(g, x + w * 2 / 3, y + 2, w / 3 - 2, h / 3, kAcid);
    else if (p.gfx == Node::Filter) spectrum(g, x + 4, y + h / 3, w - 8, h * 2 / 3, 32);
    onomatopoeia(g, x + 44, y + 16, fr.time_ms);
    if (p.gfx == Node::Env && hitAt_ && fr.time_ms - hitAt_ < 1200) {
      const int px = x + int((fr.time_ms - hitAt_) * uint64_t(w - 4) / 1200);
      g.fill(px, y + 2, 2, h - 4, kAcid);
    }
  }
