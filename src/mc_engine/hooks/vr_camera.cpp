// VR fork: the head-tracked camera. The game's main viewport (the one grcViewport::Perspective is called on from
// sub_822E5E10, return address 0x822E5EB8) takes the headset's field of view, and its camera matrix
// (grcViewport::SetCameraMtx, sub_8217CE80) is turned and moved by the head's pose in the camera's own space. The
// frame then goes to the headset as a projection layer at that pose (vr::SetFramePose).

#ifndef REXGLUE_HAS_XEO3_TARGET

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <utility>

#include <rex/logging/log_category.h>
#include <rex/platform/file.h>
#include <rex/ppc/recompiled_code.h>

#include "larecomp_guest.h"
#include "mc_engine/display/ultrawide.h"
#include "mc_engine/input/map_mouse.h"
#include "mc_engine/menus/pause_menu.h"
#include "profile/larecomp_profile_store.h"
#include "settings/larecomp_settings.h"
#include "vr/vr.h"

REX_EXTERN(__imp__rex_sub_8217D460);
REX_EXTERN(__imp__rex_sub_8217CE80);
REX_EXTERN(__imp__rex_sub_8217CFD0);
REX_EXTERN(__imp__rex_sub_822AA040);
REX_EXTERN(__imp__rex_sub_8230BC38);
REX_EXTERN(__imp__rex_sub_82388540);
REX_EXTERN(__imp__rex_sub_822B1B58);
REX_EXTERN(__imp__rex_sub_822AFAB0);
REX_EXTERN(__imp__rex_sub_822B1110);
REX_EXTERN(__imp__rex_sub_822B35E8);
REX_EXTERN(__imp__rex_sub_8264C6F0);

namespace vr = mcla::vr;

namespace {

constexpr uint32_t kMainPerspectiveCaller = 0x822E5EB8;  // the render thread, the main viewport's projection
// A viewport for 3D pieces of the HUD (the Sidekick phone in the car): the game's field of view with the aspect taken
// from the main viewport, so in VR the headset's (~1, not 16:9): the phone came out 1.8x as wide, too far left and cut
// off at the HUD's edge, the mission log a sixth too large. These pieces are not squeezed with the flat UI (UiSqueezeOf), so
// they get the picture's shape and, as the main camera in a tall picture, the vertical field of view grown with it
// (Vert+; LARecomp leaves it out here): they come out as on a 16:9 monitor.
constexpr uint32_t kHudPerspectiveCaller = 0x82725F2C;
constexpr uint32_t kCameraOriginCaller = 0x82312D3C;      // the update thread, the frame's camera into its viewport
// The update thread's first setting of the frame's camera (from the camera object, sub_8233AF30). The one above is in
// the sun-shadow phase, which the SHADOWS option leaves out: without this one the camera then went unposed.
constexpr uint32_t kCameraObjectCaller = 0x8233B438;
// The render thread's setting of the frame's camera into its viewport, from the copy the update thread kept (unposed),
// before it culls and draws the frame: the city's culling saw the camera without the head's turn (looking 90 degrees
// left at the start, the building there had its walls missing; the right stick, turning the game's camera, did not).
// It gets the posed camera that frame was built with (that viewport's FramePose), so the culling matches the picture.
constexpr uint32_t kRenderCameraCaller = 0x822C08B4;

// The head pose each main viewport's frame was built with (the update thread fills one of the two viewports while
// the render thread draws the other): set at the camera's origin, used at the render thread's Perspective call.
struct FramePose {
  uint32_t viewport = 0;
  bool posed = false;
  float pose[16]{}, tangents[4]{};
  // The frame's camera as the game made it and as posed (the culling's camera: kRenderCameraCaller).
  bool has_camera = false;
  float game[16]{}, out[16]{};
};
std::mutex g_pose_mutex;
// The last 16 cameras the hook posed: the game's (in) and posed (out), under g_pose_mutex.
struct Posed {
  float in[16], out[16];
  float pose[16], tangents[4];  // the head pose and field of view it was posed with
};
Posed g_posed_history[16]{};
uint32_t g_posed_history_next = 0;
std::atomic<uint32_t> g_render_posed_frame{~0u};  // vr::FrameCount of the frame whose drawn camera was matched
// The update thread's latest posing of the frame's camera: the game's camera (rows) and the head pose it got.
bool g_update_posed = false;
float g_update_game[16], g_update_pose[16];
FramePose g_frame_poses[2];

// The cockpit camera's sway: the game slides the cockpit camera along the car as it accelerates and brakes, up to 32 cm
// in the body while driving, and a degree or two of pitch. In VR the camera is always held
// at its place in the car's body when the car last stood still (the seat). The body is the active camera's target's
// matrix at target + 272 (rows scaled; the camera moves in it as against the dashboard drawn: 0.476 -> 0.441 m while
// the GPU saw 0.994 -> 0.960); the target is at +48 of the camera object whose update (sub_822AA040) rewrites the
// director's camera (director + 0x1C0, the matrix the camera object caller sets). The chassis (*(target + 28) + 16)
// moves under the body: holding the camera to it moved the interior the other way (6% in scale).
// Other cars' camera objects look active too, the view still in the player's car (flips up to 47 times a second, cars
// 60-400 m away, seen first ~10 s into a drive; parked, it can stay on another car for minutes): the hold goes by where
// the camera is, among every camera object's car (g_camera_cars, HoldCar).
std::atomic<uint32_t> g_director{0};   // the camera director (r30 at the camera object caller)
std::atomic<uint32_t> g_car_matrix{0};  // the latest "active" camera's car's body matrix
std::atomic<uint32_t> g_camera_cars[8]{};  // the body matrices of the camera objects' cars, as updated
uint32_t g_seat_car = 0;  // the car the hold rides in (HoldCar; the update thread)

float LoadFloat(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  v = __builtin_bswap32(v);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}

void StoreFloat(uint8_t* p, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}

// Development (mcla_vr_camera_log): the distinct (function, viewport, caller) camera calls every 2 s, each with its
// rate and last camera position and forward row.
std::atomic<int> g_sequence{-400};  // development: one frame's camera calls in order (from the 400th main Perspective)

void ProbeCamera(const char* function, uint32_t viewport, uint32_t caller, uint8_t* base, uint32_t address) {
  const uint8_t* matrix = base + address;
  if (const int n = g_sequence.load(); n >= 0 && n < 80) {
    g_sequence.fetch_add(1);
    REXLOG_INFO("camera seq {} {} viewport {:08X} from {:08X} matrix {:08X} z {:.3f} {:.3f} {:.3f} stored {:.3f} {:.3f}",
                n, function, viewport, caller, address, LoadFloat(matrix + 32), LoadFloat(matrix + 36),
                LoadFloat(matrix + 40), LoadFloat(base + viewport + 64 + 32), LoadFloat(base + viewport + 64 + 40));
  }
  struct Seen {
    uint64_t calls = 0;
    uint32_t matrix = 0;
    float row[8]{};
  };
  static std::mutex mutex;
  static std::map<std::tuple<std::string, uint32_t, uint32_t>, Seen> seen;
  static auto window = std::chrono::steady_clock::now();
  std::scoped_lock lock{mutex};
  auto& entry = seen[{function, viewport, caller}];
  ++entry.calls;
  entry.matrix = address;
  for (int i = 0; i < 4; ++i) {
    entry.row[i] = LoadFloat(matrix + 32 + 4 * i);
    entry.row[4 + i] = LoadFloat(matrix + 48 + 4 * i);
  }
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - window).count();
  if (seconds >= 2.0) {
    for (const auto& [key, e] : seen) {
      REXLOG_INFO("camera {} viewport {:08X} from {:08X} matrix {:08X}: {:.1f}/s z {:.3f} {:.3f} {:.3f} pos {:.1f} {:.1f} {:.1f}",
                  std::get<0>(key), std::get<1>(key), std::get<2>(key), e.matrix, e.calls / seconds, e.row[0], e.row[1],
                  e.row[2], e.row[4], e.row[5], e.row[6]);
    }
    seen.clear();
    window = std::chrono::steady_clock::now();
  }
}

