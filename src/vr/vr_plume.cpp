// VR fork: plume's frames to the headset (vr_openxr.h). The OpenXR session runs on plume's own Vulkan device, made with
// the runtime's extensions and with one native graphics queue kept for the headset (plume::VulkanVrHooks). Each finished
// picture is copied into a "screen" of the headset layer by a command buffer of ours on plume's queue, after the frame's
// own submission (so in order), which signals the layer's timeline semaphore; the layer's thread shows it at the pose the
// frame was drawn with. Modelled on the Burnout Revenge port's plume_vr.cpp.

#include "vr/vr_plume.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#include <plume_vulkan.h>

#include "settings/larecomp_settings.h"
#include "vr/vr.h"
#include "vr/vr_openxr.h"
#include <rex/logging/log_category.h>

namespace mcla::vr {
namespace {

struct FramePose {
  bool posed = false;
  float pose[16]{}, tangents[4]{};
  uint32_t serial = 0;
  std::chrono::steady_clock::time_point taken{};
};

std::mutex g_mutex;
FramePose g_building;                   // the guest's render thread: the frame being drawn
std::array<FramePose, 32> g_finished;   // by serial
uint32_t g_serial = 0;

struct Submission {
  VkCommandPool pool = VK_NULL_HANDLE;
  std::array<VkCommandBuffer, 4> commands{};
  std::array<VkFence, 4> fences{};
  uint32_t next = 0;
} g_submission;

std::atomic<bool> g_running{false};

}  // namespace

bool Requested() {
  static const bool requested = [] {
    const char* v = std::getenv("MCLA_VR");
    return v ? v[0] == '1' : larecomp::settings::vr.Get();
  }();
  return requested;
}

bool Running() { return g_running.load(std::memory_order_acquire); }

bool StereoRequested() { return Requested() && Stereo(); }

void OverrideWindowSize(uint32_t& width, uint32_t& height) {
  uint32_t w = 0, h = 0;
  if (Running() && EyeSize(w, h)) {
    width = w;
    height = h;
  }
}

void BeforeInterface() {
  if (!Requested()) {
    return;
  }
  plume::VulkanVrHooks& hooks = plume::vulkanVrHooks();
  hooks = {};
  // The OpenXR instance is made here (the first call). Without a runtime or a headset the list is empty.
  for (const char* extension : InstanceExtensions()) {
    hooks.instanceExtensions.emplace_back(extension);
  }
  if (!Active()) {
    REXLOG_WARN("VR: no OpenXR runtime or headset answered: the game runs on the monitor");
    return;
  }
  hooks.deviceExtensions = [](VkInstance instance, VkPhysicalDevice physical_device) {
    std::vector<std::string> names;
    for (const char* extension : DeviceExtensions(vkGetInstanceProcAddr, instance, physical_device)) {
      names.emplace_back(extension);
    }
    return names;
  };
  hooks.features = true;
  hooks.reserveDirectQueue = true;
}

void AfterDevice(plume::RenderInterface* render_interface, plume::RenderDevice* device) {
  if (Running() || !Requested() || !Active() || !render_interface || !device) {
    return;
  }
  auto* vk_interface = static_cast<plume::VulkanInterface*>(render_interface);
  auto* vk_device = static_cast<plume::VulkanDevice*>(device);
  const uint32_t family = vk_device->queueFamilyIndices[0];  // DIRECT
  const plume::VulkanQueueFamily& queues = vk_device->queueFamilies[family];
  if (queues.reserved == UINT32_MAX) {
    REXLOG_ERROR("VR: the graphics card has no spare graphics queue for the headset: the game runs on the monitor");
    return;
  }
  // The layer takes the queue at its `used` index: the one plume left out.
  QueueCount(vkGetInstanceProcAddr, vk_interface->instance, vk_device->physicalDevice, family, queues.reserved);
  VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  pool_info.queueFamilyIndex = family;
  if (vkCreateCommandPool(vk_device->vk, &pool_info, nullptr, &g_submission.pool) != VK_SUCCESS) {
    REXLOG_ERROR("VR: vkCreateCommandPool failed: the game runs on the monitor");
    return;
  }
  VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  alloc.commandPool = g_submission.pool;
  alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  alloc.commandBufferCount = uint32_t(g_submission.commands.size());
  vkAllocateCommandBuffers(vk_device->vk, &alloc, g_submission.commands.data());
  VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
  for (VkFence& fence : g_submission.fences) {
    vkCreateFence(vk_device->vk, &fence_info, nullptr, &fence);
  }
  OnDeviceCreated(vkGetInstanceProcAddr, vk_interface->instance, vk_device->physicalDevice, vk_device->vk, family);
  if (!SessionReady()) {
    REXLOG_ERROR("VR: the headset's session could not be made: the game runs on the monitor");
    return;
  }
  uint32_t width = 0, height = 0;
  EyeSize(width, height);
  g_running.store(true, std::memory_order_release);
  REXLOG_INFO("VR: running on the renderer's device (graphics family {}, the headset's queue {}), {}x{} an eye, {}",
              family, queues.reserved, width, height, Stereo() ? "stereo" : "mono");
}

void BeforeDeviceShutdown() {
  if (g_running.exchange(false, std::memory_order_acq_rel)) {
    EndSession();
  }
}

float EyeShiftOf(int eye) { return EyeShift(eye); }

std::atomic<float> g_game_half_width{0.f}, g_game_half_height{0.f};  // SetGameView

void SetFramePose(const float (&pose)[16], const float (&tangents)[4]) {
  std::scoped_lock lock{g_mutex};
  g_building.posed = true;
  std::memcpy(g_building.pose, pose, sizeof(g_building.pose));
  std::memcpy(g_building.tangents, tangents, sizeof(g_building.tangents));
  g_building.taken = CameraPoseTime();
}

void SetGameView(float half_width, float half_height) {
  g_game_half_width.store(half_width, std::memory_order_relaxed);
  g_game_half_height.store(half_height, std::memory_order_relaxed);
}

bool FrameViewOf(uint32_t serial, FrameView& view) {
  view.game_tangents[0] = g_game_half_width.load(std::memory_order_relaxed);
  view.game_tangents[1] = g_game_half_height.load(std::memory_order_relaxed);
  if (!Running() || serial == 0 || !(view.game_tangents[0] > 0.f) || !(view.game_tangents[1] > 0.f)) {
    return false;
  }
  std::scoped_lock lock{g_mutex};
  const FramePose& kept = g_finished[serial % g_finished.size()];
  const FramePose& frame = kept.serial == serial ? kept : g_building;
  if (!frame.posed || (&frame == &g_building && g_serial + 1 != serial)) {
    return false;
  }
  std::memcpy(view.pose, frame.pose, sizeof(view.pose));
  std::memcpy(view.tangents, frame.tangents, sizeof(view.tangents));
  return true;
}

uint32_t NoteFrameEnd() {
  if (!Running()) {
    return 0;
  }
  std::scoped_lock lock{g_mutex};
  if (++g_serial == 0) {
    ++g_serial;
  }
  g_building.serial = g_serial;
  g_finished[g_serial % g_finished.size()] = g_building;
  g_building = {};
  return g_serial;
}

uint32_t FrameCount() {
  std::scoped_lock lock{g_mutex};
  return g_serial;
}

void PaceGameSwap() {
  if (Running()) {
    GameSwapDone();
  }
}

bool FrameHasPose(uint32_t pose_serial) {
  if (!Running() || pose_serial == 0) {
    return false;
  }
  std::scoped_lock lock{g_mutex};
  const FramePose& kept = g_finished[pose_serial % g_finished.size()];
  return kept.serial == pose_serial && kept.posed;
}

void SubmitPicture(plume::RenderDevice* device, plume::RenderCommandQueue* queue, plume::RenderTexture* picture,
                   uint32_t width, uint32_t height, uint32_t layers, uint32_t pose_serial, bool scene,
                   float flat_aspect, plume::RenderTexture* hud, uint32_t hud_gap) {
  if (!Running() || !picture || !width || !height) {
    return;
  }
  FramePose frame;
  if (pose_serial != 0) {
    std::scoped_lock lock{g_mutex};
    const FramePose& kept = g_finished[pose_serial % g_finished.size()];
    if (kept.serial == pose_serial) {
      frame = kept;
    }
  }
  const bool posed = frame.posed && scene;
  SetPresentPose(posed, frame.pose, frame.tangents);
  SetPresentPoseTime(frame.taken);
  SetFrameHasScene(posed);
  SetScreenAspect(flat_aspect);
  const bool split = posed && hud && SplitFrame(width, height, flat_aspect) >= 0;
  if (split) {
    HudCaptured();
  }
  int screen = BeginFrame(width, height);
  if (screen <= -2) {  // split: the screen SplitFrame took
    screen = -2 - screen;
  }
  {  // what reached the headset, every 10 s
    static uint32_t calls = 0, posed_count = 0, refused = 0, huds = 0;
    static auto since = std::chrono::steady_clock::now();
    ++calls;
    posed_count += posed ? 1 : 0;
    refused += screen < 0 ? 1 : 0;
    huds += split ? 1 : 0;
    const auto now = std::chrono::steady_clock::now();
    if (now - since >= std::chrono::seconds(10)) {
      REXLOG_INFO("VR: {} pictures in {:.1f} s ({} head-tracked, {} with the HUD on its own layer, {} not shown), {}x{}, {} layer(s)", calls,
                  std::chrono::duration<double>(now - since).count(), posed_count, huds, refused, width, height, layers);
      calls = posed_count = refused = huds = 0;
      since = now;
    }
  }
  if (screen < 0) {
    return;
  }
  auto* vk_device = static_cast<plume::VulkanDevice*>(device);
  auto* vk_queue = static_cast<plume::VulkanCommandQueue*>(queue);
  auto* vk_texture = static_cast<plume::VulkanTexture*>(picture);
  const uint32_t index = g_submission.next;
  g_submission.next = (index + 1) % uint32_t(g_submission.commands.size());
  vkWaitForFences(vk_device->vk, 1, &g_submission.fences[index], VK_TRUE, UINT64_MAX);
  vkResetFences(vk_device->vk, 1, &g_submission.fences[index]);
  VkCommandBuffer cmd = g_submission.commands[index];
  vkResetCommandBuffer(cmd, 0);
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkBeginCommandBuffer(cmd, &begin);
  RecordLayeredFrameCopy(cmd, vk_texture->vk, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, width, height, screen, layers);
  if (split) {
    RecordFrameCopy(cmd, static_cast<plume::VulkanTexture*>(hud)->vk, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, width,
                    height, screen, kCopyHud | (hud_gap ? kCopyFillColumn | kCopyFillRow : 0));
  }
  vkEndCommandBuffer(cmd);
  VkSemaphore timeline = VK_NULL_HANDLE;
  uint64_t value = 0;
  const bool signal = TakeFrameSignal(timeline, value);
  VkTimelineSemaphoreSubmitInfo timeline_info{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
  timeline_info.signalSemaphoreValueCount = signal ? 1 : 0;
  timeline_info.pSignalSemaphoreValues = &value;
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit.pNext = &timeline_info;
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &cmd;
  submit.signalSemaphoreCount = signal ? 1 : 0;
  submit.pSignalSemaphores = &timeline;
  std::scoped_lock lock{*vk_queue->queue->mutex};
  if (vkQueueSubmit(vk_queue->queue->vk, 1, &submit, g_submission.fences[index]) != VK_SUCCESS) {
    static bool logged = false;
    if (!logged) {
      logged = true;
      REXLOG_ERROR("VR: vkQueueSubmit failed");
    }
  }
}

}  // namespace mcla::vr
