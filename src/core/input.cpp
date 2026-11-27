#include "core/input.hpp"

#include <cmath>

namespace dmc {

void Input::init() {
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    prev_buttons_ = 0;
    state_ = {};
}

void Input::poll() {
    SceCtrlData pad{};
    sceCtrlReadBufferPositive(&pad, 1);

    const uint32_t curr = pad.Buttons;
    state_.held = curr;
    state_.pressed = curr & ~prev_buttons_;
    state_.released = ~curr & prev_buttons_;
    prev_buttons_ = curr;

    // Analogico do PSP: 0..255 com centro nominal em 128
    float ax = (static_cast<int>(pad.Lx) - 128) / 128.0f;
    float ay = (static_cast<int>(pad.Ly) - 128) / 128.0f;

    // Deadzone radial com reescalonamento suave [0..1]
    float mag = std::sqrt(ax * ax + ay * ay);
    if (mag < kAnalogDeadzone) {
        ax = 0.0f;
        ay = 0.0f;
    } else {
        float clamped = clampf(mag, kAnalogDeadzone, 1.0f);
        float scaled = (clamped - kAnalogDeadzone) / (1.0f - kAnalogDeadzone);
        float factor = scaled / mag;
        ax *= factor;
        ay *= factor;
    }

    // D-Pad como alternativa/sobreposicao digital precisa
    float dx = 0.0f;
    float dy = 0.0f;
    if (curr & PSP_CTRL_LEFT)  dx -= 1.0f;
    if (curr & PSP_CTRL_RIGHT) dx += 1.0f;
    if (curr & PSP_CTRL_UP)    dy -= 1.0f;
    if (curr & PSP_CTRL_DOWN)  dy += 1.0f;

    if (dx != 0.0f || dy != 0.0f) {
        float dmag = std::sqrt(dx * dx + dy * dy);
        ax = dx / dmag;
        ay = dy / dmag;
    }

    float final_mag = std::sqrt(ax * ax + ay * ay);
    if (final_mag > 1.0f) {
        ax /= final_mag;
        ay /= final_mag;
        final_mag = 1.0f;
    }

    state_.move = {ax, ay};
    state_.move_magnitude = final_mag;
}

} // namespace dmc