// The head's axes and position (rows, in the seat's space: x right, y up, z back) taken into the camera m's space.
void PoseCamera(const float (&pose)[16], const float (&m)[16], float (&out)[16]) {
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) {
      out[r * 4 + c] = pose[r * 4 + 0] * m[0 * 4 + c] + pose[r * 4 + 1] * m[1 * 4 + c] + pose[r * 4 + 2] * m[2 * 4 + c];
    }
    out[r * 4 + 3] = m[r * 4 + 3];
  }
  const float scale = float(larecomp::settings::mcla_vr_world_scale.Get());
  for (int c = 0; c < 3; ++c) {
    out[12 + c] = m[12 + c] + scale * (pose[12] * m[0 * 4 + c] + pose[13] * m[1 * 4 + c] + pose[14] * m[2 * 4 + c]);
  }
  out[15] = m[15];
}

// The pause menu or the full map is up: the game may move the camera itself. Guest thread.
bool MenuPanel() { return PauseMenuOpen() || MapScreenUp(); }

uint32_t LoadU32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}

// The seats of the cameras mounted on cars (VrNoteMount), by camera.
struct Mount {
  uint32_t boom = 0;
  uint64_t stamp = 0;               // the latest has the highest
  float place[3]{}, pitch = 0.f;    // in the car's body; the height of the camera's back axis
  float car[3]{};                   // where the car was then
};
std::mutex g_mount_mutex;
std::array<Mount, 16> g_mounts;
uint64_t g_mount_stamp = 0;

// The camera m against a car's body matrix: where it is, and whether that is one of the car's views.
struct CarView {
  float rows[3][3], position[3], local[3], back[3];
  bool cockpit, chase;
  bool mounted;             // the camera is one mounted on this car (within 0.6 m of its seat): mount_place, mount_pitch
  float mount_place[3], mount_pitch;
};

// The latest mounted camera of the car at `position` (3 m: its place a frame ago) with its seat near `local`.
void FindMount(CarView& view) {
  view.mounted = false;
  uint64_t latest = 0;
  std::scoped_lock lock{g_mount_mutex};
  for (const Mount& mount : g_mounts) {
    float car = 0.f, seat = 0.f;
    for (int i = 0; i < 3; ++i) {
      car += (mount.car[i] - view.position[i]) * (mount.car[i] - view.position[i]);
      seat += (mount.place[i] - view.local[i]) * (mount.place[i] - view.local[i]);
    }
    if (mount.boom && mount.stamp > latest && car < 9.f && seat < 1.21f) {  // a motorbike's camera goes 63 cm ahead of its seat braking
      latest = mount.stamp;
      view.mounted = true;
      std::memcpy(view.mount_place, mount.place, sizeof(view.mount_place));
      view.mount_pitch = mount.pitch;
    }
  }
}

bool MeasureCar(const uint8_t* base, uint32_t address, const float (&m)[16], CarView& view) {
  const uint8_t* car = base + address;
  for (int r = 0; r < 3; ++r) {
    float length = 0.f;
    for (int c = 0; c < 3; ++c) {
      view.rows[r][c] = LoadFloat(car + 16 * r + 4 * c);
      length += view.rows[r][c] * view.rows[r][c];
    }
    length = std::sqrt(length);
    if (!(length > 1e-3f)) {
      return false;
    }
    for (float& v : view.rows[r]) {
      v /= length;
    }
    view.position[r] = LoadFloat(car + 48 + 4 * r);
  }
  for (int r = 0; r < 3; ++r) {
    view.local[r] = (m[12] - view.position[0]) * view.rows[r][0] + (m[13] - view.position[1]) * view.rows[r][1] +
                    (m[14] - view.position[2]) * view.rows[r][2];
    view.back[r] = m[8] * view.rows[r][0] + m[9] * view.rows[r][1] + m[10] * view.rows[r][2];  // in the body's frame
  }
  const float* local = view.local;
  const float along = view.back[2];  // the camera's back on the car's
  FindMount(view);  // looking any way
  view.cockpit = view.mounted || (std::abs(local[0]) < 1.2f && local[1] > 0.3f && local[1] < 2.f &&
                                  std::abs(local[2]) < 1.5f && along > 0.9f);
  view.chase = std::abs(local[0]) < 3.f && local[1] > 0.f && local[1] < 6.f && local[2] > 1.5f && local[2] < 30.f &&
               along > 0.7f;
  return true;
}

