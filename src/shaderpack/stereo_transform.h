#pragma once
// ===========================================================================
// VR: a translated guest shader drawn for both eyes in one pass (multiview)
// ===========================================================================
// Applied to the text of every SPIR-V compile of a stereo pack (dxc.cpp), after every other edit of
// the text, so neither the translator nor the variants' anchors know about it. In a pass with the view
// mask 0b11 each draw runs once per eye, told apart by SV_ViewID (0 left, 1 right):
//
//   - a texture index with kStereoTextureBit names the left eye's bindless slot and the right eye's is
//     the next one: what the frame rendered itself (a resolve product) has a picture for each eye;
//   - the position moves sideways in clip space by g_EyeShift (byte 604 of the shared constants, the
//     second word of reserved_v7), negative for the left eye. A sideways move of a camera adds the same
//     amount to clip x at every depth, so one number per draw is the whole stereo offset; the host leaves
//     it 0 for what has none (the sky's distance is handled by w, full-screen passes and shadow maps by 0).
//
// The offset goes into the world-view-projection's translation row (c11, row vectors) where the shader reads it: some
// shaders make a screen-space lookup from the clip position (the sun shadows' mask), which must move with the picture.
// The epilogue adds what the matrix did not get. A position with w 1 is on the screen, not in the world: a full-screen
// pass drawn with a camera's matrix left over in the constants, which the host cannot tell. It stays put.
//
// An unknown text is refused (false), never compiled flat: an eye would miss that draw's offset.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace larecomp::shaderpack {

// Changing the text this file writes: raise it, so that the packs are built again (stamp).
inline constexpr uint32_t kStereoTransformVersion = 3;
// Bit 31 is TFETCH_GAMMA_BIT.
inline constexpr uint32_t kStereoTextureBit = 1u << 30;
inline constexpr uint32_t kEyeShiftOffset = 604;

namespace stereo_detail {
inline bool ReplaceOnce(std::string& text, std::string_view from, std::string_view to) {
  const size_t at = text.find(from);
  if (at == std::string::npos || text.find(from, at + from.size()) != std::string::npos) return false;
  text.replace(at, from.size(), to);
  return true;
}
}  // namespace stereo_detail

inline bool TransformStereo(std::string& hlsl, bool vertex) {
  using stereo_detail::ReplaceOnce;
  if (hlsl.find("SV_ViewID") != std::string::npos) return false;
  // NonUniformResourceIndex: the two eyes' pixels may share a wave.
  if (!ReplaceOnce(hlsl, "#define TFETCH_INDEX(i) ((i) & 0x7FFFFFFFu)",
                   "static uint g_ViewId = 0;\n"
                   "#define TFETCH_INDEX(i) NonUniformResourceIndex(((i) & 0x3FFFFFFFu) + (((i) >> 30) & 1u) * g_ViewId)\n"
                   "#define g_EyeShift vk::RawBufferLoad<float>(g_PushConstants.SharedConstants + 604)\n"
                   "static float g_ViewShift = 0.0;\n"
                   "static float g_RowShift = 0.0;\n"
                   "float4 EyeRow(float4 row, uint index) {\n"
                   "\tif (index == 3u) { row.x += g_ViewShift; g_RowShift = g_ViewShift; }\n"
                   "\treturn row;\n"
                   "}")) {
    return false;
  }
  if (vertex) {
    // The parameter of several registers that starts at c8.
    constexpr std::string_view kRow = "(INDEX) select(uint(8 + (INDEX)) < 256u, ";
    if (const size_t at = hlsl.find(kRow); at != std::string::npos) {
      const size_t from = at + std::string_view("(INDEX) ").size();
      const size_t end = hlsl.find('\n', from);
      if (end == std::string::npos) return false;
      const std::string load = hlsl.substr(from, end - from);
      hlsl.replace(from, end - from, "EyeRow(" + load + ", uint(INDEX))");
    }
  }
  // The start of a line: the helpers a variant pastes above it name `void main(` in a comment.
  size_t main_at = hlsl.rfind("\nvoid main(");
  if (main_at == std::string::npos) return false;
  ++main_at;
  std::string body = hlsl.substr(main_at);
  hlsl.resize(main_at);
  if (vertex) {
    if (!ReplaceOnce(body, "\tin uint iVertexId : SV_VertexID,\n",
                     "\tin uint iVertexId : SV_VertexID,\n\tin uint iViewId : SV_ViewID,\n")) {
      return false;
    }
    // The epilogue is written at every exit of the shader.
    constexpr std::string_view kEpilogue = "oPos.xyz = oPos.xyz * g_PosScale.xyz + g_PosOffset.xyz * oPos.w;";
    constexpr std::string_view kShift = 
        " oPos.x += (abs(oPos.w - 1.0) > 1.0 / 1024.0 ? g_ViewShift : 0.0) - g_RowShift * g_PosScale.x;";
    size_t exits = 0;
    for (size_t at = body.find(kEpilogue); at != std::string::npos; at = body.find(kEpilogue, at)) {
      at += kEpilogue.size();
      body.insert(at, kShift);
      ++exits;
    }
    if (exits == 0) return false;
  } else {
    // SV_Position is the first parameter of every pixel shader.
    if (!ReplaceOnce(body, "\tin float4 iPos : SV_Position,\n",
                     "\tin float4 iPos : SV_Position,\n\tin uint iViewId : SV_ViewID,\n")) {
      return false;
    }
  }
  const size_t open = body.find(")\n{\n");
  if (open == std::string::npos) return false;
  body.insert(open + 4, vertex ? "\tg_ViewId = iViewId;\n\tg_ViewShift = iViewId != 0 ? g_EyeShift : -g_EyeShift;\n"
                              : "\tg_ViewId = iViewId;\n");
  hlsl += body;
  return true;
}

}  // namespace larecomp::shaderpack
