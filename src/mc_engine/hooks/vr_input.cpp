// VR fork: the pad as the game reads it (vr_input.h).

#ifndef REXGLUE_HAS_XEO3_TARGET

#include "vr_input.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <rex/logging/log_category.h>

#include "vr/vr.h"

namespace mcla::vr {
namespace {

constexpr uint16_t kStart = 0x0010;

uint16_t Load16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
void Store16(uint8_t* p, uint16_t v) {
  p[0] = uint8_t(v >> 8);
  p[1] = uint8_t(v);
}

// Development: MCLA_VR_TEST_PAD names a text file with "buttons(hex) lt rt lx ly rx ry"; it stands for the pad of user 0
// while it can be read, so a test drives the game without the window's focus.
void TestPad(uint8_t* s, uint64_t& result) {
  static const char* path = std::getenv("MCLA_VR_TEST_PAD");
  if (!path) return;
  static unsigned buttons = 0;
  static int v[6]{};
  static bool there = false;
  static uint32_t packet = 0x7E000000u;
  static auto next = std::chrono::steady_clock::time_point{};
  if (const auto now = std::chrono::steady_clock::now(); now >= next) {
    next = now + std::chrono::milliseconds(8);
    if (std::FILE* f = std::fopen(path, "r")) {
      unsigned b = 0;
      int r[6]{};
      if (std::fscanf(f, "%x %d %d %d %d %d %d", &b, r, r + 1, r + 2, r + 3, r + 4, r + 5) == 7) {
        buttons = b;
        std::memcpy(v, r, sizeof(v));
        there = true;
      }
      std::fclose(f);
    }
  }
  if (!there) return;
  ++packet;
  Store16(s, uint16_t(packet >> 16));
  Store16(s + 2, uint16_t(packet));
  Store16(s + 4, uint16_t(buttons));
  s[6] = uint8_t(v[0]);
  s[7] = uint8_t(v[1]);
  for (int i = 0; i < 4; ++i) Store16(s + 8 + 2 * i, uint16_t(int16_t(v[2 + i])));
  result = 0;
}

}  // namespace

void OnPadState(uint8_t* base, uint32_t user, uint32_t state, uint64_t& result) {
  if (user != 0 || state == 0) return;
  uint8_t* s = base + state;
  TestPad(s, result);  // flat too
  if (!Requested()) return;
  if (uint32_t(result) != 0) return;
  static std::atomic<bool> was_down{false};
  const bool down = (Load16(s + 4) & kStart) != 0;
  if (down && !was_down.exchange(down) && Running()) {
    Recenter();
    REXLOG_INFO("VR: Start pressed: recentring");
  } else if (!down) {
    was_down.store(false);
  }
}

}  // namespace mcla::vr

#endif  // REXGLUE_HAS_XEO3_TARGET