// The body matrix (a guest address kept past the game's own use of it) still there to read.
bool CarReadable(uint32_t address) {
  auto* memory = larecomp::guest::AddressSpace();
  rex::kernel::BaseHeap* heap = memory ? memory->LookupHeap(address) : nullptr;
  if (!heap || memory->LookupHeap(address + 63) != heap) {
    return false;
  }
  const auto access = heap->QueryRangeAccess(address, address + 63);
  return access == rex::memory::PageAccess::kReadWrite || access == rex::memory::PageAccess::kReadOnly;
}

// The car the hold rides in, measured into view (false: none): the car it has for as long as the camera is in that car's
// views. Otherwise a camera object's car with the camera inside it at once (nothing else can be there), or with the
// camera in its chase views (a car in front could be) after about a second of updates (150).
bool HoldCar(const uint8_t* base, const float (&m)[16], bool learn, uint32_t& car, CarView& view) {
  if (car && CarReadable(car) && MeasureCar(base, car, m, view) && (view.cockpit || view.chase)) {
    static bool told_other = false;
    const uint32_t active = g_car_matrix.load(std::memory_order_relaxed);
    if (!told_other && active && active != car) {
      told_other = true;
      REXLOG_INFO("VR hold: another car's camera object ignored ({:08X}; riding in {:08X})", active, car);
    }
    return true;
  }
  uint32_t behind = 0;
  float behind_distance = 0.f;
  CarView other;
  for (const auto& entry : g_camera_cars) {
    const uint32_t address = entry.load(std::memory_order_relaxed);
    if (!address || address == car || !CarReadable(address) || !MeasureCar(base, address, m, other)) {
      continue;
    }
    if (other.cockpit) {
      REXLOG_INFO("VR hold: riding in {:08X} (was {:08X})", address, car);
      car = address;
      view = other;
      return true;
    }
    const float distance = other.local[0] * other.local[0] + other.local[1] * other.local[1] +
                           other.local[2] * other.local[2];
    if (other.chase && (!behind || distance < behind_distance)) {
      behind = address;
      behind_distance = distance;
    }
  }
  static uint32_t pending_car = 0;
  static int pending = 0;
  if (!behind) {
    return false;
  }
  if (learn) {
    pending = behind == pending_car ? pending + 1 : 1;
    pending_car = behind;
  }
  if (pending < 150 || !MeasureCar(base, behind, m, view)) {
    return false;
  }
  REXLOG_INFO("VR hold: riding in {:08X} behind it (was {:08X})", behind, car);
  car = behind;
  pending = 0;
  pending_car = 0;
  return true;
}

