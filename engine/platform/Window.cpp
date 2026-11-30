#include "engine/platform/Window.h"

#include "engine/core/Log.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstring>

namespace tungsten {

Window::~Window() {
    Shutdown();
}

bool Window::Initialize(const WindowConfig& config) {
    if (m_initialized) {
        Shutdown();
    }

    m_headless = config.headless;
    m_width = std::max(1u, config.width);
    m_height = std::max(1u, config.height);
    m_pixelWidth = m_width;
    m_pixelHeight = m_height;
    m_contentScale = 1.0f;
    m_shouldClose = false;
    m_resized = false;
    m_swapChainNeedsRecreate = false;
    m_mouseCaptured = false;

    if (m_headless) {
        m_initialized = true;
        TUNGSTEN_LOG_INFO("Window", "Initialized headless virtual window ({}x{})", m_width, m_height);
        return true;
    }

    if (!config.videoDriver.empty() && config.videoDriver != "auto") {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, config.videoDriver.c_str());
    } else {
        SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    }

    auto initSdlVideo = []() -> bool {
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
            return true;
        }
        TUNGSTEN_LOG_WARN("Window", "SDL_Init(VIDEO|GAMEPAD) failed: {}. Retrying VIDEO only.", SDL_GetError());
        return SDL_Init(SDL_INIT_VIDEO);
    };

    if (!initSdlVideo()) {
        if (!config.videoDriver.empty() && config.videoDriver != "auto") {
            TUNGSTEN_LOG_WARN(
                "Window",
                "Requested SDL video driver '{}' failed ({}); falling back to auto.",
                config.videoDriver,
                SDL_GetError());
            SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
            if (!initSdlVideo()) {
                TUNGSTEN_LOG_ERROR("Window", "SDL_Init(VIDEO) failed: {}", SDL_GetError());
                return false;
            }
        } else {
            TUNGSTEN_LOG_ERROR("Window", "SDL_Init(VIDEO) failed: {}", SDL_GetError());
            return false;
        }
    }
    m_sdlVideoOwned = true;

    SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (config.resizable) {
        flags |= SDL_WINDOW_RESIZABLE;
    }

    m_window = SDL_CreateWindow(
        config.title.c_str(),
        static_cast<int>(m_width),
        static_cast<int>(m_height),
        flags);
    if (!m_window) {
        TUNGSTEN_LOG_ERROR("Window", "SDL_CreateWindow failed: {}", SDL_GetError());
        Shutdown();
        return false;
    }

    const char* driver = SDL_GetCurrentVideoDriver();
    m_isWayland = (driver != nullptr && std::strcmp(driver, "wayland") == 0);

    SDL_StartTextInput(m_window);
    RefreshWindowMetrics();

    m_initialized = true;
    TUNGSTEN_LOG_INFO("Window", "Created SDL3 window '{}' ({}x{}, pixels {}x{}, driver={})",
                      config.title, m_width, m_height, m_pixelWidth, m_pixelHeight,
                      driver ? driver : "unknown");
    return true;
}

void Window::Shutdown() {
    if (m_window) {
        SDL_StopTextInput(m_window);
        SDL_DestroyWindow(m_window);
        m_window = nullptr;
    }
    if (m_sdlVideoOwned) {
        SDL_Quit();
        m_sdlVideoOwned = false;
    }
    m_waylandHandle = {};
    m_initialized = false;
    m_shouldClose = false;
}

void Window::RefreshWindowMetrics() {
    if (!m_window) {
        return;
    }
    int w = 0;
    int h = 0;
    SDL_GetWindowSize(m_window, &w, &h);
    int pw = 0;
    int ph = 0;
    SDL_GetWindowSizeInPixels(m_window, &pw, &ph);

    m_width = static_cast<uint32_t>(std::max(1, w));
    m_height = static_cast<uint32_t>(std::max(1, h));
    m_pixelWidth = static_cast<uint32_t>(std::max(1, pw));
    m_pixelHeight = static_cast<uint32_t>(std::max(1, ph));

    const float scale = SDL_GetWindowDisplayScale(m_window);
    m_contentScale = scale > 0.0f ? scale : 1.0f;

    m_refreshRate = 60.0f;
    const SDL_DisplayID displayId = SDL_GetDisplayForWindow(m_window);
    if (displayId != 0) {
        if (const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(displayId)) {
            if (mode->refresh_rate > 1.0f) {
                m_refreshRate = mode->refresh_rate;
            }
        }
    }

    m_waylandHandle.width = m_pixelWidth;
    m_waylandHandle.height = m_pixelHeight;
}

void Window::PollEvents(const EventCallback& callback) {
    m_resized = false;
    if (m_headless || !m_initialized) {
        return;
    }

    SDL_Event event{};
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                m_shouldClose = true;
                break;
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                RefreshWindowMetrics();
                m_resized = true;
                if (m_isWayland) {
                    m_swapChainNeedsRecreate = true;
                }
                break;
            case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
                RefreshWindowMetrics();
                break;
            default:
                break;
        }
        if (callback) {
            callback(event);
        }
    }
}

void* Window::GetNativeWindow() {
    if (m_headless || !m_window) {
        return nullptr;
    }

    SDL_PropertiesID props = SDL_GetWindowProperties(m_window);
    if (props == 0) {
        return nullptr;
    }

    if (m_isWayland) {
        m_waylandHandle.display = static_cast<wl_display*>(
            SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr));
        m_waylandHandle.surface = static_cast<wl_surface*>(
            SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr));
        RefreshWindowMetrics();
        if (!m_waylandHandle.display || !m_waylandHandle.surface) {
            TUNGSTEN_LOG_ERROR("Window", "Wayland display/surface pointer unavailable from SDL3.");
            return nullptr;
        }
        return &m_waylandHandle;
    }

    const Sint64 x11Window = SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
    if (x11Window != 0) {
        return reinterpret_cast<void*>(static_cast<uintptr_t>(x11Window));
    }
    return nullptr;
}

void Window::SetMouseCaptured(bool captured) {
    m_mouseCaptured = captured;
    if (m_window && !m_headless) {
        SDL_SetWindowRelativeMouseMode(m_window, captured);
    }
}

void Window::SetTitle(std::string_view title) {
    if (m_window && !m_headless) {
        std::string copy(title);
        SDL_SetWindowTitle(m_window, copy.c_str());
    }
}

} // namespace tungsten
