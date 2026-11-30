#pragma once

#include <cstdint>

namespace dmc {

class GuRenderer;

namespace font {

float measure_text(const char* text, float px_scale);

void draw_text(GuRenderer& r, const char* text, float x, float y, float px_scale, uint32_t color);

void draw_text_shadow(GuRenderer& r, const char* text, float x, float y, float px_scale,
                      uint32_t color, uint32_t shadow_color = 0xD00A080C);

void draw_text_centered(GuRenderer& r, const char* text, float center_x, float y, float px_scale,
                        uint32_t color, uint32_t shadow_color = 0xD00A080C);

void draw_number(GuRenderer& r, int value, float x, float y, float px_scale, uint32_t color);

} // namespace font
} // namespace dmc