// Holds the game's camera (m: rows) at its seat in the car, against the game's sway as the car accelerates and brakes.
// Each view has its seat: where the camera was in the body's frame after the car stood still for half a second (learn:
// the update thread's first setting of a frame), the view told by that place (the nearest seat). Inside the car looking
// along it (cockpit, hood): its place, and its pitch with no roll (the game's heading kept: looking left or right).
// Behind it looking along it (the chase views): its distance along the car only - the game swung it 5.9-9.9 m back
// as the car accelerated and braked (users: "the camera sliding forwards and backwards as you accelerate"); its height,
// its swing aside and where it looks stay the game's. One seat for every view before: stopping in the hood view moved
// the cockpit's seat to the hood, and the chase views were not held at all.
// A camera mounted on the car has its seat from the car's own numbers (VrNoteMount) and nothing to learn.
void HoldCockpitCamera(uint8_t* base, float (&m)[16], bool learn) {
  // Once a frame, at whichever setting of the camera comes first: LARecomp leaves the camera object's out while the camera
  // rests, so a parked car was never seen to stand still for long enough (a player 2026-12-24: no seat in a whole session).
  static uint32_t learnt_frame = ~0u;
  learn = learnt_frame != vr::FrameCount();
  learnt_frame = vr::FrameCount();
  uint32_t& seat_car = g_seat_car;
  CarView view;
  const uint32_t was_car = seat_car;
  if (!HoldCar(base, m, learn, seat_car, view)) {
    return;
  }
  const auto& rows = view.rows;
  const auto& position = view.position;
  const auto& local = view.local;
  const auto& back = view.back;
  const bool cockpit = view.cockpit, chase = view.chase;
  struct Seat {
    bool valid = false;
    uint32_t car = 0, stop = 0;  // stop: the car's moves counter when it was learnt
    float place[3]{}, pitch = 0.f;
  };
  static std::array<Seat, 16> seats;  // kept by car: one the camera comes back to has its seats still
  static size_t next_seat = 0;
  static float last_position[3];
  static int still = 0;
  if (seat_car != was_car) {
    still = 0;
  }
  // The view's seat: the nearest within 0.5 m inside the car (the cockpit's sway is up to 32 cm; the hood view is 0.9 m
  // from it), 3.5 m behind it (the chase camera swung 5.8-9.4 m back about a seat at 8.2 m).
  const float reach = cockpit ? 0.5f : 3.5f;
  const auto nearest = [&]() -> Seat* {
    Seat* best = nullptr;
    float best_d = reach * reach;
    for (Seat& seat : seats) {
      const float dx = seat.place[0] - local[0], dy = seat.place[1] - local[1], dz = seat.place[2] - local[2];
      if (seat.valid && seat.car == seat_car && dx * dx + dy * dy + dz * dz < best_d) {
        best_d = dx * dx + dy * dy + dz * dz;
        best = &seat;
      }
    }
    return best;
  };
  if (learn && !view.mounted) {
    const float dx = position[0] - last_position[0], dy = position[1] - last_position[1],
                dz = position[2] - last_position[2];
    std::memcpy(last_position, position, sizeof(position));
    const float step = std::sqrt(dx * dx + dy * dy + dz * dz);
    still = step < 1e-3f ? still + 1 : 0;  // under 1 mm a frame
    // How the car came to rest. The game freezes it with the camera still swayed, up to 34 cm forward, under the pause
    // menu, the GPS map and the tutorial's pop-ups (no panel for those): still, but no stop. A seat learnt then put the
    // view there until the next real stop (a player 2026-11-06: "it jumped again. I then stopped and it jumped back to the
    // right place"). A real stop slows down first, a freeze (or a crash, or a warp) ends on a big step: a car that
    // stopped dead keeps its seats. Only a view with no seat learns then, and it goes on learning only for that rest.
    static bool gentle = false;
    static uint32_t moves = 0;
    if (step >= 1e-3f) {
      gentle = step < 0.02f;  // under 1.4 m/s at 72 Hz
      ++moves;
    }
    static float last_local[3];
    static int steady = 0;  // the camera's own settling: the descent into the seat, the sway going back
    const float sx = local[0] - last_local[0], sy = local[1] - last_local[1], sz = local[2] - last_local[2];
    steady = sx * sx + sy * sy + sz * sz < 2.5e-5f ? steady + 1 : 0;  // under 5 mm an update
    std::memcpy(last_local, local, sizeof(last_local));
    if ((cockpit || chase) && still >= 30 && steady >= 30 && !MenuPanel()) {  // a panel: the pause menu's own camera
      Seat* seat = nearest();
      if (seat && !gentle && seat->stop != moves) {
        static float told[3];  // the log says what was refused, once per 2 cm of the camera's place
        const float tx = told[0] - local[0], ty = told[1] - local[1], tz = told[2] - local[2];
        if (tx * tx + ty * ty + tz * tz > 4e-4f) {
          std::memcpy(told, local, sizeof(told));
          REXLOG_INFO("VR hold: seat kept, the car stopped dead: {:.3f} {:.3f} {:.3f}, the camera at {:.3f} {:.3f} {:.3f}",
                      seat->place[0], seat->place[1], seat->place[2], local[0], local[1], local[2]);
        }
      } else {
        if (!seat) {
          seat = &seats[next_seat];
          next_seat = (next_seat + 1) % seats.size();
          REXLOG_INFO("VR hold: new seat {:.3f} {:.3f} {:.3f}", local[0], local[1], local[2]);
        } else {
          const float tx = seat->place[0] - local[0], ty = seat->place[1] - local[1], tz = seat->place[2] - local[2];
          if (tx * tx + ty * ty + tz * tz > 1e-2f) {  // 10 cm in one go: not a stop's settling
            REXLOG_INFO("VR hold: seat moved {:.3f} {:.3f} {:.3f} -> {:.3f} {:.3f} {:.3f}", seat->place[0], seat->place[1],
                        seat->place[2], local[0], local[1], local[2]);
          }
        }
        seat->car = seat_car;
        seat->stop = moves;
        std::memcpy(seat->place, local, sizeof(local));
        seat->pitch = back[1];
        seat->valid = true;
      }
    }
  }
  if (static const bool log = std::getenv("MCLA_VR_SWAY_LOG") != nullptr; log && learn) {  // development
    static auto last_told = std::chrono::steady_clock::now();
    if (std::chrono::steady_clock::now() - last_told > std::chrono::seconds(1)) {
      last_told = std::chrono::steady_clock::now();
      REXLOG_INFO("VR view: default {} player {} menu {} still {}", LoadU32(base + 0x8288E920u + 1208),
                  LoadU32(base + 0x828CCA34u), MenuPanel(), still);
    }
  }
  const Seat* seat = cockpit || chase ? nearest() : nullptr;
  Seat mount;
  if (view.mounted) {
    std::memcpy(mount.place, view.mount_place, sizeof(mount.place));
    mount.pitch = view.mount_pitch;
    mount.valid = true;
    seat = &mount;
  }
  if (static const bool log = std::getenv("MCLA_VR_SWAY_LOG") != nullptr; log && learn) {  // development
    static auto last = std::chrono::steady_clock::now();
    if (std::chrono::steady_clock::now() - last > std::chrono::milliseconds(250)) {
      last = std::chrono::steady_clock::now();
      REXLOG_INFO("VR sway: {} car {:08X} candidate {:08X} still {} camera in body {:.3f} {:.3f} {:.3f} seat {:.3f} {:.3f} {:.3f}",
                  view.mounted ? "mounted" : cockpit ? "inside" : "chase", seat_car, g_car_matrix.load(std::memory_order_relaxed), still, local[0],
                  local[1], local[2],
                  seat ? seat->place[0] : 0.f, seat ? seat->place[1] : 0.f, seat ? seat->place[2] : 0.f);
    }
  }
  if (!seat) {
    return;
  }
  if (chase && !view.mounted) {  // its distance along the car only
    const float d = seat->place[2] - local[2];
    for (int c = 0; c < 3; ++c) {
      m[12 + c] += d * rows[2][c];
    }
    return;
  }
  const float seat_pitch = seat->pitch;
  for (int c = 0; c < 3; ++c) {
    m[12 + c] = position[c] + seat->place[0] * rows[0][c] + seat->place[1] * rows[1][c] + seat->place[2] * rows[2][c];
  }
  if (back[2] < 0.9f) {  // looking around: the game's own direction
    return;
  }
  // In the body's frame: back keeps its heading at the seat's pitch, up is the body's up made square to it.
  const float level = std::sqrt(back[0] * back[0] + back[2] * back[2]);
  if (!(level > 1e-3f)) {
    return;
  }
  const float flat = std::sqrt(std::max(0.f, 1.f - seat_pitch * seat_pitch)) / level;
  const float b[3] = {back[0] * flat, seat_pitch, back[2] * flat};
  float u[3] = {-b[1] * b[0], 1.f - b[1] * b[1], -b[1] * b[2]};  // (0, 1, 0) less its part along b
  const float u_length = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
  for (float& v : u) {
    v /= u_length;
  }
  const float x[3] = {u[1] * b[2] - u[2] * b[1], u[2] * b[0] - u[0] * b[2], u[0] * b[1] - u[1] * b[0]};  // up x back
  const float* axes[3] = {x, u, b};
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) {
      m[r * 4 + c] = axes[r][0] * rows[0][c] + axes[r][1] * rows[1][c] + axes[r][2] * rows[2][c];
    }
  }
}

}  // namespace

