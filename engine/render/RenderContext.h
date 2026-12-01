#pragma once

#include "engine/core/Math.h"
#include "engine/core/ProjectManifest.h"

#include <backend/DriverEnums.h>
#include <utils/Entity.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace filament {
class Camera;
class ColorGrading;
class Engine;
class Renderer;
class Scene;
class SwapChain;
class ToneMapper;
class View;
} // namespace filament

namespace tungsten {

class SdlVulkanPlatform;

struct ViewportRect {
    int32_t left = 0;
    int32_t bottom = 0;
    uint32_t width = 1280;
    uint32_t height = 720;
};

struct RenderConfig {
    filament::backend::Backend backend = filament::backend::Backend::VULKAN;
    bool headless = false;
    uint32_t width = 1280;
    uint32_t height = 720;
    void* nativeWindow = nullptr;
    bool vsync = true;
    float refreshRate = 60.0f;
    RenderSettings settings{};
};

class RenderContext {
public:
    RenderContext();
    ~RenderContext();

    RenderContext(const RenderContext&) = delete;
    RenderContext& operator=(const RenderContext&) = delete;

    bool Initialize(const RenderConfig& config);
    void Shutdown();

    bool IsInitialized() const { return m_initialized; }
    bool IsHeadless() const { return m_headless; }

    void Resize(uint32_t width, uint32_t height);
    bool RecreateSwapChain(void* nativeWindow, uint32_t width, uint32_t height);

    void SetMainViewport(const ViewportRect& rect);
    void ResetMainViewport();
    ViewportRect GetMainViewport() const;
    bool HasCustomMainViewport() const { return m_hasCustomViewport; }

    void SetClearColor(const Vec4& rgba);
    Vec4 GetClearColor() const { return m_clearColor; }

    void ApplyRenderSettings(const RenderSettings& settings);
    const RenderSettings& GetRenderSettings() const { return m_renderSettings; }

    bool BeginFrame();
    void RenderMainView();
    void RenderOverlayView(filament::View* overlayView);
    void EndFrame();

    // Captures RGBA8 framebuffer pixels (intended for headless tests/verification).
    bool ReadPixels(uint32_t width, uint32_t height, std::vector<uint8_t>& outRgba);

    filament::Engine* GetEngine() const { return m_engine; }
    filament::SwapChain* GetSwapChain() const { return m_swapChain; }
    filament::Renderer* GetRenderer() const { return m_renderer; }
    filament::Scene* GetScene() const { return m_scene; }
    filament::View* GetView() const { return m_view; }
    filament::Camera* GetCamera() const { return m_camera; }
    utils::Entity GetCameraEntity() const { return m_cameraEntity; }

    uint32_t GetWidth() const { return m_width; }
    uint32_t GetHeight() const { return m_height; }
    filament::backend::Backend GetActiveBackend() const { return m_activeBackend; }
    const char* GetBackendName() const;

private:
    filament::Engine* m_engine = nullptr;
    filament::SwapChain* m_swapChain = nullptr;
    filament::Renderer* m_renderer = nullptr;
    filament::Scene* m_scene = nullptr;
    filament::View* m_view = nullptr;
    filament::ColorGrading* m_colorGrading = nullptr;
    filament::Camera* m_camera = nullptr;
    utils::Entity m_cameraEntity;
    std::unique_ptr<SdlVulkanPlatform> m_vulkanPlatform;

    filament::backend::Backend m_activeBackend = filament::backend::Backend::VULKAN;
    uint32_t m_width = 1280;
    uint32_t m_height = 720;
    ViewportRect m_customViewport{};
    bool m_hasCustomViewport = false;
    Vec4 m_clearColor{0.05f, 0.07f, 0.11f, 1.0f};
    RenderSettings m_renderSettings{};
    float m_refreshRate = 60.0f;
    bool m_headless = false;
    bool m_initialized = false;
    bool m_frameBegun = false;
};

} // namespace tungsten
