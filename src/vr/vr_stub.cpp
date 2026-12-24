// VR fork: a build without Vulkan has no headset.
#include "vr/vr.h"
#include "vr/vr_plume.h"

namespace mcla::vr {
bool Requested() { return false; }
bool Running() { return false; }
bool StereoRequested() { return false; }
bool EyeSize(uint32_t&, uint32_t&) { return false; }
void OverrideWindowSize(uint32_t&, uint32_t&) {}
bool HeadPose(float (&)[16], float (&)[4]) { return false; }
void SetFramePose(const float (&)[16], const float (&)[4]) {}
void SetGameView(float, float) {}
bool FrameViewOf(uint32_t, FrameView&) { return false; }
uint32_t NoteFrameEnd() { return 0; }
uint32_t FrameCount() { return 0; }
void PaceGameSwap() {}
void NoteCameraPose(const float (&)[16], const float (&)[4]) {}
void Recenter() {}
float EyeShiftOf(int) { return 0.f; }
void SubmitPicture(plume::RenderDevice*, plume::RenderCommandQueue*, plume::RenderTexture*, uint32_t, uint32_t, uint32_t,
                   uint32_t, bool, float, plume::RenderTexture*, uint32_t) {}
bool FrameHasPose(uint32_t) { return false; }
}  // namespace mcla::vr
