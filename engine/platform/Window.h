#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

struct SDL_Window;
union SDL_Event;
struct wl_display;
struct wl_surface;

namespace tungsten {

struct WindowConfig {
    std::string title = "Tungsten Engine";
    uint32_t width = 1280;
    uint32_t height = 720;
    bool resizable = true;
    bool headless = false;
    std::string videoDriver = "x11";
};

// Matches Filament's VulkanPlatformLinux.cpp Wayland nativeWindow struct layout.
struct WaylandNativeWindow {
    wl_display* display = nullptr;
    wl_surface* surface = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
};

class Window {
public:
    using EventCallback = std::function<void(const SDL_Event&)>;

    Window() = default;
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool Initialize(const WindowConfig& config);
    void Shutdown();

    void PollEvents(const EventCallback& callback = {});

    bool ShouldClose() const { return m_shouldClose; }
    void RequestClose() { m_shouldClose = true; }

    bool IsHeadless() const { return m_headless; }
    bool IsInitialized() const { return m_initialized; }

    uint32_t GetWidth() const { return m_width; }
    uint32_t GetHeight() const { return m_height; }
    uint32_t GetPixelWidth() const { return m_pixelWidth; }
    uint32_t GetPixelHeight() const { return m_pixelHeight; }
    float GetContentScale() const { return m_contentScale; }
    float GetDisplayRefreshRate() const { return m_refreshRate; }

    bool WasResized() const { return m_resized; }
    bool SwapChainNeedsRecreate() const { return m_swapChainNeedsRecreate; }
    void ClearSwapChainRecreateFlag() { m_swapChainNeedsRecreate = false; }

    void* GetNativeWindow();
    bool IsWayland() const { return m_isWayland; }
    SDL_Window* GetSDLWindow() const { return m_window; }

    void SetMouseCaptured(bool captured);
    bool IsMouseCaptured() const { return m_mouseCaptured; }

    void SetTitle(std::string_view title);

private:
    void RefreshWindowMetrics();

    SDL_Window* m_window = nullptr;
    WaylandNativeWindow m_waylandHandle{};
    bool m_initialized = false;
    bool m_headless = false;
    bool m_shouldClose = false;
    bool m_resized = false;
    bool m_swapChainNeedsRecreate = false;
    bool m_isWayland = false;
    bool m_mouseCaptured = false;
    bool m_sdlVideoOwned = false;

    uint32_t m_width = 1280;
    uint32_t m_height = 720;
    uint32_t m_pixelWidth = 1280;
    uint32_t m_pixelHeight = 720;
    float m_contentScale = 1.0f;
    float m_refreshRate = 60.0f;
};

} // namespace tungsten
