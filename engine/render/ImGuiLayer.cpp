#include "engine/render/ImGuiLayer.h"

#include "engine/core/Log.h"
#include "engine/core/Vfs.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_scancode.h>
#include <filament/Engine.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <filagui/ImGuiHelper.h>
#include <imgui.h>
#include <utils/Path.h>

#include <algorithm>

namespace tungsten {

namespace {

ImGuiKey SDLScancodeToImGuiKey(SDL_Scancode scancode) {
    switch (scancode) {
    case SDL_SCANCODE_TAB: return ImGuiKey_Tab;
    case SDL_SCANCODE_LEFT: return ImGuiKey_LeftArrow;
    case SDL_SCANCODE_RIGHT: return ImGuiKey_RightArrow;
    case SDL_SCANCODE_UP: return ImGuiKey_UpArrow;
    case SDL_SCANCODE_DOWN: return ImGuiKey_DownArrow;
    case SDL_SCANCODE_PAGEUP: return ImGuiKey_PageUp;
    case SDL_SCANCODE_PAGEDOWN: return ImGuiKey_PageDown;
    case SDL_SCANCODE_HOME: return ImGuiKey_Home;
    case SDL_SCANCODE_END: return ImGuiKey_End;
    case SDL_SCANCODE_INSERT: return ImGuiKey_Insert;
    case SDL_SCANCODE_DELETE: return ImGuiKey_Delete;
    case SDL_SCANCODE_BACKSPACE: return ImGuiKey_Backspace;
    case SDL_SCANCODE_SPACE: return ImGuiKey_Space;
    case SDL_SCANCODE_RETURN: return ImGuiKey_Enter;
    case SDL_SCANCODE_ESCAPE: return ImGuiKey_Escape;
    case SDL_SCANCODE_APOSTROPHE: return ImGuiKey_Apostrophe;
    case SDL_SCANCODE_COMMA: return ImGuiKey_Comma;
    case SDL_SCANCODE_MINUS: return ImGuiKey_Minus;
    case SDL_SCANCODE_PERIOD: return ImGuiKey_Period;
    case SDL_SCANCODE_SLASH: return ImGuiKey_Slash;
    case SDL_SCANCODE_SEMICOLON: return ImGuiKey_Semicolon;
    case SDL_SCANCODE_EQUALS: return ImGuiKey_Equal;
    case SDL_SCANCODE_LEFTBRACKET: return ImGuiKey_LeftBracket;
    case SDL_SCANCODE_BACKSLASH: return ImGuiKey_Backslash;
    case SDL_SCANCODE_RIGHTBRACKET: return ImGuiKey_RightBracket;
    case SDL_SCANCODE_GRAVE: return ImGuiKey_GraveAccent;
    case SDL_SCANCODE_LCTRL: return ImGuiKey_LeftCtrl;
    case SDL_SCANCODE_LSHIFT: return ImGuiKey_LeftShift;
    case SDL_SCANCODE_LALT: return ImGuiKey_LeftAlt;
    case SDL_SCANCODE_LGUI: return ImGuiKey_LeftSuper;
    case SDL_SCANCODE_RCTRL: return ImGuiKey_RightCtrl;
    case SDL_SCANCODE_RSHIFT: return ImGuiKey_RightShift;
    case SDL_SCANCODE_RALT: return ImGuiKey_RightAlt;
    case SDL_SCANCODE_RGUI: return ImGuiKey_RightSuper;
    case SDL_SCANCODE_0: return ImGuiKey_0;
    case SDL_SCANCODE_1: return ImGuiKey_1;
    case SDL_SCANCODE_2: return ImGuiKey_2;
    case SDL_SCANCODE_3: return ImGuiKey_3;
    case SDL_SCANCODE_4: return ImGuiKey_4;
    case SDL_SCANCODE_5: return ImGuiKey_5;
    case SDL_SCANCODE_6: return ImGuiKey_6;
    case SDL_SCANCODE_7: return ImGuiKey_7;
    case SDL_SCANCODE_8: return ImGuiKey_8;
    case SDL_SCANCODE_9: return ImGuiKey_9;
    case SDL_SCANCODE_A: return ImGuiKey_A;
    case SDL_SCANCODE_B: return ImGuiKey_B;
    case SDL_SCANCODE_C: return ImGuiKey_C;
    case SDL_SCANCODE_D: return ImGuiKey_D;
    case SDL_SCANCODE_E: return ImGuiKey_E;
    case SDL_SCANCODE_F: return ImGuiKey_F;
    case SDL_SCANCODE_G: return ImGuiKey_G;
    case SDL_SCANCODE_H: return ImGuiKey_H;
    case SDL_SCANCODE_I: return ImGuiKey_I;
    case SDL_SCANCODE_J: return ImGuiKey_J;
    case SDL_SCANCODE_K: return ImGuiKey_K;
    case SDL_SCANCODE_L: return ImGuiKey_L;
    case SDL_SCANCODE_M: return ImGuiKey_M;
    case SDL_SCANCODE_N: return ImGuiKey_N;
    case SDL_SCANCODE_O: return ImGuiKey_O;
    case SDL_SCANCODE_P: return ImGuiKey_P;
    case SDL_SCANCODE_Q: return ImGuiKey_Q;
    case SDL_SCANCODE_R: return ImGuiKey_R;
    case SDL_SCANCODE_S: return ImGuiKey_S;
    case SDL_SCANCODE_T: return ImGuiKey_T;
    case SDL_SCANCODE_U: return ImGuiKey_U;
    case SDL_SCANCODE_V: return ImGuiKey_V;
    case SDL_SCANCODE_W: return ImGuiKey_W;
    case SDL_SCANCODE_X: return ImGuiKey_X;
    case SDL_SCANCODE_Y: return ImGuiKey_Y;
    case SDL_SCANCODE_Z: return ImGuiKey_Z;
    case SDL_SCANCODE_F1: return ImGuiKey_F1;
    case SDL_SCANCODE_F2: return ImGuiKey_F2;
    case SDL_SCANCODE_F3: return ImGuiKey_F3;
    case SDL_SCANCODE_F4: return ImGuiKey_F4;
    case SDL_SCANCODE_F5: return ImGuiKey_F5;
    case SDL_SCANCODE_F6: return ImGuiKey_F6;
    case SDL_SCANCODE_F7: return ImGuiKey_F7;
    case SDL_SCANCODE_F8: return ImGuiKey_F8;
    case SDL_SCANCODE_F9: return ImGuiKey_F9;
    case SDL_SCANCODE_F10: return ImGuiKey_F10;
    case SDL_SCANCODE_F11: return ImGuiKey_F11;
    case SDL_SCANCODE_F12: return ImGuiKey_F12;
    default: return ImGuiKey_None;
    }
}

void UpdateKeyMods(ImGuiIO& io, SDL_Keymod mod) {
    io.AddKeyEvent(ImGuiMod_Ctrl, (mod & SDL_KMOD_CTRL) != 0);
    io.AddKeyEvent(ImGuiMod_Shift, (mod & SDL_KMOD_SHIFT) != 0);
    io.AddKeyEvent(ImGuiMod_Alt, (mod & SDL_KMOD_ALT) != 0);
    io.AddKeyEvent(ImGuiMod_Super, (mod & SDL_KMOD_GUI) != 0);
}

} // namespace

ImGuiLayer::ImGuiLayer() = default;

ImGuiLayer::~ImGuiLayer() {
    Shutdown();
}

bool ImGuiLayer::Initialize(
    filament::Engine* engine,
    uint32_t width,
    uint32_t height,
    float scaleX,
    float scaleY,
    VirtualFileSystem* vfs,
    std::string settingsPath) {
    if (!engine) {
        return false;
    }
    Shutdown();

    m_engine = engine;
    m_width = std::max(1u, width);
    m_height = std::max(1u, height);
    m_scaleX = std::max(0.5f, scaleX);
    m_scaleY = std::max(0.5f, scaleY);

    m_overlayView = m_engine->createView();
    if (!m_overlayView) {
        TUNGSTEN_LOG_ERROR("ImGuiLayer", "Failed to create overlay filament::View");
        m_engine = nullptr;
        return false;
    }

    m_overlayView->setBlendMode(filament::View::BlendMode::TRANSLUCENT);
    m_overlayView->setPostProcessingEnabled(false);
    m_overlayView->setShadowingEnabled(false);
    m_overlayView->setViewport({
        0,
        0,
        static_cast<uint32_t>(m_width * m_scaleX),
        static_cast<uint32_t>(m_height * m_scaleY)});

    m_helper = std::make_unique<filagui::ImGuiHelper>(m_engine, m_overlayView, utils::Path());
    m_helper->setDisplaySize(static_cast<int>(m_width), static_cast<int>(m_height), m_scaleX, m_scaleY);
    m_helper->applyDarkPastelStyle();
    ImGui::GetIO().IniFilename = nullptr;
    m_vfs = vfs;
    m_settingsPath = std::move(settingsPath);
    if (m_vfs && !m_settingsPath.empty()) {
        if (const auto settings = m_vfs->ReadAllText(m_settingsPath); settings && !settings->empty()) {
            ImGui::LoadIniSettingsFromMemory(settings->data(), settings->size());
        }
    }

    TUNGSTEN_LOG_INFO("ImGuiLayer", "Initialized Dear ImGui overlay ({}x{}, scale {:.2f}x{:.2f})",
                      m_width, m_height, m_scaleX, m_scaleY);
    return true;
}

void ImGuiLayer::SaveSettings() {
    ImGui::GetIO().WantSaveIniSettings = false;
    if (m_vfs && !m_settingsPath.empty()) {
        const auto parent = VirtualPathParent(m_settingsPath);
        size_t size = 0;
        const char* text = ImGui::SaveIniSettingsToMemory(&size);
        if (size && (!parent || !m_vfs->CreateDirectories(*parent) ||
                     !m_vfs->WriteAllText(m_settingsPath, std::string_view(text, size)))) {
            TUNGSTEN_LOG_WARN("ImGuiLayer", "Failed to save settings to '{}'", m_settingsPath);
        }
    }
}

void ImGuiLayer::Shutdown() {
    if (m_helper && ImGui::GetIO().WantSaveIniSettings) {
        SaveSettings();
    }
    m_helper.reset();
    m_vfs = nullptr;
    m_settingsPath.clear();
    if (m_engine && m_overlayView) {
        m_engine->destroy(m_overlayView);
        m_overlayView = nullptr;
    }
    m_engine = nullptr;
}

void ImGuiLayer::Resize(uint32_t width, uint32_t height, float scaleX, float scaleY) {
    m_width = std::max(1u, width);
    m_height = std::max(1u, height);
    m_scaleX = std::max(0.5f, scaleX);
    m_scaleY = std::max(0.5f, scaleY);

    if (m_overlayView) {
        m_overlayView->setViewport({
            0,
            0,
            static_cast<uint32_t>(m_width * m_scaleX),
            static_cast<uint32_t>(m_height * m_scaleY)});
    }
    if (m_helper) {
        m_helper->setDisplaySize(static_cast<int>(m_width), static_cast<int>(m_height), m_scaleX, m_scaleY);
    }
}

void ImGuiLayer::ProcessSDLEvent(const SDL_Event& event) {
    if (!m_helper) {
        return;
    }

    ImGuiIO& io = ImGui::GetIO();
    switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
        io.AddMousePosEvent(event.motion.x, event.motion.y);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        int btn = -1;
        if (event.button.button == SDL_BUTTON_LEFT) {
            btn = 0;
        } else if (event.button.button == SDL_BUTTON_RIGHT) {
            btn = 1;
        } else if (event.button.button == SDL_BUTTON_MIDDLE) {
            btn = 2;
        }
        if (btn >= 0) {
            io.AddMouseButtonEvent(btn, event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
        }
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        io.AddMouseWheelEvent(event.wheel.x, event.wheel.y);
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (event.text.text && event.text.text[0] != '\0') {
            io.AddInputCharactersUTF8(event.text.text);
        }
        break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        UpdateKeyMods(io, event.key.mod);
        const ImGuiKey key = SDLScancodeToImGuiKey(event.key.scancode);
        if (key != ImGuiKey_None) {
            io.AddKeyEvent(key, event.type == SDL_EVENT_KEY_DOWN);
        }
        break;
    }
    default:
        break;
    }
}

void ImGuiLayer::Render(float deltaSeconds, const std::function<void()>& drawCallback) {
    if (!m_helper) {
        return;
    }
    const float safeDt = std::clamp(deltaSeconds, 1.0f / 240.0f, 0.25f);
    m_helper->setDisplaySize(static_cast<int>(m_width), static_cast<int>(m_height), m_scaleX, m_scaleY);
    m_helper->render(safeDt, [&drawCallback](filament::Engine*, filament::View*) {
        if (drawCallback) {
            drawCallback();
        }
    });
    if (ImGui::GetIO().WantSaveIniSettings) {
        SaveSettings();
    }
}

bool ImGuiLayer::WantCaptureMouse() const {
    if (!m_helper) {
        return false;
    }
    return ImGui::GetIO().WantCaptureMouse;
}

bool ImGuiLayer::WantCaptureKeyboard() const {
    if (!m_helper) {
        return false;
    }
    return ImGui::GetIO().WantCaptureKeyboard;
}

} // namespace tungsten
