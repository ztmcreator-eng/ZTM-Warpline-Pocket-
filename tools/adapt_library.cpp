// adapt_library.cpp - rewrites every .vital under <Content>/Patches that exceeds Warpline Pocket's CPU budget with
// its lighter version (same name, same type, same genre) and rewrites <Content>/Cpu.txt. Run on a copy of Content.
//   c++ -std=c++17 -O1 -Isrc -Ivital/third_party tools/adapt_library.cpp -o adapt && ./adapt <Content folder>
// Part of Warpline. GPLv3 (see LICENSE).
#include "PatchAdapter.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
namespace fs = std::filesystem;
int main(int argc, char** argv) {
  if (argc != 2) { std::fprintf(stderr, "usage: adapt <Content folder>\n"); return 1; }
  int total = 0, changed = 0, failed = 0, still = 0;
  std::map<std::string, char> rating;
  for (auto& e : fs::recursive_directory_iterator(fs::path(argv[1]) / "Patches")) {
    if (e.path().extension() != ".vital") continue;
    ++total;
    try {
      std::ifstream in(e.path(), std::ios::binary);
      warp::json data = warp::json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
      in.close();
      warp::json& s = data.at("settings");
      const auto notes = warp::adapt(s);
      if (!notes.empty()) { ++changed; std::ofstream(e.path(), std::ios::binary) << data.dump(); }
      const double c = warp::estimate(s);
      if (c > warp::kBudget) ++still;
      rating[e.path().filename().string()] = c <= 3.0 ? 'L' : c <= warp::kBudget ? 'M' : 'H';
    } catch (const std::exception&) { ++failed; }
  }
  std::ofstream cpu(fs::path(argv[1]) / "Cpu.txt");
  cpu << "# Warpline Pocket ratings (tools/adapt_library.cpp)\n";
  for (auto& r : rating) cpu << r.first << '|' << r.second << '\n';
  std::printf("adapt_library: %d patches, %d lightened, %d still over budget, %d unreadable\n", total, changed, still, failed);
  return failed ? 1 : 0;
}
