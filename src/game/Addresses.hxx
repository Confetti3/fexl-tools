#pragma once

// Where the trainer's addresses are in a build of EXF-Win64-Shipping.exe. They are found by
// byte signatures in the game's code, not written down per build, so a game update that leaves
// that code alone needs no new trainer. Every signature must match exactly once; when one does
// not, the build is one the trainer does not know and it stays off. tools/CheckAddresses runs
// the same search on an exe file.

#include "game/Image.hxx"

#include <cstdint>
#include <vector>

namespace fexl::game {

// Addresses in an image (pointers into it, from Image::base).
struct Addresses {
  // Battle data.
  uintptr_t playerTable = 0;       // CPlayerBase* [2]
  uintptr_t battleFrameCount = 0;  // uint64: +1 per battle frame, set anew at battle start
  uintptr_t hurtLists = 0;         // hit object list head per player, 0x40 apart
  uintptr_t shellList = 0;         // the shells' (projectiles') hit objects
  uintptr_t battleKind = 0;        // int: which battle class runs (Battle.hxx, TrainingBattle)
  uintptr_t boneMapA = 0;          // int[]: sphere bone id -> index into boneMapB
  uintptr_t boneMapB = 0;          // int[]: -> bone matrix index
  uintptr_t camera = 0;            // the battle camera
  // Battle functions.
  uintptr_t hitCheck = 0;    // once per battle tick, after the players update
  uintptr_t battleTick = 0;  // a battle's tick (this, delta time); every battle mode runs it
  // The throw (catch) test (player, x, y, range, catch type): a throw calls it on its active
  // frame, after that frame's hit check.
  uintptr_t catchTest = 0;
  uintptr_t xinputGetState = 0;  // the game's XInputGetState thunk, which every pad reader calls
  // Unreal Engine.
  uintptr_t gWorld = 0;                // UWorld*
  uintptr_t gEngine = 0;               // UEngine*
  uintptr_t lineBatchClass = 0;        // UClass* of ULineBatchComponent
  uintptr_t realloc = 0;               // FMemory::Realloc(pointer, size, alignment)
  uintptr_t markRenderStateDirty = 0;  // UActorComponent::MarkRenderStateDirty
};

// One address's search: found when its signature matched exactly once.
struct Lookup {
  const char* what;
  int matches;  // 0, 1, or 2 for "more than one"
  uintptr_t address;
};

struct AddressSearch {
  Addresses addresses;  // all zero unless Found(): a use before the check reads and hooks nothing
  std::vector<Lookup> lookups;  // one per address
  bool Found() const;
};

AddressSearch FindAddresses(const Image& image);

// The running game's search, made once on the first call (from DllMain).
const AddressSearch& GameAddressSearch();
inline const Addresses& GameAddresses() { return GameAddressSearch().addresses; }

}  // namespace fexl::game
