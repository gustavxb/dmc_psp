#pragma once

#include <cstdint>
#include <pspctrl.h>
#include "core/types.hpp"

namespace dmc {

struct InputState {
    Vec2 move{};              // Vetor normalizado [-1..1] combinando analogico (com deadzone) + D-Pad
    float move_magnitude = 0.0f;

    uint32_t held = 0;        // Botoes pressionados neste frame
    uint32_t pressed = 0;     // Borda de subida (pressionado agora)
    uint32_t released = 0;    // Borda de descida (solto agora)

    bool is_held(uint32_t mask) const { return (held & mask) != 0; }
    bool is_pressed(uint32_t mask) const { return (pressed & mask) != 0; }
    bool is_released(uint32_t mask) const { return (released & mask) != 0; }
};

class Input {
public:
    static constexpr float kAnalogDeadzone = 0.18f;

    void init();
    void poll();

    const InputState& state() const { return state_; }

private:
    InputState state_{};
    uint32_t prev_buttons_ = 0;
};

} // namespace dmc
