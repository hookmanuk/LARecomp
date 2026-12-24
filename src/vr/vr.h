#pragma once
//
// VR fork: what the game's hooks and the renderer ask of the headset (OpenXR, vr_openxr.h). No Vulkan or OpenXR types here:
// any file can include it. Every function is safe to call with VR off.
//
#include <cstdint>

namespace mcla::vr {

// VR is asked for: the setting larecomp.vr (or MCLA_VR=1). Decided at the first call, before the graphics device is made.
bool Requested();
// The headset's session runs on the renderer's device. False until then, and always without a headset.
bool Running();
// Both eyes are drawn (multiview). False with MCLA_VR_MONO=1.
bool StereoRequested();

// The size of one eye's picture the headset asks for. False when VR does not run.
bool EyeSize(uint32_t& width, uint32_t& height);
// The window the game's picture is measured against: the eye's shape and pixels in VR; otherwise untouched.
void OverrideWindowSize(uint32_t& width, uint32_t& height);

// The head pose for the game's next frame: rows of the head's x, y, z axes and its position in the seat's space (row
// vectors), and the eyes' field of view (tangents left, right, up, down). False before the first tracked frame.
bool HeadPose(float (&pose)[16], float (&tangents)[4]);
// The game's update thread: the pose it just put in its camera (when it was taken is measured from here).
void NoteCameraPose(const float (&pose)[16], const float (&tangents)[4]);
// The guest's render thread: the pose and field of view the frame being drawn has in its camera.
void SetFramePose(const float (&pose)[16], const float (&tangents)[4]);
// The guest's render thread: the main view's field of view as the game asked for it (tangents of half of it), before the
// headset's replaced it.
void SetGameView(float half_width, float half_height);
// What a frame's main camera was drawn with. `serial` as NoteFrameEnd gives it, also of the frame still being drawn.
struct FrameView {
  float pose[16];           // as HeadPose
  float tangents[4];
  float game_tangents[2];   // SetGameView
};
bool FrameViewOf(uint32_t serial, FrameView& view);
// The same thread, at the frame's swap: the frame's pose kept under a serial that travels with its present record (0: VR
// is off). A frame without SetFramePose since the last swap has none: it is shown on the flat screen.
uint32_t NoteFrameEnd();
// The frames ended so far (the serial NoteFrameEnd gave last).
uint32_t FrameCount();
// The same thread, after the swap is handed over: one game frame for each headset frame.
void PaceGameSwap();

// The head's current position and heading become the seat's (F8).
void Recenter();

}  // namespace mcla::vr
