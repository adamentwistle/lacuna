// The thirty-six keys, drawn as objects that sink, spring back and rise.
#pragma once
#include <gtk/gtk.h>
#include <array>
#include <cstdint>
#include <functional>
#include <string>
namespace lacuna {
using KeyTouch = std::function<void(int head, bool down)>;
GtkWidget *keysNew(KeyTouch touched);
void keysSetHeld(GtkWidget *keys, uint64_t held);
void keysSetRaised(GtkWidget *keys, const std::array<float, 36> &amount);  // 0 to 1 each
void keysSetPull(GtkWidget *keys, float pull);  // how far apart the two minds are, shown on every held key
void keysReadLegends(GtkWidget *keys);
std::string keysLegend(GtkWidget *keys, int head);
}  // namespace lacuna
