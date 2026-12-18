// Checks the trainer's address search against a game build on disk: lays each exe out the way the
// Windows loader would, runs fexl::game::FindAddresses, and prints every address it found.
// Build: ./build.sh (build/check-addresses.exe). Run: check-addresses <exe> [<exe>...].

#include "game/Addresses.hxx"
#include "game/Image.hxx"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace {

struct Layout {
  std::vector<uint8_t> mapped;  // the image, laid out like the loader's
  uint32_t timeStamp = 0;       // FileHeader.TimeDateStamp
};

// True when `count` bytes at `offset` lie inside a buffer of `size` bytes.
bool Fits(std::size_t offset, std::size_t count, std::size_t size) {
  return offset <= size && count <= size - offset;
}

// Prints `<path>: <what>`; the file failed.
bool Fail(const std::string& path, const char* what) {
  std::printf("%s: %s\n", path.c_str(), what);
  return false;
}

std::optional<std::vector<uint8_t>> ReadFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::nullopt;
  return std::vector<uint8_t>{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// The file laid out as the Windows loader maps it, or null when it is not a 64-bit PE.
std::optional<Layout> LayOut(const std::vector<uint8_t>& file) {
  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(file.data());
  if (file.size() < sizeof(IMAGE_DOS_HEADER) || dos->e_magic != IMAGE_DOS_SIGNATURE ||
      dos->e_lfanew < 0) return std::nullopt;
  const std::size_t ntOffset = std::size_t(dos->e_lfanew);
  if (!Fits(ntOffset, sizeof(IMAGE_NT_HEADERS64), file.size())) return std::nullopt;
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(file.data() + ntOffset);
  if (nt->Signature != IMAGE_NT_SIGNATURE ||
      nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC)
    return std::nullopt;
  const auto& opt = nt->OptionalHeader;
  const std::size_t sections = nt->FileHeader.NumberOfSections;
  const std::size_t sectionOffset = ntOffset + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) +
                                    nt->FileHeader.SizeOfOptionalHeader;
  if (opt.SizeOfImage == 0 || opt.SizeOfHeaders > opt.SizeOfImage ||
      !Fits(0, opt.SizeOfHeaders, file.size()) ||
      !Fits(sectionOffset, sections * sizeof(IMAGE_SECTION_HEADER), file.size()))
    return std::nullopt;
  Layout layout;
  layout.timeStamp = nt->FileHeader.TimeDateStamp;
  layout.mapped.assign(opt.SizeOfImage, 0);
  std::copy(file.begin(), file.begin() + opt.SizeOfHeaders, layout.mapped.begin());
  const auto* section = reinterpret_cast<const IMAGE_SECTION_HEADER*>(file.data() + sectionOffset);
  for (std::size_t i = 0; i < sections; ++i, ++section) {
    const std::size_t copy = std::min<std::size_t>(section->SizeOfRawData, section->Misc.VirtualSize);
    if (!Fits(section->PointerToRawData, copy, file.size()) ||
        !Fits(section->VirtualAddress, copy, layout.mapped.size()))
      return std::nullopt;
    std::copy(file.begin() + section->PointerToRawData,
              file.begin() + section->PointerToRawData + copy,
              layout.mapped.begin() + section->VirtualAddress);
  }
  return layout;
}

// One exe: its search result printed, true when every address was found.
bool CheckOne(const std::string& path) {
  const auto file = ReadFile(path);
  if (!file) return Fail(path, "cannot read");
  const auto layout = LayOut(*file);
  if (!layout) return Fail(path, "not a 64-bit Windows executable");
  const auto image = fexl::game::ImageAt(layout->mapped.data(), layout->mapped.size());
  if (!image) return Fail(path, "no .text section");
  const auto begin = std::chrono::steady_clock::now();
  const auto search = fexl::game::FindAddresses(*image);
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - begin).count();
  std::printf("%s  PE timestamp %08X  (%lld ms)\n", path.c_str(), layout->timeStamp,
              static_cast<long long>(ms));
  const auto base = reinterpret_cast<uintptr_t>(layout->mapped.data());
  for (const auto& lookup : search.lookups) {
    char text[24];
    if (lookup.matches == 1)
      std::snprintf(text, sizeof text, "0x%07llX",
                    static_cast<unsigned long long>(lookup.address - base));
    else if (lookup.matches == 0)
      std::snprintf(text, sizeof text, "NOT FOUND");
    else
      std::snprintf(text, sizeof text, "MORE THAN ONE MATCH");
    std::printf("  %-22s %s\n", lookup.what, text);
  }
  std::printf(search.Found() ? "  all found\n" : "  NOT ALL FOUND\n");
  return search.Found();
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: check-addresses <exe> [<exe>...]\n");
    return 2;
  }
  bool allFound = true;
  for (int i = 1; i < argc; ++i) allFound &= CheckOne(argv[i]);
  return allFound ? 0 : 1;
}