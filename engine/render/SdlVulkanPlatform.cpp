#include "engine/render/SdlVulkanPlatform.h"

#include "engine/core/Log.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_video.h>
#include <SDL3/SDL_vulkan.h>
#include <utils/Panic.h>

#include <algorithm>
#include <tuple>

namespace tungsten {

SdlVulkanPlatform::SdlVulkanPlatform(
    std::vector<std::string> swapchainExtensions,
    uint32_t fallbackWidth,
    uint32_t fallbackHeight)
    : m_swapchainExtensions(std::move(swapchainExtensions)),
      m_fallbackWidth(std::max(1u, fallbackWidth)),
      m_fallbackHeight(std::max(1u, fallbackHeight)) {}

SdlVulkanPlatform::~SdlVulkanPlatform() = default;

void SdlVulkanPlatform::SetFallbackExtent(uint32_t width, uint32_t height) noexcept {
    m_fallbackWidth.store(std::max(1u, width), std::memory_order_relaxed);
    m_fallbackHeight.store(std::max(1u, height), std::memory_order_relaxed);
}

filament::backend::VulkanPlatform::ExtensionSet SdlVulkanPlatform::getSwapchainInstanceExtensions() const {
    ExtensionSet exts(m_swapchainExtensions.size());
    for (size_t i = 0; i < m_swapchainExtensions.size(); ++i) {
        const auto& s = m_swapchainExtensions[i];
        exts[i] = utils::ImmutableCString(s.c_str(), s.size());
    }
    return exts;
}

filament::backend::VulkanPlatform::SurfaceBundle SdlVulkanPlatform::createVkSurfaceKHR(
    void* nativeWindow,
    VkInstance instance,
    uint64_t) const noexcept {
    auto* sdlWindow = static_cast<SDL_Window*>(nativeWindow);
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    const bool ok = sdlWindow != nullptr &&
                    SDL_Vulkan_CreateSurface(sdlWindow, instance, nullptr, &surface);
    FILAMENT_CHECK_POSTCONDITION(ok && surface != VK_NULL_HANDLE)
        << "SDL_Vulkan_CreateSurface failed: " << (sdlWindow ? SDL_GetError() : "null SDL_Window");

    const VkExtent2D extent{
        m_fallbackWidth.load(std::memory_order_relaxed),
        m_fallbackHeight.load(std::memory_order_relaxed),
    };
    return std::make_tuple(surface, extent);
}

} // namespace tungsten
