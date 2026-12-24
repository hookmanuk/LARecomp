#pragma once
//
// VR fork: stereo in one pass (multiview). The images of the screen (edram.h Target::layers) and what is resolved from
// them (resolve.h Product::layers) have a layer for each eye, 0 left and 1 right; a pass into them draws both, told apart
// by SV_ViewID. Everything else (shadow maps, environment maps, luminance) stays single, drawn once for both eyes.
//
// A sampled stereo image takes two neighbouring bindless slots, the left eye's first, from a range of its own at the
// heap's end: the slot itself says that it is a pair (host passes: hlsl/host_pass_common.hlsli), and a guest shader is
// told by a bit of its texture index (shaderpack/stereo_transform.h).
//
#include <cstdint>

namespace mcla::gpu::stereo {

inline constexpr uint32_t kLayers = 2;
inline constexpr uint32_t kViewMask = 0b11;
// hlsl/host_pass_common.hlsli MCLA_FIRST_PAIR_SLOT.
inline constexpr uint32_t kFirstPairSlot = 28672;
inline constexpr uint32_t kTextureBit = 1u << 30;  // shaderpack/stereo_transform.h kStereoTextureBit
inline constexpr uint32_t kPipelineRasterBit = 1u << 9;  // PipelineKey::raster: the pipeline draws both eyes

// Set once, by Device::Open, before any part of the renderer is made.
inline bool g_on = false;
inline bool g_decided = false;
inline bool On() { return g_on; }

inline bool IsPair(uint32_t slot) { return On() && (slot & 0x3FFFFFFFu) >= kFirstPairSlot && (slot & 0x3FFFFFFFu) < 32768u; }
// A guest shader's texture index for `slot` (which may carry the gamma bit, 31).
inline uint32_t GuestTextureIndex(uint32_t slot) { return IsPair(slot) ? slot | kTextureBit : slot; }

}  // namespace mcla::gpu::stereo
