#include "keymap.hpp"
#include <gtest/gtest.h>
#include <set>
using namespace lacuna;
TEST(KeyMap, ThirtySixDistinctKeysInColumnOrder) {
    EXPECT_EQ(std::set<int>(kEvdev.begin(), kEvdev.end()).size(), 36u);
    EXPECT_EQ(headForKeycode(10), 0);   // 1
    EXPECT_EQ(headForKeycode(24), 1);   // Q
    EXPECT_EQ(headForKeycode(52), 3);   // Z
    EXPECT_EQ(headForKeycode(33), 35);  // P
    for (unsigned k : {9u, 65u, 36u, 37u, 50u, 0u}) EXPECT_FALSE(headForKeycode(k));  // Esc Space Return Ctrl Shift
}
TEST(Hold, ReleaseRepeatAndFocusLoss) {
    Hold h;
    EXPECT_TRUE(h.press(3)); EXPECT_FALSE(h.press(3)); h.press(9);
    EXPECT_EQ(h.quiet().count(), 2u);
    h.release(3); EXPECT_FALSE(h.quiet()[3]);
    h.releaseAll(); EXPECT_TRUE(h.quiet().none());
}
TEST(Hold, LatchTogglesAndStays) {
    Hold h; h.latching = true;
    h.press(5); h.release(5); EXPECT_TRUE(h.quiet()[5]);
    h.press(5); EXPECT_FALSE(h.quiet()[5]); h.release(5); EXPECT_FALSE(h.quiet()[5]);
}
