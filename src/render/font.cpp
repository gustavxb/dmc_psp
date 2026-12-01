#include "render/font.hpp"

#include <cstring>
#include "render/gu_renderer.hpp"

namespace dmc {
namespace font {

namespace {

const uint8_t* glyph_5x7(char ch) {
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');

    static const uint8_t kA[7] = {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
    static const uint8_t kB[7] = {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E};
    static const uint8_t kC[7] = {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E};
    static const uint8_t kD[7] = {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E};
    static const uint8_t kE[7] = {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F};
    static const uint8_t kF[7] = {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10};
    static const uint8_t kG[7] = {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0E};
    static const uint8_t kH[7] = {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
    static const uint8_t kI[7] = {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E};
    static const uint8_t kJ[7] = {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C};
    static const uint8_t kK[7] = {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11};
    static const uint8_t kL[7] = {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F};
    static const uint8_t kM[7] = {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11};
    static const uint8_t kN[7] = {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11};
    static const uint8_t kO[7] = {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
    static const uint8_t kP[7] = {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10};
    static const uint8_t kQ[7] = {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D};
    static const uint8_t kR[7] = {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11};
    static const uint8_t kS[7] = {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E};
    static const uint8_t kT[7] = {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04};
    static const uint8_t kU[7] = {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
    static const uint8_t kV[7] = {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04};
    static const uint8_t kW[7] = {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11};
    static const uint8_t kX[7] = {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11};
    static const uint8_t kY[7] = {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04};
    static const uint8_t kZ[7] = {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F};

    static const uint8_t k0[7] = {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E};
    static const uint8_t k1[7] = {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E};
    static const uint8_t k2[7] = {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F};
    static const uint8_t k3[7] = {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E};
    static const uint8_t k4[7] = {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02};
    static const uint8_t k5[7] = {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E};
    static const uint8_t k6[7] = {0x0E, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x0E};
    static const uint8_t k7[7] = {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08};
    static const uint8_t k8[7] = {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E};
    static const uint8_t k9[7] = {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E};

    static const uint8_t kColon[7] = {0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00};
    static const uint8_t kDash[7]  = {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00};
    static const uint8_t kSlash[7] = {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10};
    static const uint8_t kBang[7]  = {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04};
    static const uint8_t kPlus[7]  = {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00};
    static const uint8_t kDot[7]   = {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C};
    static const uint8_t kGt[7]    = {0x10, 0x08, 0x04, 0x02, 0x04, 0x08, 0x10};
    static const uint8_t kLp[7]    = {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02};
    static const uint8_t kRp[7]    = {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08};
    static const uint8_t kStar[7]  = {0x04, 0x15, 0x0E, 0x1F, 0x0E, 0x15, 0x04};
    static const uint8_t kUnder[7] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F};
    static const uint8_t kAmp[7]   = {0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D};
    static const uint8_t kComma[7] = {0x00, 0x00, 0x00, 0x00, 0x04, 0x04, 0x08};
    static const uint8_t kQuest[7] = {0x0E, 0x11, 0x01, 0x06, 0x04, 0x00, 0x04};
    static const uint8_t kApos[7]  = {0x04, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00};

    switch (ch) {
        case 'A': return kA; case 'B': return kB; case 'C': return kC; case 'D': return kD;
        case 'E': return kE; case 'F': return kF; case 'G': return kG; case 'H': return kH;
        case 'I': return kI; case 'J': return kJ; case 'K': return kK; case 'L': return kL;
        case 'M': return kM; case 'N': return kN; case 'O': return kO; case 'P': return kP;
        case 'Q': return kQ; case 'R': return kR; case 'S': return kS; case 'T': return kT;
        case 'U': return kU; case 'V': return kV; case 'W': return kW; case 'X': return kX;
        case 'Y': return kY; case 'Z': return kZ;
        case '0': return k0; case '1': return k1; case '2': return k2; case '3': return k3;
        case '4': return k4; case '5': return k5; case '6': return k6; case '7': return k7;
        case '8': return k8; case '9': return k9;
        case ':': return kColon;
        case '-': return kDash;
        case '/': return kSlash;
        case '!': return kBang;
        case '+': return kPlus;
        case '.': return kDot;
        case '>': return kGt;
        case '(': return kLp;
        case ')': return kRp;
        case '*': return kStar;
        case '_': return kUnder;
        case '&': return kAmp;
        case ',': return kComma;
        case '?': return kQuest;
        case '\'': return kApos;
        default:  return nullptr;
    }
}

void draw_glyph(GuRenderer& r, char ch, float x, float y, float px, uint32_t col) {
    const uint8_t* rows = glyph_5x7(ch);
    if (!rows) return;
    for (int row = 0; row < 7; ++row) {
        const uint8_t bits = rows[row];
        for (int c = 0; c < 5; ++c) {
            if (bits & (1u << (4 - c))) {
                r.draw_rect_2d(x + c * px, y + row * px, px, px, col);
            }
        }
    }
}

} // namespace

float measure_text(const char* text, float px_scale) {
    if (!text) return 0.0f;
    const size_t len = std::strlen(text);
    if (len == 0) return 0.0f;
    return static_cast<float>(len) * (px_scale * 6.0f) - px_scale;
}

void draw_text(GuRenderer& r, const char* text, float x, float y, float px_scale, uint32_t color) {
    if (!text) return;
    const float step = px_scale * 6.0f;
    float cx = x;
    for (const char* p = text; *p; ++p) {
        draw_glyph(r, *p, cx, y, px_scale, color);
        cx += step;
    }
}

void draw_text_shadow(GuRenderer& r, const char* text, float x, float y, float px_scale,
                      uint32_t color, uint32_t shadow_color) {
    const float off = px_scale >= 2.0f ? 2.0f : 1.0f;
    draw_text(r, text, x + off, y + off, px_scale, shadow_color);
    draw_text(r, text, x, y, px_scale, color);
}

void draw_text_centered(GuRenderer& r, const char* text, float center_x, float y, float px_scale,
                        uint32_t color, uint32_t shadow_color) {
    const float w = measure_text(text, px_scale);
    draw_text_shadow(r, text, center_x - w * 0.5f, y, px_scale, color, shadow_color);
}

void draw_number(GuRenderer& r, int value, float x, float y, float px_scale, uint32_t color) {
    if (value < 0) value = 0;
    char buf[12];
    int n = 0;
    if (value == 0) {
        buf[n++] = '0';
    } else {
        while (value > 0 && n < 10) {
            buf[n++] = static_cast<char>('0' + (value % 10));
            value /= 10;
        }
    }
    const float step = px_scale * 6.0f;
    for (int i = n - 1; i >= 0; --i) {
        draw_glyph(r, buf[i], x + (n - 1 - i) * step, y, px_scale, color);
    }
}

} // namespace font
} // namespace dmc
