#pragma once
//
// VR fork: the pad as the game reads it. A press of Start puts the seat where the head is (vr::Recenter).
//
#include <cstdint>

namespace mcla::vr {

// The state the game is about to read for `user` (X_INPUT_STATE at guest address `state`), after everything else has
// written it. `result` is XamInputGetState's answer (0: connected).
void OnPadState(uint8_t* base, uint32_t user, uint32_t state, uint64_t& result);

// Constructed first in the XamInputGetState wrapper: runs last.
struct PadStateScope {
  uint8_t* base;
  uint32_t user, state;
  uint64_t& result;
  ~PadStateScope() { OnPadState(base, user, state, result); }
};

}  // namespace mcla::vr
