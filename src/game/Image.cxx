#include "game/Image.hxx"

#include <windows.h>
#include <psapi.h>

#include <cstring>

namespace fexl::game {

namespace {

// The T at `rva`, or null when it does not lie inside the first `size` bytes.
template <class T>
const T* At(const uint8_t* base, std::size_t size, std::size_t rva) {
  return rva <= size && sizeof(T) <= size - rva ? reinterpret_cast<const T*>(base + rva) : nullptr;
}

template <class T>
const T* At(const Image& image, std::size_t rva) {
  return At<T>(image.base, image.size, rva);
}

// The NUL-terminated name at `rva`, or null when it runs past the image.
const char* NameAt(const Image& image, std::size_t rva) {
  if (rva >= image.size) return nullptr;
  const char* name = reinterpret_cast<const char*>(image.base + rva);
  return memchr(name, 0, image.size - rva) ? name : nullptr;
}

}  // namespace

std::optional<Image> ImageAt(const uint8_t* base, std::size_t available) {
  const auto* dos = At<IMAGE_DOS_HEADER>(base, available, 0);
  if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0) return std::nullopt;
  const auto* nt = At<IMAGE_NT_HEADERS64>(base, available, std::size_t(dos->e_lfanew));
  if (!nt || nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
      nt->OptionalHeader.SizeOfImage > available)
    return std::nullopt;
  Image image{base, nt->OptionalHeader.SizeOfImage};
  const std::size_t sections = std::size_t(dos->e_lfanew) + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) +
                               nt->FileHeader.SizeOfOptionalHeader;
  for (std::size_t i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
    const auto* section = At<IMAGE_SECTION_HEADER>(image, sections + i * sizeof(IMAGE_SECTION_HEADER));
    if (!section) return std::nullopt;
    if (memcmp(section->Name, ".text\0\0\0", IMAGE_SIZEOF_SHORT_NAME) != 0) continue;
    const std::size_t begin = section->VirtualAddress, end = begin + section->Misc.VirtualSize;
    if (end <= begin || end > image.size) return std::nullopt;
    image.codeBegin = begin;
    image.codeEnd = end;
    return image;
  }
  return std::nullopt;
}

std::optional<Image> RunningExe() {
  HMODULE exe = GetModuleHandleW(nullptr);
  MODULEINFO info{};
  if (!exe || !K32GetModuleInformation(GetCurrentProcess(), exe, &info, sizeof(info))) return std::nullopt;
  return ImageAt(static_cast<const uint8_t*>(info.lpBaseOfDll), info.SizeOfImage);
}

uint32_t ImportSlot(const Image& image, const char* dll, uint16_t ordinal) {
  const auto* dos = At<IMAGE_DOS_HEADER>(image, 0);
  const auto* nt = dos ? At<IMAGE_NT_HEADERS64>(image, std::size_t(dos->e_lfanew)) : nullptr;
  if (!nt) return 0;
  const IMAGE_DATA_DIRECTORY& imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  if (imports.VirtualAddress == 0) return 0;
  for (std::size_t at = imports.VirtualAddress;; at += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
    const auto* descriptor = At<IMAGE_IMPORT_DESCRIPTOR>(image, at);
    if (!descriptor || descriptor->Name == 0) return 0;
    const char* name = NameAt(image, descriptor->Name);
    if (!name || _stricmp(name, dll) != 0) continue;
    // The lookup table names each slot's import; the address table beside it is what the loader
    // filled in, so it no longer says which function a slot is.
    for (std::size_t i = 0;; ++i) {
      const auto* entry = At<uint64_t>(image, descriptor->OriginalFirstThunk + i * sizeof(uint64_t));
      if (!entry || *entry == 0) break;
      if (IMAGE_SNAP_BY_ORDINAL64(*entry) && IMAGE_ORDINAL64(*entry) == ordinal)
        return uint32_t(descriptor->FirstThunk + i * sizeof(uint64_t));
    }
  }
}

}  // namespace fexl::game
