#pragma once

#include "engine/core/Math.h"

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_scancode.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

union SDL_Event;

namespace tungsten {

class Input {
public:
    static constexpr uint8_t MouseLeft = 1;
    static constexpr uint8_t MouseMiddle = 2;
    static constexpr uint8_t MouseRight = 3;

    Input() = default;
    ~Input();

    void Shutdown();

    // Call once per frame before polling SDL events (or injecting synthetic input).
    void BeginFrame();

    // Feed SDL3 event stream into input state.
    void ProcessEvent(const SDL_Event& event);

    // Call after event polling / synthetic injection to latch action edges.
    void Update();

    // Action bindings
    void BindAction(std::string name, SDL_Scancode key);
    void BindMouseButton(std::string name, uint8_t mouseButton);
    void BindGamepadButton(std::string name, SDL_GamepadButton button);

    // Axis bindings
    void BindAxis(std::string name, SDL_Scancode positiveKey, SDL_Scancode negativeKey);
    void BindGamepadAxis(std::string name, SDL_GamepadAxis axis, float deadzone = 0.15f, bool invert = false);

    void ClearBindings();

    // Action queries (respect ImGui capture flags unless mouse is captured)
    bool IsActionDown(std::string_view name) const;
    bool IsActionPressed(std::string_view name) const;
    bool IsActionReleased(std::string_view name) const;

    // Axis query clamped to [-1, 1]
    float GetAxis(std::string_view name) const;

    // Mouse queries
    Vec2 GetMouseDelta() const;
    Vec2 GetMousePosition() const { return m_mousePosition; }
    float GetMouseWheelDelta() const;

    // Capture and UI blocking controls
    void SetMouseCaptured(bool captured) { m_mouseCaptured = captured; }
    bool IsMouseCaptured() const { return m_mouseCaptured; }

    void SetInputBlocked(bool blockKeyboard, bool blockMouse) {
        m_blockKeyboard = blockKeyboard;
        m_blockMouse = blockMouse;
    }
    bool IsKeyboardBlocked() const { return m_blockKeyboard; }
    bool IsMouseBlocked() const { return m_blockMouse; }

    // Synthetic input injection (useful for deterministic automated tests)
    void InjectKey(SDL_Scancode scancode, bool down);
    void InjectMouseButton(uint8_t button, bool down);
    void InjectMouseDelta(float dx, float dy);
    void InjectMousePosition(float x, float y);
    void InjectMouseWheel(float dy);
    void InjectGamepadAxis(SDL_GamepadAxis axis, float value);
    void InjectGamepadButton(SDL_GamepadButton button, bool down);

private:
    struct ActionBinding {
        std::vector<SDL_Scancode> keys;
        std::vector<uint8_t> mouseButtons;
        std::vector<SDL_GamepadButton> gamepadButtons;
    };

    struct KeyAxisPair {
        SDL_Scancode positive = SDL_SCANCODE_UNKNOWN;
        SDL_Scancode negative = SDL_SCANCODE_UNKNOWN;
    };

    struct GamepadAxisBind {
        SDL_GamepadAxis axis = SDL_GAMEPAD_AXIS_INVALID;
        float deadzone = 0.15f;
        bool invert = false;
    };

    struct AxisBinding {
        std::vector<KeyAxisPair> keyPairs;
        std::vector<GamepadAxisBind> gamepadAxes;
    };

    struct ActionState {
        bool down = false;
        bool prevDown = false;
        bool fromMouseOnly = false;
    };

    std::unordered_map<std::string, ActionBinding> m_actionBindings;
    std::unordered_map<std::string, AxisBinding> m_axisBindings;
    std::unordered_map<std::string, ActionState> m_actionStates;

    std::array<bool, SDL_SCANCODE_COUNT> m_keysDown{};
    std::array<bool, 16> m_mouseButtonsDown{};
    std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> m_gamepadButtonsDown{};
    std::array<float, SDL_GAMEPAD_AXIS_COUNT> m_gamepadAxes{};

    Vec2 m_mousePosition{0.0f, 0.0f};
    Vec2 m_mouseDelta{0.0f, 0.0f};
    float m_mouseWheelDelta = 0.0f;

    bool m_mouseCaptured = false;
    bool m_blockKeyboard = false;
    bool m_blockMouse = false;

    std::vector<SDL_Gamepad*> m_gamepads;
};

} // namespace tungsten
