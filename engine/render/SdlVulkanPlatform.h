#pragma once

#include <backend/platforms/VulkanPlatform.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace tungsten {

class SdlVulkanPlatform final : public filament::backend::VulkanPlatform {
public:
    SdlVulkanPlatform(
        std::vector<std::string> swapchainExtensions,
        uint32_t fallbackWidth,
        uint32_t fallbackHeight);
    ~SdlVulkanPlatform() override;

    void SetFallbackExtent(uint32_t width, uint32_t height) noexcept;

protected:
    ExtensionSet getSwapchainInstanceExtensions() const override;
    SurfaceBundle createVkSurfaceKHR(
        void* nativeWindow,
        VkInstance instance,
        uint64_t flags) const noexcept override;

private:
    std::vector<std::string> m_swapchainExtensions;
    std::atomic<uint32_t> m_fallbackWidth{1280};
    std::atomic<uint32_t> m_fallbackHeight{720};
};

} // namespace tungsten
