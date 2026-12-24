#pragma once
//
// VR fork: which rows of the pause menu do nothing in the headset, or would break its picture: they are greyed and hold
// the value VR runs with. Everything not named here works as on a monitor.
//
#include <string_view>

namespace mcla::vr {

// Rows of the graphics presets (gpu/gfx_preset.h) that work with both eyes: the player's own value, live. Every other
// preset row is an effect made from one eye's picture.
inline constexpr std::string_view kPresetRowsInVr[] = {
    "mcla_gpu_anisotropy",  "perf_no_shadows",  "mcla_gpu_shadow_resolution", "disable_imposter_shadows",
    "traffic_unspawn_dist", "ped_density_scale", "parked_car_scale",          "global_max_draw_distance",
    "lod_traffic_scale",    "lod_city_scale",
};

// By setting: the window's (its mode, size, shape, rate), what makes one eye's picture (upscalers, frame generation, the
// post anti-aliasing), HDR, and the fields of view, which are the headset's.
inline constexpr std::string_view kSettingsOffInVr[] = {
    "fullscreen", "fullscreen_exclusive", "resolution", "fullscreen_resolution", "aspect_ratio", "fps_limit", "hud_width",
    "fov_1p_scale", "fov_3p_scale", "mcla_gpu_preset", "mcla_gpu_vsync", "mcla_gpu_aa", "mcla_gpu_low_latency",
    "mcla_gpu_tone_mapper", "mcla_gpu_hdr", "mcla_gpu_hdr_paper_white_nits", "mcla_gpu_hdr_peak_nits",
    "mcla_gpu_hdr_highlights", "mcla_gpu_hdr_test_pattern", "mcla_gpu_upscaler", "mcla_gpu_fsr", "mcla_gpu_fsr_preset",
    "mcla_gpu_resolution_scale", "mcla_gpu_vendor_denoiser", "mcla_gpu_frame_generation",
    "mcla_gpu_frame_generation_multiplier", "mcla_gpu_frame_generation_fps_limit",
    "rearview", "rearview_position", "rearview_frame", "rearview_cars",  // the HUD's mirror comes out in the left eye only
};

// By row: those with no setting of their own (a mode that follows another row). Not a row that opens a page: the game's list
// does not grey one, it would look alive and do nothing.
inline constexpr std::string_view kRowsOffInVr[] = {"PM_RxGpuUpscMode", "PM_RxGpuUpscSharp"};

template <size_t N>
constexpr bool Named(const std::string_view (&list)[N], std::string_view name) {
  for (const std::string_view one : list) {
    if (one == name) return true;
  }
  return false;
}

// `preset_row`: a graphics preset covers the setting (gfx_preset::IsCovered).
constexpr bool RowWorksInVr(std::string_view key, std::string_view setting, bool preset_row) {
  if (Named(kRowsOffInVr, key)) return false;
  if (setting.empty()) return true;
  return !Named(kSettingsOffInVr, setting) && (!preset_row || Named(kPresetRowsInVr, setting));
}

static_assert(RowWorksInVr("PM_RxLodCity", "lod_city_scale", true));
static_assert(!RowWorksInVr("PM_RxGpuSsr", "mcla_gpu_ssr", true));
// The car's mirrors read a rear view that turns with the head: not what is behind the car.
static_assert(!RowWorksInVr("PM_RxGpuSideMirrors", "mcla_gpu_side_mirrors", true));
static_assert(!RowWorksInVr("PM_RxVsync", "mcla_gpu_vsync", false));
static_assert(RowWorksInVr("PM_RxMsaa", "mcla_gpu_msaa", false));

}  // namespace mcla::vr
