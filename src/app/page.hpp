// The story as a scholar would set it: large type, with the intact word beneath each altered one.
#pragma once
#include <gtk/gtk.h>
#include <functional>
#include "voice.hpp"
namespace lacuna {
GtkWidget *pageNew(std::function<void(int word)> chosen);
void pageSetScene(GtkWidget *page, const Scene &scene);
void pageSelect(GtkWidget *page, int word);  // -1 for none
int pageNeighbour(GtkWidget *page, int word, int lines);  // nearest word some lines away
}  // namespace lacuna
