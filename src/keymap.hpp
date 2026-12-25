// Thirty-six physical keys, read in columns so that thought runs left to right.
#pragma once
#include <array>
#include <bitset>
#include <optional>
namespace lacuna {
inline constexpr int kKeys = 36;
// Linux evdev codes for 1qaz 2wsx 3edc 4rfv 5tgb 6yhn 7ujm 8ik 9ol 0p.
inline constexpr std::array<int, kKeys> kEvdev{2, 16, 30, 44, 3, 17, 31, 45, 4, 18, 32, 46, 5, 19, 33, 47, 6, 20,
                                               34, 48, 7, 21, 35, 49, 8, 22, 36, 50, 9, 23, 37, 10, 24, 38, 11, 25};
// GDK reports hardware keycodes in XKB numbering, which is evdev + 8.
constexpr std::optional<int> headForKeycode(unsigned xkb) {
    for (int i = 0; i < kKeys; ++i) if (unsigned(kEvdev[size_t(i)]) + 8 == xkb) return i;
    return std::nullopt;
}
// How hard a held key turns its head against the story. 1 is untouched, 0 is silence, below 0 pulls
// the wrong way. Silence alone usually swaps one sensible word for another, so each head has the
// gentlest measured push that makes about one word in five read as wrong (docs/measurements).
inline constexpr std::array<float, kKeys> kPush{-6, -5, -2, -4, -2, -1, -5, -6, -4, -6, -3, -6,
                                                -3, -5, -8, -8, -8, -8, -5, -3, -8, -5, -4, -6,
                                                -3, -4, -8, -5, -4, -4, -4, -6, -8, -3, -2, -8};
// Which keys are down, and which stay down by choice.
class Hold {
public:
    bool press(int head) {  // false for auto-repeat
        if (down_[size_t(head)]) return false;
        down_.set(size_t(head));
        if (latching) latched_.flip(size_t(head));
        return true;
    }
    void release(int head) { down_.reset(size_t(head)); }
    void releaseAll() { down_.reset(), latched_.reset(); }
    std::bitset<kKeys> quiet() const { return latching ? latched_ : down_ | latched_; }
    bool latching = false;
private:
    std::bitset<kKeys> down_, latched_;
};
}  // namespace lacuna
