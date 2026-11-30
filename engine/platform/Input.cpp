#include "engine/platform/Input.h"

#include <SDL3/SDL_events.h>

#include <algorithm>
#include <cmath>

namespace tungsten {

Input::~Input() {
    Shutdown();
}

void Input::Shutdown() {
    for (SDL_Gamepad* pad : m_gamepads) {
        if (pad) {
            SDL_CloseGamepad(pad);
        }
    }
    m_gamepads.clear();
}

void Input::BeginFrame() {
    m_mouseDelta = Vec2{0.0f, 0.0f};
    m_mouseWheelDelta = 0.0f;
    for (auto& [name, state] : m_actionStates) {
        state.prevDown = state.down;
    }
}

void Input::ProcessEvent(const SDL_Event& event) {
    switch (event.type) {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            const auto sc = event.key.scancode;
            if (sc >= 0 && sc < SDL_SCANCODE_COUNT) {
                m_keysDown[sc] = (event.type == SDL_EVENT_KEY_DOWN);
            }
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            const uint8_t btn = event.button.button;
            if (btn < m_mouseButtonsDown.size()) {
                m_mouseButtonsDown[btn] = (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
            }
            break;
        }
        case SDL_EVENT_MOUSE_MOTION:
            m_mousePosition = Vec2{event.motion.x, event.motion.y};
            m_mouseDelta.x += event.motion.xrel;
            m_mouseDelta.y += event.motion.yrel;
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            m_mouseWheelDelta += event.wheel.y;
            break;
        case SDL_EVENT_GAMEPAD_ADDED: {
            if (SDL_Gamepad* pad = SDL_OpenGamepad(event.gdevice.which)) {
                m_gamepads.push_back(pad);
            }
            break;
        }
        case SDL_EVENT_GAMEPAD_REMOVED: {
            for (auto it = m_gamepads.begin(); it != m_gamepads.end(); ++it) {
                if (*it && SDL_GetGamepadID(*it) == event.gdevice.which) {
                    SDL_CloseGamepad(*it);
                    m_gamepads.erase(it);
                    break;
                }
            }
            break;
        }
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP: {
            const auto btn = static_cast<size_t>(event.gbutton.button);
            if (btn < m_gamepadButtonsDown.size()) {
                m_gamepadButtonsDown[btn] = (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
            }
            break;
        }
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
            const auto axis = static_cast<size_t>(event.gaxis.axis);
            if (axis < m_gamepadAxes.size()) {
                const float raw = static_cast<float>(event.gaxis.value);
                m_gamepadAxes[axis] = raw >= 0.0f ? (raw / 32767.0f) : (raw / 32768.0f);
            }
            break;
        }
        default:
            break;
    }
}

void Input::Update() {
    for (const auto& [name, binding] : m_actionBindings) {
        bool kbOrPadDown = false;
        bool mouseDown = false;

        if (!(m_blockKeyboard && !m_mouseCaptured)) {
            for (SDL_Scancode sc : binding.keys) {
                if (sc >= 0 && sc < SDL_SCANCODE_COUNT && m_keysDown[sc]) {
                    kbOrPadDown = true;
                    break;
                }
            }
        }

        for (SDL_GamepadButton gb : binding.gamepadButtons) {
            const auto idx = static_cast<size_t>(gb);
            if (idx < m_gamepadButtonsDown.size() && m_gamepadButtonsDown[idx]) {
                kbOrPadDown = true;
                break;
            }
        }

        if (!(m_blockMouse && !m_mouseCaptured)) {
            for (uint8_t mb : binding.mouseButtons) {
                if (mb < m_mouseButtonsDown.size() && m_mouseButtonsDown[mb]) {
                    mouseDown = true;
                    break;
                }
            }
        }

        auto& state = m_actionStates[name];
        state.down = kbOrPadDown || mouseDown;
        state.fromMouseOnly = mouseDown && !kbOrPadDown;
    }
}

void Input::BindAction(std::string name, SDL_Scancode key) {
    m_actionBindings[name].keys.push_back(key);
    m_actionStates.try_emplace(std::move(name), ActionState{});
}

void Input::BindMouseButton(std::string name, uint8_t mouseButton) {
    m_actionBindings[name].mouseButtons.push_back(mouseButton);
    m_actionStates.try_emplace(std::move(name), ActionState{});
}

void Input::BindGamepadButton(std::string name, SDL_GamepadButton button) {
    m_actionBindings[name].gamepadButtons.push_back(button);
    m_actionStates.try_emplace(std::move(name), ActionState{});
}

void Input::BindAxis(std::string name, SDL_Scancode positiveKey, SDL_Scancode negativeKey) {
    m_axisBindings[std::move(name)].keyPairs.push_back({positiveKey, negativeKey});
}

void Input::BindGamepadAxis(std::string name, SDL_GamepadAxis axis, float deadzone, bool invert) {
    m_axisBindings[std::move(name)].gamepadAxes.push_back({axis, deadzone, invert});
}

void Input::ClearBindings() {
    m_actionBindings.clear();
    m_axisBindings.clear();
    m_actionStates.clear();
}

bool Input::IsActionDown(std::string_view name) const {
    auto it = m_actionStates.find(std::string(name));
    if (it == m_actionStates.end()) {
        return false;
    }
    return it->second.down;
}

bool Input::IsActionPressed(std::string_view name) const {
    auto it = m_actionStates.find(std::string(name));
    if (it == m_actionStates.end()) {
        return false;
    }
    return it->second.down && !it->second.prevDown;
}

bool Input::IsActionReleased(std::string_view name) const {
    auto it = m_actionStates.find(std::string(name));
    if (it == m_actionStates.end()) {
        return false;
    }
    return !it->second.down && it->second.prevDown;
}

float Input::GetAxis(std::string_view name) const {
    auto it = m_axisBindings.find(std::string(name));
    if (it == m_axisBindings.end()) {
        return 0.0f;
    }

    float total = 0.0f;
    if (!(m_blockKeyboard && !m_mouseCaptured)) {
        for (const auto& pair : it->second.keyPairs) {
            if (pair.positive >= 0 && pair.positive < SDL_SCANCODE_COUNT && m_keysDown[pair.positive]) {
                total += 1.0f;
            }
            if (pair.negative >= 0 && pair.negative < SDL_SCANCODE_COUNT && m_keysDown[pair.negative]) {
                total -= 1.0f;
            }
        }
    }

    for (const auto& ga : it->second.gamepadAxes) {
        const auto idx = static_cast<size_t>(ga.axis);
        if (idx < m_gamepadAxes.size()) {
            float v = m_gamepadAxes[idx];
            if (std::abs(v) >= ga.deadzone) {
                const float sign = v >= 0.0f ? 1.0f : -1.0f;
                const float scaled = (std::abs(v) - ga.deadzone) / std::max(1e-4f, 1.0f - ga.deadzone);
                v = sign * std::clamp(scaled, 0.0f, 1.0f);
                if (ga.invert) {
                    v = -v;
                }
                total += v;
            }
        }
    }

    return std::clamp(total, -1.0f, 1.0f);
}

Vec2 Input::GetMouseDelta() const {
    if (m_blockMouse && !m_mouseCaptured) {
        return Vec2{0.0f, 0.0f};
    }
    return m_mouseDelta;
}

float Input::GetMouseWheelDelta() const {
    if (m_blockMouse && !m_mouseCaptured) {
        return 0.0f;
    }
    return m_mouseWheelDelta;
}

void Input::InjectKey(SDL_Scancode scancode, bool down) {
    if (scancode >= 0 && scancode < SDL_SCANCODE_COUNT) {
        m_keysDown[scancode] = down;
    }
}

void Input::InjectMouseButton(uint8_t button, bool down) {
    if (button < m_mouseButtonsDown.size()) {
        m_mouseButtonsDown[button] = down;
    }
}

void Input::InjectMouseDelta(float dx, float dy) {
    m_mouseDelta.x += dx;
    m_mouseDelta.y += dy;
}

void Input::InjectMousePosition(float x, float y) {
    m_mousePosition = Vec2{x, y};
}

void Input::InjectMouseWheel(float dy) {
    m_mouseWheelDelta += dy;
}

void Input::InjectGamepadAxis(SDL_GamepadAxis axis, float value) {
    const auto idx = static_cast<size_t>(axis);
    if (idx < m_gamepadAxes.size()) {
        m_gamepadAxes[idx] = std::clamp(value, -1.0f, 1.0f);
    }
}

void Input::InjectGamepadButton(SDL_GamepadButton button, bool down) {
    const auto idx = static_cast<size_t>(button);
    if (idx < m_gamepadButtonsDown.size()) {
        m_gamepadButtonsDown[idx] = down;
    }
}

} // namespace tungsten
