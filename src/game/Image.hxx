#pragma once

// A Windows executable laid out as the loader maps it: each section at its RVA from `base`. The
// running game is one (RunningExe); tools/CheckAddresses lays an exe file out the same way, so
// the trainer's address search can be checked against any build on disk.

#include <cstddef>
#include <cstdint>
#include <optional>

namespace fexl::game {

struct Image {
  const uint8_t* base = nullptr;
  std::size_t size = 0;                    // SizeOfImage
  std::size_t codeBegin = 0, codeEnd = 0;  // the .text section, as RVAs
};

// The image at `base`, read from its own headers; nullopt when they are not a 64-bit PE's with a
// .text section inside `available` bytes.
std::optional<Image> ImageAt(const uint8_t* base, std::size_t available);

// The executable of this process.
std::optional<Image> RunningExe();

// The RVA of the import address slot through which `image` calls `dll`'s export `ordinal`
// (the dll name compared without case); 0 when it imports no such function by ordinal.
uint32_t ImportSlot(const Image& image, const char* dll, uint16_t ordinal);

}  // namespace fexl::game