// The seat of a camera mounted on a car (camBoomCS, cs+668), in the car's body: the car's own numbers (camera_look.cpp
// Hook_CameraBoomLook). The game's camera at rest is there to 5 mm (0.325 1.075 0.475 against 0.320 1.071 0.479).
void VrNoteMount(uint32_t boom, const float* pos, const float* look) {
  if (!vr::Running()) {
    return;
  }
  const uint8_t* base = larecomp::guest::Membase();
  float back[3], length = 0.f;
  for (int i = 0; i < 3; ++i) {
    back[i] = pos[i] - look[i];
    length += back[i] * back[i];
  }
  if (!(length > 1e-4f)) {
    return;
  }
  std::scoped_lock lock{g_mount_mutex};
  Mount* slot = &g_mounts[0];
  for (Mount& mount : g_mounts) {
    if (mount.boom == boom) {
      slot = &mount;
      break;
    }
    if (mount.stamp < slot->stamp) {
      slot = &mount;
    }
  }
  if (slot->boom != boom || std::memcmp(slot->place, pos, sizeof(slot->place)) != 0) {
    REXLOG_INFO("VR hold: a camera mounted on a car at {:.3f} {:.3f} {:.3f}", pos[0], pos[1], pos[2]);
  }
  slot->boom = boom;
  slot->stamp = ++g_mount_stamp;
  std::memcpy(slot->place, pos, sizeof(slot->place));
  slot->pitch = back[1] / std::sqrt(length);
  for (int i = 0; i < 3; ++i) {
    slot->car[i] = LoadFloat(base + boom + 256 + 48 + 4 * i);
  }
}

// The tree impostors (DISTANT TREES): the game re-renders each one's picture, round-robin, from the direction the
// camera looks (sub_8230BC38(entry, direction, ...) builds the render camera from *r4; callers 0x8230C834 and
// 0x8230E084). That camera is the posed one in VR, so every tree's picture was redrawn from wherever the head pointed:
// the trees, and the shading on them, turned with the head (the cards' orientation had nothing to do with it). A
// direction that is the posed camera's back (or its forward) gets the game camera's instead; the sun's directions
// (sub_8230D988's, the shadow pictures) are left. MCLA_VR_IMPOSTOR_DIR=0 leaves them all; MCLA_VR_IMPOSTOR_LOG=1
// counts them every 2 s.
extern "C" REX_FUNC(rex_sub_8230BC38) {
  static const bool enabled = !(std::getenv("MCLA_VR_IMPOSTOR_DIR") && std::getenv("MCLA_VR_IMPOSTOR_DIR")[0] == '0');
  static const bool log = std::getenv("MCLA_VR_IMPOSTOR_LOG") != nullptr;
  float M[16], P[16];
  bool posed;
  {
    std::scoped_lock lock{g_pose_mutex};
    posed = g_update_posed && vr::Running();
    std::memcpy(M, g_update_game, sizeof(M));
    std::memcpy(P, g_update_pose, sizeof(P));
  }
  static uint32_t replaced = 0, left = 0;
  if (posed) {
    const uint8_t* v = base + ctx.r4.u32;
    float dir[3], posed_back[3];
    for (int i = 0; i < 3; ++i) {
      dir[i] = LoadFloat(v + 4 * i);
      posed_back[i] = P[8] * M[i] + P[9] * M[4 + i] + P[10] * M[8 + i];
    }
    float sign = 0.f;
    for (const float candidate : {1.f, -1.f}) {
      bool same = true;
      for (int i = 0; i < 3 && same; ++i) {
        same = std::abs(dir[i] - candidate * posed_back[i]) < 0.05f;
      }
      if (same) {
        sign = candidate;
      }
    }
    if (sign != 0.f && enabled) {
      static uint32_t scratch = 0;
      if (!scratch) {
        scratch = larecomp::guest::AddressSpace()->SystemHeapAlloc(16, 16);
      }
      for (int i = 0; i < 3; ++i) {
        StoreFloat(base + scratch + 4 * i, sign * M[8 + i]);
      }
      StoreFloat(base + scratch + 12, LoadFloat(v + 12));
      ctx.r4.u32 = scratch;
      ++replaced;
    } else {
      ++left;
    }
  }
  if (log) {
    static auto window = std::chrono::steady_clock::now();
    if (std::chrono::steady_clock::now() - window > std::chrono::seconds(2)) {
      REXLOG_INFO("impostor directions: {} the camera's (replaced), {} other", replaced, left);
      replaced = left = 0;
      window = std::chrono::steady_clock::now();
    }
  }
  __imp__rex_sub_8230BC38(ctx, base);
}

// The driving view (0 bumper, 1 dashboard, 2 to 4 behind the car). The game keeps it in the career's save, and a new career
// begins behind the car whatever the player drove with before. In VR it is the one last chosen in VR (vr_view, the
// dashboard at first), put where the game reads it before it reads it: the options' (kViewOption, "default camera") and
// the first player's (kPlayerView), when a career's options are applied (sub_82388540) and when a car's camera is made
// (sub_822B1B58).
constexpr uint32_t kViewOption = 0x8288E920 + 1208, kPlayerView = 0x828CCA34;

void StoreU32(uint8_t* p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}

void PutVrView(uint8_t* base, const char* when) {
  if (!vr::Running()) {
    return;
  }
  const uint32_t view = uint32_t(larecomp::settings::vr_view.Get());
  if (LoadU32(base + kViewOption) != view || LoadU32(base + kPlayerView) != view) {
    REXLOG_INFO("VR: the driving view {} (the game's option {}, the player's {}; {})", view, LoadU32(base + kViewOption),
                LoadU32(base + kPlayerView), when);
    StoreU32(base + kViewOption, view);
    StoreU32(base + kPlayerView, view);
  }
}

// The player chose a view (the camera button, or the options' page): the one the next career in VR starts with.
void KeepVrView(uint32_t view) {
  if (!vr::Running() || view > 4 || int32_t(view) == larecomp::settings::vr_view.Get()) {
    return;
  }
  larecomp::cvar::SetFlagByName("vr_view", std::to_string(view));
  if (!larecomp::profiles::EditConfig(rex::platform::GetExecutableFolder() / "larecomp.toml",
                                      {{"vr_view", std::to_string(view)}})) {
    REXLOG_WARN("VR: could not write vr_view to larecomp.toml");
  }
}

