#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace filament {
class Engine;
class View;
} // namespace filament

namespace filagui {
class ImGuiHelper;
} // namespace filagui

union SDL_Event;

namespace tungsten {

class VirtualFileSystem;

class ImGuiLayer {
public:
    ImGuiLayer();
    ~ImGuiLayer();

    ImGuiLayer(const ImGuiLayer&) = delete;
    ImGuiLayer& operator=(const ImGuiLayer&) = delete;

    bool Initialize(
        filament::Engine* engine,
        uint32_t width,
        uint32_t height,
        float scaleX = 1.0f,
        float scaleY = 1.0f,
        VirtualFileSystem* vfs = nullptr,
        std::string settingsPath = {});
    void Shutdown();

    void Resize(uint32_t width, uint32_t height, float scaleX = 1.0f, float scaleY = 1.0f);
    void ProcessSDLEvent(const SDL_Event& event);
    void Render(float deltaSeconds, const std::function<void()>& drawCallback);

    bool WantCaptureMouse() const;
    bool WantCaptureKeyboard() const;

    filament::View* GetOverlayView() const { return m_overlayView; }
    bool IsInitialized() const { return m_helper != nullptr; }

private:
    void SaveSettings();

    VirtualFileSystem* m_vfs = nullptr;
    std::string m_settingsPath;
    filament::Engine* m_engine = nullptr;
    filament::View* m_overlayView = nullptr;
    std::unique_ptr<filagui::ImGuiHelper> m_helper;

    uint32_t m_width = 1280;
    uint32_t m_height = 720;
    float m_scaleX = 1.0f;
    float m_scaleY = 1.0f;
};

} // namespace tungsten
