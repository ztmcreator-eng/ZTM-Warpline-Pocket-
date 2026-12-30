// VitalBanks.h - unpacks Vital libraries (.vitalbank, .vitallib, .zip) found in <drive>/Warpline/Patches: every .vital
// inside goes to Patches/Banks/<library name>/, once. Part of Warpline. GPLv3 (see LICENSE).
#pragma once
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG       // only its zlib inflate is used
#define STBI_NO_STDIO
#include "stb_image.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace warp {
namespace fs = std::filesystem;

// Returns how many patches it wrote. Reads the zip's central directory; entry paths are never trusted.
inline int unpackBank(const fs::path& zip, const fs::path& dest) {
  std::ifstream in(zip, std::ios::binary);
  if (!in) return 0;
  in.seekg(0, std::ios::end);
  const int64_t size = in.tellg();
  auto read = [&](int64_t at, size_t n) {
    std::vector<uint8_t> b(n);
    in.clear(); in.seekg(at);
    if (at < 0 || !in.read(reinterpret_cast<char*>(b.data()), std::streamsize(n))) b.clear();
    return b;
  };
  auto u16 = [](const uint8_t* p) { return uint32_t(p[0] | p[1] << 8); };
  auto u32 = [&](const uint8_t* p) { return u16(p) | u16(p + 2) << 16; };
  const size_t tail = size_t(std::min<int64_t>(size, 66000));
  const auto end = read(size - int64_t(tail), tail);
  int64_t e = -1;
  for (int64_t i = int64_t(end.size()) - 22; i >= 0; --i)
    if (u32(&end[size_t(i)]) == 0x06054b50) { e = i; break; }
  if (e < 0) return 0;
  const uint32_t count = u16(&end[size_t(e) + 10]);
  int64_t at = u32(&end[size_t(e) + 16]);
  int written = 0;
  for (uint32_t k = 0; k < count; ++k) {
    const auto c = read(at, 46);
    if (c.empty() || u32(c.data()) != 0x02014b50) break;
    const uint32_t method = u16(&c[10]), csize = u32(&c[20]), usize = u32(&c[24]), nlen = u16(&c[28]);
    const uint32_t local = u32(&c[42]);
    const auto nm = read(at + 46, nlen);
    at += 46 + nlen + u16(&c[30]) + u16(&c[32]);
    const std::string name = fs::path(std::string(nm.begin(), nm.end())).filename().string();
    if (name.size() < 7 || name.compare(name.size() - 6, 6, ".vital") || name[0] == '.' || usize > 32u << 20 || csize > 32u << 20)
      continue;
    const auto h = read(local, 30);
    if (h.empty()) continue;
    const auto data = read(int64_t(local) + 30 + u16(&h[26]) + u16(&h[28]), csize);
    if (data.empty()) continue;
    std::vector<char> out(usize);
    if (method == 0 && csize == usize) out.assign(data.begin(), data.end());
    else if (method != 8 || stbi_zlib_decode_noheader_buffer(out.data(), int(usize), reinterpret_cast<const char*>(data.data()), int(csize)) != int(usize))
      continue;
    std::error_code ec;
    fs::create_directories(dest, ec);
    std::ofstream(dest / name, std::ios::binary).write(out.data(), std::streamsize(out.size()));
    ++written;
  }
  return written;
}

inline void unpackBanks(const fs::path& patches) {
  std::error_code ec;
  std::vector<fs::path> found;
  for (fs::directory_iterator it(patches, ec), end; it != end && !ec; it.increment(ec)) {
    std::string x = it->path().extension().string();
    std::transform(x.begin(), x.end(), x.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
    if (x == ".vitalbank" || x == ".vitallib" || x == ".zip") found.push_back(it->path());
  }
  for (const fs::path& z : found) {
    const fs::path dest = patches / "Banks" / z.stem();
    if (!fs::exists(dest, ec)) unpackBank(z, dest);
  }
}
}  // namespace warp