extern "C" REX_FUNC(rex_sub_82388540) {
  PutVrView(base, "a career's options");
  __imp__rex_sub_82388540(ctx, base);
}

extern "C" REX_FUNC(rex_sub_822B1B58) {
  PutVrView(base, "a car's camera made");
  __imp__rex_sub_822B1B58(ctx, base);
}

// The camera button (sub_822B35E8 driving about, sub_822B1110 elsewhere): the views set inside them are the player's, the
// others the game's own for a while.
thread_local bool t_camera_button = false;

extern "C" REX_FUNC(rex_sub_822B35E8) {
  const bool was = std::exchange(t_camera_button, true);
  __imp__rex_sub_822B35E8(ctx, base);
  t_camera_button = was;
}

extern "C" REX_FUNC(rex_sub_822B1110) {
  const bool was = std::exchange(t_camera_button, true);
  __imp__rex_sub_822B1110(ctx, base);
  t_camera_button = was;
}

extern "C" REX_FUNC(rex_sub_822AFAB0) {
  const uint32_t view = ctx.r4.u32;
  __imp__rex_sub_822AFAB0(ctx, base);
  if (t_camera_button) {
    KeepVrView(view);
  }
}

extern "C" REX_FUNC(rex_sub_8264C6F0) {  // the options' page accepted
  __imp__rex_sub_8264C6F0(ctx, base);
  KeepVrView(LoadU32(base + kViewOption));
}

// The game camera's update (r3 the camera): when it rewrites the director's camera it is the active camera, and its
// target is the car the cockpit camera rides in (HoldCockpitCamera).
extern "C" REX_FUNC(rex_sub_822AA040) {
  const uint32_t camera = ctx.r3.u32;
  uint32_t director = g_director.load(std::memory_order_relaxed);
  if (director && !CarReadable(director + 0x1C0)) {  // the title screen's, freed as a career loads
    g_director.compare_exchange_strong(director, 0);
    director = 0;
  }
  uint8_t before[64];
  if (director) {
    std::memcpy(before, base + director + 0x1C0, sizeof(before));
  }
  __imp__rex_sub_822AA040(ctx, base);
  if (const uint32_t target = LoadU32(base + camera + 48)) {  // this camera object's car, among those the hold looks at
    bool known = false;
    for (const auto& entry : g_camera_cars) {
      known = known || entry.load(std::memory_order_relaxed) == target + 272;
    }
    if (!known) {
      static std::atomic<uint32_t> next{0};
      g_camera_cars[next.fetch_add(1, std::memory_order_relaxed) % 8].store(target + 272, std::memory_order_relaxed);
    }
  }
  if (director && CarReadable(director + 0x1C0) && std::memcmp(before, base + director + 0x1C0, sizeof(before)) != 0) {
    const uint32_t target = LoadU32(base + camera + 48);
    g_car_matrix.store(target ? target + 272 : 0, std::memory_order_relaxed);
  }
}

// grcViewport::SetCameraMtx with an explicit view (development probe only).
extern "C" REX_FUNC(rex_sub_8217CFD0) {
  if (larecomp::settings::mcla_vr_camera_log.Get()) {
    ProbeCamera("CFD0", ctx.r3.u32, uint32_t(ctx.lr), base, ctx.r4.u32);
  }
  __imp__rex_sub_8217CFD0(ctx, base);
}

// grcViewport::Perspective(this, fov (vertical, degrees), aspect, near, far).
extern "C" REX_FUNC(rex_sub_8217D460) {
  if (uint32_t(ctx.lr) == kMainPerspectiveCaller && larecomp::settings::mcla_vr_camera_log.Get()) {
    if (const int n = g_sequence.load(); n < 0) {
      g_sequence.fetch_add(1);
    } else if (n < 80) {
      REXLOG_INFO("camera seq {} Perspective viewport {:08X}", n, ctx.r3.u32);
    }
  }
  if (uint32_t(ctx.lr) == kHudPerspectiveCaller && vr::Running()) {
    ctx.f1.f64 = mc::ultrawide::CameraFov(ctx.f1.f64);
    ctx.f2.f64 = mc::ultrawide::DisplayAspect();
  }
  if (uint32_t(ctx.lr) == kMainPerspectiveCaller && vr::Running()) {
    {
      const float half = float(std::tan(ctx.f1.f64 * 0.5 / 57.29577951308232));
      vr::SetGameView(half * float(ctx.f2.f64), half);
    }
    FramePose frame;
    {
      std::scoped_lock lock{g_pose_mutex};
      for (const FramePose& f : g_frame_poses) {
        if (f.viewport == ctx.r3.u32) {
          frame = f;
        }
      }
    }
    if (frame.posed) {
      static const bool game_fov = [] {  // development: MCLA_VR_GAME_FOV=1 keeps the game's field of view
        const char* v = std::getenv("MCLA_VR_GAME_FOV");
        return v && v[0] == '1';
      }();
      if (game_fov) {
        const float v = float(std::tan(ctx.f1.f64 * 0.5 / 57.29577951308232)), h = v * float(ctx.f2.f64);
        frame.tangents[0] = -h;
        frame.tangents[1] = h;
        frame.tangents[2] = v;
        frame.tangents[3] = -v;
      } else {
        ctx.f1.f64 = 2.0 * std::atan(double(frame.tangents[2])) * 57.29577951308232;
        ctx.f2.f64 = double(frame.tangents[1]) / double(frame.tangents[2]);
      }
      if (g_render_posed_frame.load(std::memory_order_relaxed) != vr::FrameCount()) {  // else its camera named it
        vr::SetFramePose(frame.pose, frame.tangents);
      }
    }
  }
  __imp__rex_sub_8217D460(ctx, base);
}

