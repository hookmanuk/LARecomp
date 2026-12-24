#pragma once
//
// VR fork: the renderer's (plume's) side of the headset: its Vulkan device made as the OpenXR runtime needs it, and each
// finished picture sent. Render thread, except where said.
//
#include <cstdint>

#include <plume_render_interface.h>

namespace mcla::vr {

// Before plume's Vulkan interface is made: the runtime's instance and device extensions, and a queue kept for it.
void BeforeInterface();
// After the device: the headset's session on it.
void AfterDevice(plume::RenderInterface* render_interface, plume::RenderDevice* device);
// The renderer's device goes: the headset's thread and session end first.
void BeforeDeviceShutdown();

// The eye's (0 left, 1 right) clip-space shift of perspective geometry: x += it.
float EyeShiftOf(int eye);

// After the frame's own submission on `queue`: `picture` (`layers`: 2, an eye each, or 1 for both), in the layout
// COPY_SOURCE, to the headset at the pose NoteFrameEnd kept under `pose_serial`. `scene`: it holds a 3D view.
// `flat_aspect`: height over width of a picture shown on the flat screen (menus, loading).
// `hud` (may be null): the UI drawn over nothing, premultiplied, as large as the picture, in the layout SHADER_READ: a
// panel in front of the seat. Its first `hud_gap` columns and rows hold nothing.
void SubmitPicture(plume::RenderDevice* device, plume::RenderCommandQueue* queue, plume::RenderTexture* picture,
                   uint32_t width, uint32_t height, uint32_t layers, uint32_t pose_serial, bool scene, float flat_aspect,
                   plume::RenderTexture* hud = nullptr, uint32_t hud_gap = 0);
// The frame that ended under this serial was drawn with the head's pose.
bool FrameHasPose(uint32_t pose_serial);

}  // namespace mcla::vr
