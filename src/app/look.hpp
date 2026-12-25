// Colours, type and motion shared by the page and the keys.
#pragma once
#include <gtk/gtk.h>
#include <cmath>
namespace lacuna {
struct Look { GdkRGBA page, ink, soft, mark, onMark, face, side, edge; };
inline constexpr GdkRGBA rgb(unsigned v, float a = 1) { return {float(v >> 16 & 255) / 255.f, float(v >> 8 & 255) / 255.f, float(v & 255) / 255.f, a}; }
inline constexpr Look kLight{rgb(0xE6EBEA), rgb(0x14211F), rgb(0x4C5F5B), rgb(0xB80F3C), rgb(0xFFFFFF), rgb(0xF8FAF9), rgb(0xA3B2AE), rgb(0x8FA09C)};
inline constexpr Look kDark{rgb(0x0F1715), rgb(0xDCE6E2), rgb(0x93A8A2), rgb(0xFF7A96), rgb(0x2A050F), rgb(0x25312E), rgb(0x070B0A), rgb(0x3B4B47)};
const Look &look();      // for the current appearance
bool stillness();        // the person asked for reduced motion
inline GdkRGBA mix(const GdkRGBA &a, const GdkRGBA &b, float t) {
    return {a.red + (b.red - a.red) * t, a.green + (b.green - a.green) * t, a.blue + (b.blue - a.blue) * t, a.alpha + (b.alpha - a.alpha) * t};
}
inline float contrast(const GdkRGBA &a, const GdkRGBA &b) {
    auto light = [](const GdkRGBA &c) { return .2126f * std::pow(c.red, 2.2f) + .7152f * std::pow(c.green, 2.2f) + .0722f * std::pow(c.blue, 2.2f) + .05f; };
    const float x = light(a), y = light(b);
    return x > y ? x / y : y / x;
}
// A damped spring that can be redirected at any moment.
struct Spring {
    float at = 0, goal = 0, speed = 0;
    bool step(float dt, float stiffness, float damping) {  // true while moving
        if (stillness()) at = goal, speed = 0;
        for (; dt > 0; dt -= .004f) {
            const float h = dt < .004f ? dt : .004f;
            speed += ((goal - at) * stiffness - speed * damping) * h;
            at += speed * h;
        }
        if (G_APPROX_VALUE(at, goal, .002f) && G_APPROX_VALUE(speed, 0.f, .02f)) return at = goal, speed = 0, false;
        return true;
    }
};
}  // namespace lacuna