// grcViewport::SetCameraMtx(this, const Matrix44* camera): rows right, up, back (the camera looks down -z) and
// position.
// After the Back menu's pages (the GPS map) the camera stays unposed until the game's own camera is back at the car
// (within 3 m of it) and at rest there (its place against the car's moving under 1 cm an update for 0.3 s; 15 s at
// most. Unchanged in the world for 0.5 s took the 15 s in the cockpit: the camera moves with the car, a player 2026-10-31
// "it stays in a window for many seconds after going back to the cockpit"): picking a race on the map warps there and
// swoops the camera down from the map into the seat, and with the head moving during that the camera stopped part-way
// (low, beside the car) for good and the race's intro waited with the controls locked. Unposed, the swoop runs as on a
// monitor (on the fixed screen, as the map was). MCLA_VR_SETTLE=0: off. The update thread only.
// map_page: the full map is up (MapScreenUp, or the camera high over the city; kept until every panel is closed): 2D, on the screen. The pause menu (Start), a race's start screens and the cutscenes are panels too: they stay head-tracked
// (a player: only the map).
bool CameraSettling(const uint8_t* base, uint32_t camera, bool& map_page) {
  static const bool enabled = !(std::getenv("MCLA_VR_SETTLE") && std::getenv("MCLA_VR_SETTLE")[0] == '0');
  static bool map_was = false, settling = false;
  static std::chrono::steady_clock::time_point until, still_since;
  static float last_offset[3];
  const auto now = std::chrono::steady_clock::now();
  float m[16];
  for (int i = 0; i < 16; ++i) {
    m[i] = LoadFloat(base + camera + 4 * i);
  }
  bool at_car = false, high = false;
  float offset[3]{};
  if (const uint32_t car = g_seat_car ? g_seat_car : g_car_matrix.load(std::memory_order_relaxed);
      car && CarReadable(car)) {
    float d2 = 0.f;
    for (int i = 0; i < 3; ++i) {
      offset[i] = m[12 + i] - LoadFloat(base + car + 48 + 4 * i);
      d2 += offset[i] * offset[i];
    }
    at_car = d2 < 9.f;
    high = offset[1] > 300.f;  // the map's camera, over the city (the missions' page too)
  }
  static bool panel_was = false;
  const bool panel = MenuPanel() || high;
  map_page = MapScreenUp() || high || (panel && map_was);
  if (panel && !panel_was) {
    REXLOG_INFO("VR: a menu panel ({})", map_page ? "the map, on the screen" : "head-tracked");
  }
  panel_was = panel;
  if (map_page != map_was) {
    REXLOG_INFO("VR: the map's pages {}", map_page ? "open (on the screen)" : "closed");
  }
  if (enabled && map_was && !map_page) {
    REXLOG_INFO("VR: the camera unposed until it settles (after the map)");
    settling = true;
    until = now + std::chrono::seconds(15);
    still_since = now;
  }
  map_was = map_page;
  if (!settling) {
    return false;
  }
  bool same = true;
  for (int i = 0; i < 3; ++i) {
    same = same && std::abs(offset[i] - last_offset[i]) < 0.01f;
    last_offset[i] = offset[i];
  }
  if (!same || !at_car) {
    still_since = now;
  }
  if (now - still_since > std::chrono::milliseconds(300) || now > until) {
    settling = false;
    REXLOG_INFO("VR: the camera settled, posed again{}", now > until ? " (15 s, not settled)" : "");
  }
  return settling;
}

