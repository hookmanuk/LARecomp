#include "frame_layers.h"
#include "stereo.h"

namespace mcla::gpu {

bool FrameLayers::EnsureImages() {
  constexpr auto format = plume::RenderFormat::R8G8B8A8_UNORM;
  if (underlay_.texture && (underlay_.width != host_width_ || underlay_.height != host_height_)) {
    // The images are made again: the layers that named them go.
    presented_ = Frame{};
    captured_ = Frame{};
#if !defined(LARECOMP_FRAME_LAYERS_TEST)
    edram_->RetireFramebuffersWithExtra(underlay_.texture.get());  // VR fork: SceneFramebuffer's
#endif
  }
  const auto ensure = [&](HostImage& image, const char* name) {
#if !defined(LARECOMP_FRAME_LAYERS_TEST)
    if (stereo::On()) return passes_->EnsureStereoImage(image, host_width_, host_height_, format, name);  // VR fork
#endif
    return passes_->EnsureImage(image, host_width_, host_height_, format, name);
  };
  if (!ensure(underlay_, "frame layers underlay") || !ensure(ui_, "frame layers ui")) {
    edram_->RecordOutputFailure(output_fallback::Kind::kUi);
    // Both or neither: a frame needs the two.
    passes_->ReleaseImage(underlay_);
    passes_->ReleaseImage(ui_);
    return false;
  }
  return true;
}

}  // namespace mcla::gpu
