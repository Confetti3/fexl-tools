#include "game/Addresses.hxx"

#include <algorithm>
#include <cstring>
#include <functional>
#include <iterator>
#include <string_view>

namespace fexl::game {

namespace {

// What a signature's match gives.
enum class Take {
  Match,        // the match itself: the start of a function
  RipTarget,    // where an instruction's rip-relative operand points
  ImageOffset,  // an instruction's 32-bit operand that is an RVA (indexed from the image base)
};

// Operands are 32 bits, given by where they start in the match. Every rip-relative one here is
// the last 4 bytes of its instruction, so rip (the next instruction) is 4 bytes after it.
struct Signature {
  const char* what;
  uintptr_t Addresses::*field;
  const char* bytes;  // hex bytes, ?? for any byte
  Take take = Take::Match;
  int operand = 0;  // RipTarget, ImageOffset: the operand taken
  // When set, a match counts only where the rip-relative operand at `nameOperand` points at
  // this name (UTF-16, as Unreal keeps its class names).
  const wchar_t* name = nullptr;
  int nameOperand = 0;
};

// The battle's pre-tick bumps the frame count, then walks the two players.
constexpr const char* PreTick = "48 FF 05 ?? ?? ?? ?? 48 8D 3D ?? ?? ?? ?? BD 02 00 00 00";
// The hit check placing an attack sphere on its bone: the two bone maps, then the player's model
// (+0x308) and its skeleton (+0x18), as game/Battle reads them.
constexpr const char* SphereBone =
    "8B 8C 83 ?? ?? ?? ?? 8B 84 8B ?? ?? ?? ?? 48 8D 14 40 49 8B 81 08 03 00 00 48 C1 E2 04 48 8B 48 18";

// A UClass's StaticClass registering it: its name, package and the rest, then its size (0x6A0)
// and flags; it returns the class, kept in the variable it loads last.
constexpr const char* ClassRegistration =
    "48 8D 15 ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 49 89 43 D8 48 8D 0D ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 49 89 43 D0 48 8D "
    "05 ?? ?? ?? ?? 49 89 43 C8 48 8D 05 ?? ?? ?? ?? 49 89 43 C0 49 C7 43 B8 00 00 00 00 C7 44 24 28 00 00 00 10 C7 44 "
    "24 20 A0 06 00 00 E8 ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 83 C4 78 C3";

constexpr Signature Signatures[] = {
    {"battle frame count", &Addresses::battleFrameCount, PreTick, Take::RipTarget, 3},
    {"player table", &Addresses::playerTable, PreTick, Take::RipTarget, 10},
    {"hurt lists", &Addresses::hurtLists, "48 8D 15 ?? ?? ?? ?? 41 B8 02 00 00 00 48 8B 02", Take::RipTarget, 3},
    {"shell list", &Addresses::shellList, "48 8B 0D ?? ?? ?? ?? 48 85 C9 74 2B 90 48 8B 81 B0 00 00 00", Take::RipTarget, 3},
    // The kind read as "Training (2) or 10": (kind - 2) & ~8 == 0.
    {"battle kind", &Addresses::battleKind, "8B 05 ?? ?? ?? ?? 83 C0 FE A9 F7 FF FF FF 74 03", Take::RipTarget, 2},
    {"bone map A", &Addresses::boneMapA, SphereBone, Take::ImageOffset, 3},
    {"bone map B", &Addresses::boneMapB, SphereBone, Take::ImageOffset, 10},
    {"camera", &Addresses::camera, "48 8D 2D ?? ?? ?? ?? 33 FF 0F 29 74 24 20", Take::RipTarget, 3},
    {"hit check", &Addresses::hitCheck, "40 53 57 41 54 48 83 EC 40 0F B7 05"},
    {"battle tick", &Addresses::battleTick,
     "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 40 0F 29 74 24 30 48 8B F1 0F 29 "
     "7C 24 20 0F 28 F9 E8 ?? ?? ?? ?? 48 FF 46 18"},
    {"catch test", &Addresses::catchTest, "48 8B C4 48 89 58 10 48 89 78 18 55 48 8D 68 A9"},
    {"GWorld", &Addresses::gWorld, "48 8B 05 ?? ?? ?? ?? 48 3B C3 48 0F 44 C6", Take::RipTarget, 3},
    {"GEngine", &Addresses::gEngine, "48 8B 05 ?? ?? ?? ?? 48 8B 80 B0 00 00 00", Take::RipTarget, 3},
    // The class registering itself under its name; 0x6A0 is its size, so this matches only while
    // it keeps the size whose layout scene/LineBatcher writes.
    {"line batch class", &Addresses::lineBatchClass, ClassRegistration, Take::RipTarget, 90, L"LineBatchComponent",
     3},
    {"FMemory::Realloc", &Addresses::realloc, "4C 8B D1 48 8B 0D ?? ?? ?? ?? 48 85 C9 75 08"},
    {"MarkRenderStateDirty", &Addresses::markRenderStateDirty, "40 53 48 83 EC 20 48 8B D9 0F B6 89 A8 00 00 00"},
};

// The game imports XInputGetState by ordinal and calls it through one jmp thunk.
constexpr const char* XInputDll = "xinput1_3.dll";
constexpr uint16_t XInputGetStateOrdinal = 2;
constexpr const char* JumpThroughRip = "FF 25 ?? ?? ?? ??";  // jmp [rip + rel32]

// The table, checked as it compiles: every pattern is well formed ("XX XX ..", ?? for any
// byte) and every operand is four ?? bytes inside its pattern, so reading one never leaves
// the match.
constexpr std::size_t Length(const char* text) {
  std::size_t n = 0;
  while (text[n]) ++n;
  return n;
}

constexpr bool WellFormed(const char* bytes) {
  const auto hex = [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'); };
  const std::size_t n = Length(bytes);
  if (n % 3 != 2) return false;
  for (std::size_t i = 0; i < n; i += 3) {
    const bool wild = bytes[i] == '?' && bytes[i + 1] == '?';
    if (!wild && !(hex(bytes[i]) && hex(bytes[i + 1]))) return false;
    if (i + 2 < n && bytes[i + 2] != ' ') return false;
  }
  return true;
}

constexpr bool WildOperand(const char* bytes, int at) {
  if (at < 0 || std::size_t(at) + 4 > (Length(bytes) + 1) / 3) return false;
  for (int k = at; k < at + 4; ++k)
    if (bytes[3 * k] != '?') return false;
  return true;
}

constexpr bool Checked(const Signature& s) {
  return WellFormed(s.bytes) && (s.take == Take::Match || WildOperand(s.bytes, s.operand)) &&
         (!s.name || WildOperand(s.bytes, s.nameOperand));
}
static_assert(std::all_of(std::begin(Signatures), std::end(Signatures), Checked), "a signature does not check out");
static_assert(WellFormed(JumpThroughRip) && WildOperand(JumpThroughRip, 2), "the jump signature does not check out");

constexpr int Wild = -1;
using Pattern = std::vector<int>;

Pattern Parse(std::string_view text) {
  Pattern pattern;
  for (std::size_t i = 0; i < text.size(); i += 3) {
    const std::string_view byte = text.substr(i, 2);
    const auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'A' + 10; };
    pattern.push_back(byte == "??" ? Wild : digit(byte[0]) * 16 + digit(byte[1]));
  }
  return pattern;
}

int32_t Int32At(const Image& image, std::size_t rva) {
  int32_t value;
  memcpy(&value, image.base + rva, sizeof(value));
  return value;
}

// Calls `match(rva)` for each place in the image's code where `pattern` matches, until it
// returns false. The search runs on the pattern's longest run of fixed bytes.
template <class F>
void ForEachMatch(const Image& image, const Pattern& pattern, F match) {
  std::size_t runBegin = 0, runEnd = 0;
  for (std::size_t i = 0; i < pattern.size();) {
    std::size_t j = i;
    while (j < pattern.size() && pattern[j] != Wild) ++j;
    if (j - i > runEnd - runBegin) runBegin = i, runEnd = j;
    i = j + 1;
  }
  std::vector<uint8_t> anchor(pattern.begin() + runBegin, pattern.begin() + runEnd);
  const std::boyer_moore_horspool_searcher searcher(anchor.begin(), anchor.end());
  const uint8_t* const code = image.base + image.codeBegin;
  const uint8_t* const end = image.base + image.codeEnd;
  for (const uint8_t* at = code; (at = std::search(at, end, searcher)) != end; ++at) {
    if (at - code < std::ptrdiff_t(runBegin) || end - at < std::ptrdiff_t(pattern.size() - runBegin)) continue;
    const uint8_t* start = at - runBegin;
    bool same = true;
    for (std::size_t k = 0; k < pattern.size() && same; ++k) same = pattern[k] == Wild || pattern[k] == start[k];
    if (same && !match(std::size_t(start - image.base))) return;
  }
}

int64_t RipTarget(const Image& image, std::size_t rva, int operand) {
  return int64_t(rva) + operand + 4 + Int32At(image, rva + operand);
}

// Whether the rip-relative operand of the match at `rva` points at `name`, NUL included.
bool PointsAtName(const Image& image, std::size_t rva, int operand, const wchar_t* name) {
  const int64_t target = RipTarget(image, rva, operand);
  const std::size_t bytes = (wcslen(name) + 1) * sizeof(wchar_t);
  return target > 0 && uint64_t(target) <= image.size && bytes <= image.size - std::size_t(target) &&
         memcmp(image.base + target, name, bytes) == 0;
}

// The RVA a signature's match at `rva` gives; 0 when it lies outside the image or the match is
// not the named one.
std::size_t Taken(const Image& image, const Signature& signature, std::size_t rva) {
  if (signature.name && !PointsAtName(image, rva, signature.nameOperand, signature.name)) return 0;
  int64_t target = 0;
  switch (signature.take) {
    case Take::Match: target = int64_t(rva); break;
    case Take::RipTarget: target = RipTarget(image, rva, signature.operand); break;
    case Take::ImageOffset: target = Int32At(image, rva + signature.operand); break;
  }
  return target > 0 && target < int64_t(image.size) ? std::size_t(target) : 0;
}

Lookup Find(const Image& image, const Signature& signature) {
  Lookup lookup{signature.what, 0, 0};
  ForEachMatch(image, Parse(signature.bytes), [&](std::size_t rva) {
    const std::size_t target = Taken(image, signature, rva);
    if (target == 0) return true;
    lookup.address = uintptr_t(image.base + target);
    return ++lookup.matches < 2;
  });
  if (lookup.matches != 1) lookup.address = 0;
  return lookup;
}

Lookup FindXInputThunk(const Image& image) {
  Lookup lookup{"XInputGetState thunk", 0, 0};
  const uint32_t slot = ImportSlot(image, XInputDll, XInputGetStateOrdinal);
  if (slot == 0) return lookup;
  ForEachMatch(image, Parse(JumpThroughRip), [&](std::size_t rva) {
    if (RipTarget(image, rva, 2) != int64_t(slot)) return true;
    lookup.address = uintptr_t(image.base + rva);
    return ++lookup.matches < 2;
  });
  if (lookup.matches != 1) lookup.address = 0;
  return lookup;
}

}  // namespace

bool AddressSearch::Found() const {
  return !lookups.empty() && std::all_of(lookups.begin(), lookups.end(), [](const Lookup& l) { return l.matches == 1; });
}

AddressSearch FindAddresses(const Image& image) {
  AddressSearch search;
  for (const Signature& signature : Signatures) {
    const Lookup lookup = Find(image, signature);
    search.addresses.*signature.field = lookup.address;
    search.lookups.push_back(lookup);
  }
  const Lookup thunk = FindXInputThunk(image);
  search.addresses.xinputGetState = thunk.address;
  search.lookups.push_back(thunk);
  if (!search.Found()) search.addresses = Addresses{};
  return search;
}

const AddressSearch& GameAddressSearch() {
  static const AddressSearch search = [] {
    const std::optional<Image> exe = RunningExe();
    return exe ? FindAddresses(*exe) : AddressSearch{{}, {Lookup{"the game's executable", 0, 0}}};
  }();
  return search;
}

}  // namespace fexl::game