extern "C" REX_FUNC(rex_sub_8217CE80) {
  if (larecomp::settings::mcla_vr_camera_log.Get()) {
    ProbeCamera("CE80", ctx.r3.u32, uint32_t(ctx.lr), base, ctx.r4.u32);
  }
  if (uint32_t(ctx.lr) == kRenderCameraCaller && vr::Running()) {
    float out[16];
    float pose[16], tangents[4];  // what the matched camera was posed with
    bool found = false;
    {
      std::scoped_lock lock{g_pose_mutex};
      for (const FramePose& f : g_frame_poses) {
        if (f.viewport != ctx.r3.u32 || !f.posed || !f.has_camera) {
          continue;
        }
        found = true;
        for (int i = 0; i < 16 && found; ++i) {  // the axes and position (the w column can be NaN)
          found = (i & 3) == 3 || std::abs(LoadFloat(base + ctx.r4.u32 + 4 * i) - f.game[i]) <= 1e-3f;
        }
        if (found) {
          std::memcpy(out, f.out, sizeof(out));
          std::memcpy(pose, f.pose, sizeof(pose));
          std::memcpy(tangents, f.tangents, sizeof(tangents));
          break;
        }
      }
      // While the car moves, the frame's settings of its camera differ and the copy is often an earlier one than the
      // last (half the copies went unposed driving: buildings culled on and off): any recent posed camera counts.
      for (uint32_t n = 0; n < 16 && !found; ++n) {
        const Posed& p = g_posed_history[(g_posed_history_next + 15 - n) % 16];  // newest first
        found = true;
        for (int i = 0; i < 16 && found; ++i) {
          found = (i & 3) == 3 || std::abs(LoadFloat(base + ctx.r4.u32 + 4 * i) - p.in[i]) <= 1e-3f;
        }
        if (found) {
          std::memcpy(out, p.out, sizeof(out));
          std::memcpy(pose, p.pose, sizeof(pose));
          std::memcpy(tangents, p.tangents, sizeof(tangents));
        }
      }
      // Driving, the copy is an in-between camera (none of the update thread's): posed with the pose of the frame
      // the viewport holds, and noted so the game reading it back gets the game's.
      if (!found) {
        for (const FramePose& f : g_frame_poses) {
          if (f.viewport == ctx.r3.u32 && f.posed) {
            float m[16];
            for (int i = 0; i < 16; ++i) {
              m[i] = LoadFloat(base + ctx.r4.u32 + 4 * i);
            }
            PoseCamera(f.pose, m, out);
            Posed& p = g_posed_history[g_posed_history_next++ % 16];
            std::memcpy(p.in, m, sizeof(p.in));
            std::memcpy(p.out, out, sizeof(p.out));
            std::memcpy(p.pose, f.pose, sizeof(p.pose));
            std::memcpy(p.tangents, f.tangents, sizeof(p.tangents));
            std::memcpy(pose, f.pose, sizeof(pose));
            std::memcpy(tangents, f.tangents, sizeof(tangents));
            found = true;
            break;
          }
        }
      }
    }
    {  // development (mcla_vr_camera_log): render-thread cameras posed / left unposed, every 2 s
      static uint32_t hits = 0, misses = 0;
      static auto window = std::chrono::steady_clock::now();
      ++(found ? hits : misses);
      if (std::chrono::steady_clock::now() - window > std::chrono::seconds(2)) {
        if (larecomp::settings::mcla_vr_camera_log.Get()) {
          REXLOG_INFO("camera: render thread's camera posed {}, unposed {}", hits, misses);
        }
        hits = misses = 0;
        window = std::chrono::steady_clock::now();
      }
    }
    if (found) {
      static uint32_t scratch = 0;
      if (!scratch) {
        scratch = larecomp::guest::AddressSpace()->SystemHeapAlloc(64, 16);
      }
      for (int i = 0; i < 16; ++i) {
        StoreFloat(base + scratch + 4 * i, out[i]);
      }
      ctx.r4.u32 = scratch;
      // The frame about to be drawn has this camera: the pose the headset is told.
      vr::SetFramePose(pose, tangents);
      g_render_posed_frame.store(vr::FrameCount(), std::memory_order_relaxed);
    }
    __imp__rex_sub_8217CE80(ctx, base);
    return;
  }
  if ((uint32_t(ctx.lr) != kCameraOriginCaller && uint32_t(ctx.lr) != kCameraObjectCaller) || !vr::Running()) {
    __imp__rex_sub_8217CE80(ctx, base);
    return;
  }
  if (uint32_t(ctx.lr) == kCameraObjectCaller) {
    g_director.store(ctx.r30.u32, std::memory_order_relaxed);
  }
  FramePose frame{ctx.r3.u32};
  // Not under the Back menu's pages (the GPS map, the mission log): a 2D page over a view the game moves itself, shown
  // whole on the screen (posed, the page was head-locked and cut off, the map culled as the head turned).
  bool map_page = false;
  const bool settling = CameraSettling(base, ctx.r4.u32, map_page);  // every call: it watches for the descents
  frame.posed = vr::HeadPose(frame.pose, frame.tangents) && !map_page && !settling;
  if (frame.posed) {
    // A symmetric frustum covering both eyes' (Perspective has no off-centre form).
    const float h = std::max(-frame.tangents[0], frame.tangents[1]),
                v = std::max(frame.tangents[2], -frame.tangents[3]);
    frame.tangents[0] = -h;
    frame.tangents[1] = h;
    frame.tangents[2] = v;
    frame.tangents[3] = -v;
  }
  {
    std::scoped_lock lock{g_pose_mutex};
    FramePose& slot = g_frame_poses[g_frame_poses[0].viewport == ctx.r3.u32 || !g_frame_poses[0].viewport ? 0 : 1];
    slot = frame;
  }
  if (!frame.posed) {
    __imp__rex_sub_8217CE80(ctx, base);
    return;
  }
  vr::NoteCameraPose(frame.pose, frame.tangents);  // the pose in the camera now (the GPU draws with it next)
  const float* pose = frame.pose;
  static uint32_t scratch = 0;
  if (!scratch) {
    scratch = larecomp::guest::AddressSpace()->SystemHeapAlloc(64, 16);
  }
  const uint8_t* source = base + ctx.r4.u32;
  float m[16];
  for (int i = 0; i < 16; ++i) {
    m[i] = LoadFloat(source + 4 * i);
  }
  // A camera the game read back from a posed viewport (it does every frame: the director's camera, the camera object's
  // second setting) is turned from the camera it came from, not turned again. Any of the last 16 posed cameras counts:
  // the render thread's viewport holds an older frame's (kRenderCameraCaller), and one not recognised was turned twice
  // (looking up and down then moved the camera up, down and along, settling somewhere else).
  {
    std::scoped_lock lock{g_pose_mutex};
    for (const Posed& p : g_posed_history) {
      bool same = true;
      for (int i = 0; i < 16 && same; ++i) {  // the axes and position (the w column can be NaN)
        same = (i & 3) == 3 || std::abs(p.out[i] - m[i]) < 1e-3f;
      }
      if (same) {
        std::memcpy(m, p.in, sizeof(m));
        break;
      }
    }
  }
  float game[16];
  std::memcpy(game, m, sizeof(game));
  HoldCockpitCamera(base, m, uint32_t(ctx.lr) == kCameraObjectCaller);
  // The head's axes and position (rows, in the seat's space: x right, y up, z back) taken into the camera's space.
  float out[16];
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) {
      out[r * 4 + c] = pose[r * 4 + 0] * m[0 * 4 + c] + pose[r * 4 + 1] * m[1 * 4 + c] +
                       pose[r * 4 + 2] * m[2 * 4 + c];
    }
    out[r * 4 + 3] = m[r * 4 + 3];
  }
  const float scale = float(larecomp::settings::mcla_vr_world_scale.Get());
  for (int c = 0; c < 3; ++c) {
    out[12 + c] = m[12 + c] + scale * (pose[12] * m[0 * 4 + c] + pose[13] * m[1 * 4 + c] +
                                       pose[14] * m[2 * 4 + c]);
  }
  out[15] = m[15];
  {
    std::scoped_lock lock{g_pose_mutex};
    Posed& p = g_posed_history[g_posed_history_next++ % 16];
    std::memcpy(p.in, game, sizeof(p.in));
    std::memcpy(p.out, out, sizeof(p.out));
    std::memcpy(p.pose, frame.pose, sizeof(p.pose));
    std::memcpy(p.tangents, frame.tangents, sizeof(p.tangents));
    if (uint32_t(ctx.lr) == kCameraObjectCaller) {
      std::memcpy(g_update_game, game, sizeof(g_update_game));
      std::memcpy(g_update_pose, pose, sizeof(g_update_pose));
      g_update_posed = true;
    }
  }
  {
    std::scoped_lock lock{g_pose_mutex};
    for (FramePose& f : g_frame_poses) {
      if (f.viewport == ctx.r3.u32) {
        std::memcpy(f.game, game, sizeof(f.game));
        std::memcpy(f.out, out, sizeof(f.out));
        f.has_camera = true;
      }
    }
  }
  uint8_t* target = base + scratch;
  for (int i = 0; i < 16; ++i) {
    StoreFloat(target + 4 * i, out[i]);
  }
  ctx.r4.u32 = scratch;
  __imp__rex_sub_8217CE80(ctx, base);
}

#endif  // REXGLUE_HAS_XEO3_TARGET
