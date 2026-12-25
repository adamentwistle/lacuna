#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <utility>

#include "keys.hpp"
#include "look.hpp"
#include "page.hpp"
#include "sound.hpp"
#include "voice.hpp"

using namespace lacuna;

namespace {
bool dark = false, still = false;

struct App {
    GtkApplication *app{};
    GtkWindow *window{};
    GtkWidget *page{}, *keys{}, *caption{}, *stack{}, *opening{}, *title{};
    GtkCssProvider *css{};
    std::unique_ptr<Voice> voice;
    Sound sound;
    Hold hold;
    uint64_t pointer = 0;  // keys held with the mouse or a finger
    Scene scene;
    Take previous;         // the take that a new story replaced
    unsigned seenStory = 0;
    int selected = -1;
    bool ready = false, broken = false, paused = false, everHeld = false, teach = false, quietEver = false, sounding = true, editing = false;
    std::string answer, openingText, notice, pendingTake, appearance = "system";
    guint askLater = 0, hushLater = 0, noticeLater = 0;
    uint64_t shown = 0;
};
App *self = nullptr;

std::string configPath() { return std::string(g_get_user_config_dir()) + "/lacuna/settings.ini"; }
void loadSettings() {
    g_autoptr(GKeyFile) k = g_key_file_new();
    if (!g_key_file_load_from_file(k, configPath().c_str(), G_KEY_FILE_NONE, nullptr)) return;
    auto flag = [&](const char *name, bool other) { g_autoptr(GError) e = nullptr; const bool v = g_key_file_get_boolean(k, "lacuna", name, &e); return e ? other : v; };
    self->sounding = flag("sound", true);
    self->hold.latching = flag("latch", false);
    self->everHeld = flag("practised", false);
    g_autofree char *a = g_key_file_get_string(k, "lacuna", "appearance", nullptr);
    if (a && (!g_strcmp0(a, "light") || !g_strcmp0(a, "dark"))) self->appearance = a;
}
void saveSettings() {
    g_autoptr(GKeyFile) k = g_key_file_new();
    g_key_file_set_boolean(k, "lacuna", "sound", self->sounding);
    g_key_file_set_boolean(k, "lacuna", "latch", self->hold.latching);
    g_key_file_set_boolean(k, "lacuna", "practised", self->everHeld);
    g_key_file_set_string(k, "lacuna", "appearance", self->appearance.c_str());
    const std::string path = configPath();
    g_mkdir_with_parents(std::filesystem::path(path).parent_path().c_str(), 0700);
    g_autoptr(GError) e = nullptr;
    if (!g_key_file_save_to_file(k, path.c_str(), &e)) g_info("settings not saved: %s", e->message);
}

std::string dataDir() {
    std::error_code ec;
    if (const char *d = g_getenv("LACUNA_DATA")) return d;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
    for (const auto &d : {exe / "../share/lacuna", std::filesystem::path(LACUNA_DATADIR), std::filesystem::path(LACUNA_SOURCE_DATA)})
        if (std::filesystem::exists(d / "stories15M.bin", ec)) return d;
    return exe / "../share/lacuna";
}

uint64_t heldNow() { return self->hold.quiet().to_ullong() | self->pointer; }
bool telling() { return self->ready && !self->paused && !self->scene.over && !self->editing; }

std::string legends(uint64_t mask) {
    std::vector<std::string> all;
    for (int i = 0; i < kKeys; ++i) if (mask >> i & 1) all.push_back(keysLegend(self->keys, i));
    if (all.size() > 6) return std::to_string(all.size()) + " keys";
    std::string s;
    for (size_t i = 0; i < all.size(); ++i) s += (i ? i + 1 == all.size() ? " and " : ", " : "") + all[i];
    return s;
}

void caption() {
    std::string t;
    const uint64_t held = heldNow();
    const auto &w = self->scene.words;
    if (self->broken || self->editing) t = "";
    else if (!self->notice.empty() && !(held && telling())) t = self->notice;
    else if (!self->ready) t = "Waking the storyteller";
    else if (self->selected >= 0 && size_t(self->selected) < w.size()) {
        const Word &d = w[size_t(self->selected)];
        std::string plain = validUtf8(d.text);
        while (plain.size() > 1 && std::string(".,!?;:\"").find(plain.back()) != std::string::npos) plain.pop_back();
        if (plain.size() > 1 && plain.front() == '"') plain.erase(0, 1);
        const std::string word = "“" + plain + "”";
        if (d.altered) t = legends(d.held) + (d.held & (d.held - 1) ? " were held here. " : " was held here. ") + (d.intact.empty() ? "The story would have ended." : "The story wanted “" + d.intact + "”.");
        else if (d.pressed) t = legends(d.pressed) + (d.pressed & (d.pressed - 1) ? " were held here, but the word stood." : " was held here, but the word stood.");
        else if (d.opening) t = word + " is part of the opening line.";
        else if (self->answer.empty()) t = "Asking which keys mattered to " + word;
        else t = self->answer;
    } else if (self->scene.replaying && telling()) t = heldNow() ? "This is a retelling. Your keys work again when it ends." : "Telling this take again";
    else if (held && telling()) t = held & (held - 1) ? legends(held) + " are pulling the story the wrong way." : legends(held) + " is pulling the story the wrong way.";
    else if (self->scene.over) t = "The end. Return tells another story. Arrow keys look back.";
    else if (self->paused) t = "Paused. Space goes on. Arrow keys choose a word.";
    else if (!self->everHeld) t = self->hold.latching ? "Press any letter or digit. Press it again to let go." : "Hold down any letter or digit. Let go and the story recovers.";
    else t = "";
    const bool first = self->ready && !self->everHeld && self->notice.empty();
    if (first) gtk_widget_add_css_class(self->caption, "first"); else gtk_widget_remove_css_class(self->caption, "first");
    if (t != gtk_label_get_text(GTK_LABEL(self->caption))) gtk_label_set_text(GTK_LABEL(self->caption), t.c_str());
}
void say(std::string text) {
    self->notice = std::move(text);
    g_clear_handle_id(&self->noticeLater, g_source_remove);
    self->noticeLater = g_timeout_add_once(6000, [](gpointer) { self->noticeLater = 0, self->notice.clear(), caption(); }, nullptr);
    gtk_accessible_announce(GTK_ACCESSIBLE(self->caption), self->notice.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
    caption();
}

// How far apart the two minds were over the newest word.
float pull() {
    const auto &w = self->scene.words;
    return !w.empty() && w.back().pressed && self->scene.mask ? w.back().strain : 0.f;
}
void sing() {
    const bool on = self->sounding && self->quietEver && telling();
    self->sound.play(self->scene.replaying ? self->scene.mask : heldNow(), on, pull());
    g_clear_handle_id(&self->hushLater, g_source_remove);
    if (!on && self->quietEver) self->hushLater = g_timeout_add_once(3500, [](gpointer) { self->hushLater = 0; self->sound.play(0, false); }, nullptr);
}
void actionState(const char *name, bool on) {
    if (GAction *a = g_action_map_lookup_action(G_ACTION_MAP(self->app), name)) g_simple_action_set_state(G_SIMPLE_ACTION(a), g_variant_new_boolean(on));
}
void enable(const char *name, bool on) {
    if (GAction *a = g_action_map_lookup_action(G_ACTION_MAP(self->app), name)) g_simple_action_set_enabled(G_SIMPLE_ACTION(a), on);
}
void refresh() {
    const bool looking = self->selected >= 0;
    uint64_t held = heldNow();
    if (looking && size_t(self->selected) < self->scene.words.size()) held = self->scene.words[size_t(self->selected)].pressed;
    else if (self->scene.replaying) held = self->scene.mask;
    keysSetPull(self->keys, looking && size_t(self->selected) < self->scene.words.size() ? self->scene.words[size_t(self->selected)].strain : pull());
    if (held != self->shown) keysSetHeld(self->keys, self->shown = held);
    // The keys are only letters while a line is being written.
    gtk_widget_set_opacity(self->keys, self->editing ? .3 : 1);
    gtk_widget_set_sensitive(self->keys, !self->editing);
    enable("rewind", self->ready && (std::any_of(self->scene.take.masks.begin(), self->scene.take.masks.end(), [](uint64_t m) { return m != 0; }) || !self->previous.tokens.empty()));
    enable("save", self->ready && int(self->scene.take.tokens.size()) > self->scene.take.openingTokens);
    enable("again", self->ready && int(self->scene.take.tokens.size()) > self->scene.take.openingTokens);
    enable("pause", self->ready && !self->scene.over);
    for (const char *n : {"new", "opening", "open"}) enable(n, self->ready);
    actionState("pause", self->paused);
    caption();
    sing();
}
void pushKeys() {
    const uint64_t held = heldNow();
    if (self->voice) self->voice->setKeys(telling() ? held : 0);
    if (held && telling() && !self->scene.replaying) {
        self->quietEver = true;
        if (!self->everHeld) self->everHeld = self->teach = true, saveSettings();
    }
    if (!held && self->teach) self->teach = false, say("Space pauses. Arrow keys show which parts chose a word. Return starts again.");
    refresh();
}
void select(int word) {
    self->selected = word;
    self->answer.clear();
    pageSelect(self->page, word);
    keysSetRaised(self->keys, {});
    g_clear_handle_id(&self->askLater, g_source_remove);
    refresh();
    if (word < 0) return;
    const Word &d = self->scene.words[size_t(word)];
    const std::string spoken = validUtf8(d.text) + (d.altered ? ", altered, meant " + d.intact : "");
    gtk_accessible_announce(GTK_ACCESSIBLE(self->page), spoken.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
    if (!d.altered && !d.opening && !d.pressed) self->askLater = g_timeout_add_once(120, [](gpointer) { self->askLater = 0; self->voice->ask(self->selected); }, nullptr);
}
void setPaused(bool on) {
    if (!self->ready || (self->paused == on && self->selected < 0)) return;
    self->paused = on;
    if (!on) select(-1);
    self->voice->setPaused(on);
    pushKeys();
}
void letGo() { self->hold.releaseAll(), self->pointer = 0, pushKeys(); }

void clearForStory() {
    if (int(self->scene.take.tokens.size()) > self->scene.take.openingTokens + 12) self->previous = self->scene.take;
    self->paused = false;
    self->voice->setPaused(false);
    self->notice.clear();  // it was about the story that is leaving
    select(-1);
    letGo();
}
void newStory() {
    if (!self->ready) return;
    clearForStory();
    self->voice->begin(uint64_t(g_random_int()) << 32 | g_random_int(), self->openingText);
}
void closeOpening() {
    self->editing = false;
    gtk_stack_set_visible_child_name(GTK_STACK(self->stack), "story");
    gtk_widget_grab_focus(self->page);
    self->voice->setPaused(self->paused);
    pushKeys();
}
void openOpening() {
    if (!self->ready || self->editing) return;
    letGo();
    select(-1);
    self->editing = true;
    self->voice->setPaused(true);
    gtk_editable_set_text(GTK_EDITABLE(self->opening), self->openingText.c_str());
    gtk_stack_set_visible_child_name(GTK_STACK(self->stack), "opening");
    gtk_widget_grab_focus(self->opening);
    gtk_editable_set_position(GTK_EDITABLE(self->opening), -1);
    refresh();
}

void takeOpened(const std::string &path) {
    g_autofree char *text = nullptr;
    gsize n = 0;
    g_autoptr(GError) e = nullptr;
    std::error_code ec;
    if (std::filesystem::file_size(path, ec) > 1 << 20 && !ec) return say("That file is too large to be a take.");
    if (!g_file_get_contents(path.c_str(), &text, &n, &e)) return say("That file could not be opened.");
    if (!self->ready) { self->pendingTake.assign(text, n); return; }
    if (self->editing) closeOpening();
    self->voice->open(std::string(text, n));
}
GtkFileDialog *takeDialog(const char *title) {
    GtkFileDialog *d = gtk_file_dialog_new();
    gtk_file_dialog_set_title(d, title);
    g_autoptr(GtkFileFilter) f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, "Lacuna takes");
    gtk_file_filter_add_pattern(f, "*.lacuna");
    g_autoptr(GListStore) all = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(all, f);
    gtk_file_dialog_set_filters(d, G_LIST_MODEL(all));
    return d;
}
void openTake() {
    setPaused(true), letGo();
    g_autoptr(GtkFileDialog) d = takeDialog("Open a take");
    gtk_file_dialog_open(d, self->window, nullptr, [](GObject *o, GAsyncResult *r, gpointer) {
        g_autoptr(GFile) f = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(o), r, nullptr);
        if (g_autofree char *p = f ? g_file_get_path(f) : nullptr) takeOpened(p);
    }, nullptr);
}
void saveTake() {
    setPaused(true), letGo();
    g_autoptr(GtkFileDialog) d = takeDialog("Save this take");
    gtk_file_dialog_set_initial_name(d, "story.lacuna");
    gtk_file_dialog_save(d, self->window, nullptr, [](GObject *o, GAsyncResult *r, gpointer) {
        g_autoptr(GFile) f = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(o), r, nullptr);
        if (!f) return;
        const std::string text = self->scene.take.save();
        g_autoptr(GError) e = nullptr;
        if (g_file_replace_contents(f, text.c_str(), text.size(), nullptr, FALSE, G_FILE_CREATE_NONE, nullptr, nullptr, &e)) say("Take saved.");
        else say(std::string("The take was not saved: ") + e->message);
    }, nullptr);
}

// Menus and dialogs are drawn by GTK's own theme, so it has to follow the choice made here.
void applyAppearance() {
    GtkSettings *s = gtk_settings_get_default();
    if (self->appearance == "system") gtk_settings_reset_property(s, "gtk-interface-color-scheme");
    else g_object_set(s, "gtk-interface-color-scheme", self->appearance == "dark" ? GTK_INTERFACE_COLOR_SCHEME_DARK : GTK_INTERFACE_COLOR_SCHEME_LIGHT, nullptr);
}
void dress() {
    GtkSettings *s = gtk_settings_get_default();
    int scheme = 0;
    gboolean motion = TRUE;
    g_object_get(s, "gtk-interface-color-scheme", &scheme, "gtk-enable-animations", &motion, nullptr);
    still = !motion;
    dark = self->appearance == "dark" || (self->appearance == "system" && scheme == GTK_INTERFACE_COLOR_SCHEME_DARK);
    const Look &l = look();
    g_autofree char *page = gdk_rgba_to_string(&l.page), *ink = gdk_rgba_to_string(&l.ink), *soft = gdk_rgba_to_string(&l.soft), *mark = gdk_rgba_to_string(&l.mark), *face = gdk_rgba_to_string(&l.face);
    g_autofree char *sheet = g_strdup_printf(
        "window.lacuna, window.lacuna headerbar { background: %s; color: %s; box-shadow: none; border: none; }"
        "window.lacuna headerbar { min-height: 40px; } window.lacuna.sheet { border: 1px solid alpha(currentColor, .35); }"
        "window.lacuna headerbar button { color: %s; background: transparent; box-shadow: none; border: none; }"
        "window.lacuna headerbar button:hover, window.lacuna headerbar button:checked { background: alpha(%s, .1); }"
        "window.lacuna headerbar button:focus-visible { outline: 2px solid %s; outline-offset: -2px; }"
        ".lacuna-caption { font-family: 'Noto Serif'; font-size: 15px; color: %s; }"
        ".lacuna-caption.first { font-size: 21px; color: %s; }"
        "window.lacuna.wide .lacuna-caption { font-size: 20px; } window.lacuna.wide .lacuna-caption.first { font-size: 27px; }"
        ".lacuna-title { font-family: 'Noto Serif Display'; font-size: 17px; font-weight: 500; }"
        ".lacuna-key { font-family: 'Noto Serif'; font-size: 15px; font-weight: 500; }"
        ".lacuna-prompt { font-family: 'Noto Serif'; font-size: 16px; color: %s; }"
        ".lacuna-opening { font-family: 'Noto Serif Display'; font-size: 34px; color: %s; caret-color: %s; background: transparent; }"
        ".lacuna-opening > placeholder { color: alpha(currentColor, .55); }"
        ".lacuna-opening selection { background: %s; color: %s; }"
        "window.lacuna popover > contents, window.lacuna popover > arrow { background: %s; color: %s; }",
        page, ink, ink, ink, ink, soft, ink, soft, ink, mark, ink, page, face, ink);
    gtk_css_provider_load_from_string(self->css, sheet);
    if (self->window) gtk_widget_queue_draw(GTK_WIDGET(self->window));
    if (self->page) gtk_widget_queue_draw(self->page);
    if (self->keys) for (GtkWidget *k = gtk_widget_get_first_child(self->keys); k; k = gtk_widget_get_next_sibling(k)) gtk_widget_queue_draw(k);
}

gboolean keyDown(GtkEventControllerKey *, guint value, guint code, GdkModifierType mods, gpointer) {
    if (self->editing) {
        if (value != GDK_KEY_Escape) return FALSE;
        closeOpening();
        return TRUE;
    }
    if (mods & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK)) return FALSE;
    GtkWidget *focus = gtk_window_get_focus(self->window);
    const bool onButton = focus && gtk_widget_get_ancestor(focus, GTK_TYPE_MENU_BUTTON);
    if (onButton && (value == GDK_KEY_space || value == GDK_KEY_Return || value == GDK_KEY_Escape || value == GDK_KEY_Down || value == GDK_KEY_Up)) return FALSE;
    if (auto h = headForKeycode(code)) {
        if (!self->ready) return TRUE;
        if (self->hold.press(*h)) {
            // Touching the instrument picks the story up again.
            if (self->paused && !self->scene.over) setPaused(false);
            pushKeys();
        }
        return TRUE;
    }
    const int n = int(self->scene.words.size()), at = self->selected;
    auto look = [&](int to) { if (n && self->ready) { if (!self->scene.over) setPaused(true); select(std::clamp(to, 0, n - 1)); } };
    switch (value) {
    case GDK_KEY_space: if (!self->scene.over) setPaused(!self->paused); return TRUE;
    case GDK_KEY_Return: case GDK_KEY_KP_Enter: newStory(); return TRUE;
    case GDK_KEY_Left: look(at < 0 ? n - 1 : at - 1); return TRUE;
    case GDK_KEY_Right: look(at < 0 ? n - 1 : at + 1); return TRUE;
    case GDK_KEY_Up: look(at < 0 ? n - 1 : pageNeighbour(self->page, at, -1)); return TRUE;
    case GDK_KEY_Down: look(at < 0 ? n - 1 : pageNeighbour(self->page, at, 1)); return TRUE;
    case GDK_KEY_Home: look(0); return TRUE;
    case GDK_KEY_End: look(n - 1); return TRUE;
    case GDK_KEY_Escape:
        if (at >= 0) select(-1);
        else if (heldNow()) letGo();
        else if (gtk_window_is_fullscreen(self->window)) gtk_window_unfullscreen(self->window);
        return TRUE;
    }
    return FALSE;
}
void keyUp(GtkEventControllerKey *, guint, guint code, GdkModifierType, gpointer) {
    if (auto h = headForKeycode(code)) self->hold.release(*h), pushKeys();
}

void onScene(const Scene &s) {
    if (s.story != self->seenStory) self->seenStory = s.story, self->selected = -1, self->answer.clear(), keysSetRaised(self->keys, {});
    const bool ended = s.over && !self->scene.over;
    const bool wasReplay = self->scene.replaying && !s.replaying;
    self->scene = s;
    pageSetScene(self->page, s);
    if (wasReplay || ended) {
        // A take stops where it was saved, so that it can be looked at before it goes on.
        if (wasReplay && !s.over) setPaused(true);
        pushKeys();
    } else refresh();
    if (!s.words.empty()) {
        // Speak whole sentences, not every word.
        const Word &w = s.words.back();
        if (!w.text.empty() && std::string(".!?").find(w.text.back()) != std::string::npos) {
            size_t from = s.words.size() - 1;
            while (from > 0 && (s.words[from - 1].text.empty() || std::string(".!?").find(s.words[from - 1].text.back()) == std::string::npos)) --from;
            std::string line;
            for (; from < s.words.size(); ++from) line += validUtf8(s.words[from].text) + " ";
            gtk_accessible_announce(GTK_ACCESSIBLE(self->page), line.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_LOW);
        }
    }
}
void onAnswer(int word, const std::array<float, kKeys> &nats) {
    if (word != self->selected) return;
    const float most = *std::max_element(nats.begin(), nats.end());
    std::array<float, kKeys> up{};
    // Below a twentieth of a nat nothing really carried the word, so nothing rises.
    if (most > .05f) for (size_t i = 0; i < up.size(); ++i) up[i] = nats[i] > most * .25f ? nats[i] / most : 0.f;
    keysSetRaised(self->keys, up);
    std::vector<int> order;
    for (int i = 0; i < kKeys; ++i) if (up[size_t(i)] > 0) order.push_back(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return nats[size_t(a)] > nats[size_t(b)]; });
    std::string t = order.empty() ? "No single part mattered much to this word." : "Mattered most: ";
    for (size_t i = 0; i < std::min<size_t>(3, order.size()); ++i) t += (i ? ", " : "") + keysLegend(self->keys, order[i]);
    self->answer = order.empty() ? t : order.size() == 1 ? "The raised key mattered most to this word." : "The raised keys mattered most to this word.";
    caption();
    gtk_accessible_announce(GTK_ACCESSIBLE(self->keys), t.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
}

void wake() {
    Voice::Listener l;
    l.ready = [] {
        self->ready = true;
        if (!self->pendingTake.empty()) self->voice->open(std::exchange(self->pendingTake, {}));
        else newStory();
        refresh();
    };
    l.failed = [](std::string why) {
        self->broken = true;
        gtk_label_set_text(GTK_LABEL(gtk_stack_get_child_by_name(GTK_STACK(self->stack), "broken") ? self->title : self->caption), (why + "\nLacuna needs stories15M.bin and tokenizer.bin in this folder:\n" + std::filesystem::path(dataDir()).lexically_normal().string() + "\nREADME.md says where to get them.").c_str());
        gtk_stack_set_visible_child_name(GTK_STACK(self->stack), "broken");
        gtk_widget_set_visible(self->keys, FALSE);
        refresh();
    };
    l.scene = onScene;
    l.answer = onAnswer;
    l.takeRefused = [](std::string why) { say(why); if (self->scene.take.tokens.empty()) newStory(); };
    self->broken = self->ready = false;
    gtk_widget_set_visible(self->keys, TRUE);
    gtk_stack_set_visible_child_name(GTK_STACK(self->stack), "story");
    self->voice = std::make_unique<Voice>(dataDir(), std::move(l));
    refresh();
}

GMenuModel *menu() {
    GMenu *all = g_menu_new();
    auto section = [&](std::initializer_list<std::pair<const char *, const char *>> items) {
        g_autoptr(GMenu) m = g_menu_new();
        for (auto [label, action] : items) g_menu_append(m, label, action);
        g_menu_append_section(all, nullptr, G_MENU_MODEL(m));
    };
    section({{"New Story", "app.new"}, {"Opening Line…", "app.opening"}});
    section({{"Pause", "app.pause"}, {"Take Back Last Hold", "app.rewind"}, {"Tell Again", "app.again"}});
    section({{"Open Take…", "app.open"}, {"Save Take…", "app.save"}});
    section({{"Keys Stay Down", "app.latch"}, {"Sound", "app.sound"}, {"Full Screen", "app.fullscreen"}});
    g_autoptr(GMenu) looks = g_menu_new();
    g_menu_append(looks, "Follow System", "app.appearance::system");
    g_menu_append(looks, "Light", "app.appearance::light");
    g_menu_append(looks, "Dark", "app.appearance::dark");
    g_autoptr(GMenu) last = g_menu_new();
    g_menu_append_submenu(last, "Appearance", G_MENU_MODEL(looks));
    g_menu_append(last, "Keyboard Shortcuts", "app.shortcuts");
    g_menu_append(last, "About Lacuna", "app.about");
    g_menu_append(last, "Quit", "app.quit");
    g_menu_append_section(all, nullptr, G_MENU_MODEL(last));
    return G_MENU_MODEL(all);
}

// A small window over the main one. Escape closes it.
GtkWidget *sheet(const char *title, GtkWidget *child) {
    letGo();
    GtkWidget *w = gtk_window_new(), *bar = gtk_header_bar_new(), *name = gtk_label_new(title);
    gtk_window_set_title(GTK_WINDOW(w), title);
    gtk_window_set_transient_for(GTK_WINDOW(w), self->window);
    gtk_window_set_modal(GTK_WINDOW(w), TRUE);
    gtk_window_set_resizable(GTK_WINDOW(w), FALSE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(w), TRUE);
    gtk_widget_add_css_class(w, "lacuna"), gtk_widget_add_css_class(w, "sheet");
    gtk_widget_add_css_class(name, "lacuna-title");
    gtk_header_bar_set_title_widget(GTK_HEADER_BAR(bar), name);
    gtk_window_set_titlebar(GTK_WINDOW(w), bar);
    for (auto set : {gtk_widget_set_margin_start, gtk_widget_set_margin_end, gtk_widget_set_margin_bottom}) set(child, 32);
    gtk_widget_set_margin_top(child, 16);
    gtk_window_set_child(GTK_WINDOW(w), child);
    GtkEventController *k = gtk_event_controller_key_new();
    g_signal_connect(k, "key-pressed", G_CALLBACK((+[](GtkEventControllerKey *, guint v, guint, GdkModifierType, gpointer win) -> gboolean {
        if (v != GDK_KEY_Escape) return FALSE;
        gtk_window_close(GTK_WINDOW(win));
        return TRUE;
    })), w);
    gtk_widget_add_controller(w, k);
    gtk_window_present(GTK_WINDOW(w));
    return w;
}
void shortcuts() {
    static GtkWidget *w = nullptr;
    if (w) return gtk_window_present(GTK_WINDOW(w));
    GtkWidget *g = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(g), 32), gtk_grid_set_row_spacing(GTK_GRID(g), 9);
    int row = 0;
    for (auto [k, what] : {std::pair{"A to Z, 0 to 9", "Hold to push one part of the mind the wrong way"}, {"Space", "Pause or go on"}, {"Return", "New story"}, {"Arrow keys", "Choose a word and see which keys mattered to it"},
                           {"Escape", "Let go of the word or the keys"}, {"Ctrl+Z", "Take back the last hold"}, {"Ctrl+R", "Tell this take again"}, {"Ctrl+L", "Opening line"}, {"Ctrl+O, Ctrl+S", "Open or save a take"},
                           {"Ctrl+K", "Keys stay down until pressed again"}, {"Ctrl+M", "Sound on or off"}, {"F11", "Full screen"}, {"Ctrl+Q", "Quit"}}) {
        GtkWidget *a = gtk_label_new(k), *b = gtk_label_new(what);
        gtk_label_set_xalign(GTK_LABEL(a), 1), gtk_label_set_xalign(GTK_LABEL(b), 0);
        gtk_widget_add_css_class(b, "lacuna-caption"), gtk_widget_add_css_class(a, "lacuna-key");
        gtk_grid_attach(GTK_GRID(g), a, 0, row, 1, 1), gtk_grid_attach(GTK_GRID(g), b, 1, row++, 1, 1);
    }
    w = sheet("Keyboard Shortcuts", g);
    g_object_add_weak_pointer(G_OBJECT(w), reinterpret_cast<gpointer *>(&w));
}
void about() {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12), *icon = gtk_image_new_from_icon_name("io.github.lacuna.Lacuna"), *name = gtk_label_new("Lacuna");
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 112);
    gtk_widget_add_css_class(name, "lacuna-opening");
    gtk_box_append(GTK_BOX(box), icon), gtk_box_append(GTK_BOX(box), name);
    for (const char *text : {"Version " LACUNA_VERSION, "A tiny storyteller with 36 parts to its mind, one under each letter and digit. Everything happens on this computer.",
                             "Story model: stories15M by Andrej Karpathy.\nType: Noto Serif, under the SIL Open Font License."}) {
        GtkWidget *l = gtk_label_new(text);
        gtk_label_set_wrap(GTK_LABEL(l), TRUE), gtk_label_set_max_width_chars(GTK_LABEL(l), 46), gtk_label_set_justify(GTK_LABEL(l), GTK_JUSTIFY_CENTER);
        gtk_widget_add_css_class(l, "lacuna-caption");
        gtk_box_append(GTK_BOX(box), l);
    }
    sheet("About Lacuna", box);
}

void actions() {
    auto add = [](const char *name, void (*f)(), std::initializer_list<const char *> keys) {
        GSimpleAction *a = g_simple_action_new(name, nullptr);
        g_signal_connect(a, "activate", G_CALLBACK((+[](GSimpleAction *, GVariant *, gpointer fn) { reinterpret_cast<void (*)()>(fn)(); })), reinterpret_cast<gpointer>(f));
        g_action_map_add_action(G_ACTION_MAP(self->app), G_ACTION(a));
        std::vector<const char *> k(keys);
        k.push_back(nullptr);
        gtk_application_set_accels_for_action(self->app, (std::string("app.") + name).c_str(), k.data());
    };
    auto toggle = [](const char *name, bool on, void (*f)(bool), const char *key) {
        GSimpleAction *a = g_simple_action_new_stateful(name, nullptr, g_variant_new_boolean(on));
        g_signal_connect(a, "change-state", G_CALLBACK((+[](GSimpleAction *act, GVariant *v, gpointer fn) {
            g_simple_action_set_state(act, v);
            reinterpret_cast<void (*)(bool)>(fn)(g_variant_get_boolean(v));
        })), reinterpret_cast<gpointer>(f));
        g_action_map_add_action(G_ACTION_MAP(self->app), G_ACTION(a));
        const char *k[] = {key, nullptr};
        if (key) gtk_application_set_accels_for_action(self->app, (std::string("app.") + name).c_str(), k);
    };
    add("new", newStory, {"<Control>n"});
    add("opening", openOpening, {"<Control>l"});
    add("rewind", [] {
        if (self->editing) closeOpening();
        const auto &m = self->scene.take.masks;
        if (std::any_of(m.begin(), m.end(), [](uint64_t k) { return k != 0; })) {
            select(-1), letGo(), self->voice->rewind(), setPaused(false), say("Taken back to before your last hold.");
        } else if (!self->previous.tokens.empty()) {
            const Take t = self->previous;
            clearForStory();
            self->voice->restore(t), setPaused(true), say("Your earlier story is back, and paused. Space goes on.");
        }
    }, {"<Control>z"});
    add("again", [] { const Take t = self->scene.take, keep = self->previous; clearForStory(); self->previous = keep; self->voice->begin(t); }, {"<Control>r"});
    add("open", openTake, {"<Control>o"});
    add("save", saveTake, {"<Control>s"});
    add("shortcuts", shortcuts, {"<Control>question", "F1"});
    add("about", about, {});
    add("quit", [] { gtk_window_close(self->window); }, {"<Control>q"});
    toggle("pause", false, [](bool on) { setPaused(on); }, nullptr);
    toggle("latch", self->hold.latching, [](bool on) { self->hold.latching = on, letGo(), saveSettings(), say(on ? "Keys now stay down until you press them again." : "Keys now let go when you do."); }, "<Control>k");
    toggle("sound", self->sounding, [](bool on) { self->sounding = on, saveSettings(), sing(), say(self->sound.failed() ? "No sound is available right now." : on ? "Sound on." : "Sound off."); }, "<Control>m");
    toggle("fullscreen", false, [](bool on) { on ? gtk_window_fullscreen(self->window) : gtk_window_unfullscreen(self->window); }, "F11");
    GSimpleAction *a = g_simple_action_new_stateful("appearance", G_VARIANT_TYPE_STRING, g_variant_new_string(self->appearance.c_str()));
    g_signal_connect(a, "change-state", G_CALLBACK((+[](GSimpleAction *act, GVariant *v, gpointer) { g_simple_action_set_state(act, v), self->appearance = g_variant_get_string(v, nullptr), saveSettings(), applyAppearance(), dress(); })), nullptr);
    g_action_map_add_action(G_ACTION_MAP(self->app), G_ACTION(a));
}

void build() {
    self->css = gtk_css_provider_new();
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(self->css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    // The icon is found beside the program too, so it shows without a system-wide install.
    std::error_code ec;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
    for (const auto &d : {exe / "../share/icons", std::filesystem::path(LACUNA_SOURCE_DATA) / "../packaging"})
        gtk_icon_theme_add_search_path(gtk_icon_theme_get_for_display(gdk_display_get_default()), d.c_str());
    actions();
    auto *w = gtk_application_window_new(self->app);
    self->window = GTK_WINDOW(w);
    gtk_widget_add_css_class(w, "lacuna");
    gtk_window_set_title(self->window, "Lacuna");
    gtk_window_set_icon_name(self->window, "io.github.lacuna.Lacuna");
    gtk_window_set_default_size(self->window, 1040, 780);
    GtkWidget *bar = gtk_header_bar_new(), *name = gtk_label_new("Lacuna"), *button = gtk_menu_button_new();
    gtk_widget_add_css_class(name, "lacuna-title");
    gtk_header_bar_set_title_widget(GTK_HEADER_BAR(bar), name);
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(button), "open-menu-symbolic");
    gtk_menu_button_set_primary(GTK_MENU_BUTTON(button), TRUE);
    gtk_widget_set_tooltip_text(button, "Menu (F10)");
    gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, "Menu", -1);
    g_autoptr(GMenuModel) m = menu();
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(button), m);
    if (GtkPopover *pop = gtk_menu_button_get_popover(GTK_MENU_BUTTON(button))) {
        g_signal_connect(pop, "show", G_CALLBACK((+[] { letGo(); })), nullptr);
        // Back to the instrument, or the arrow keys would belong to the button.
        g_signal_connect(pop, "closed", G_CALLBACK((+[] { g_idle_add_once([](gpointer) { if (!self->editing) gtk_widget_grab_focus(self->page); }, nullptr); })), nullptr);
    }
    gtk_header_bar_pack_end(GTK_HEADER_BAR(bar), button);
    gtk_window_set_titlebar(self->window, bar);

    self->page = pageNew([](int word) { if (self->ready) { if (!self->scene.over) setPaused(true); select(word == self->selected ? -1 : word); } });
    gtk_widget_set_focusable(self->page, TRUE);
    gtk_widget_set_vexpand(self->page, TRUE);
    self->keys = keysNew([](int head, bool down) {
        if (!self->ready || self->editing) return;
        const uint64_t bit = 1ull << head;
        if (self->hold.latching) { if (down) self->hold.press(head), self->hold.release(head); }
        else self->pointer = down ? self->pointer | bit : self->pointer & ~bit;
        if (down && self->paused && !self->scene.over) setPaused(false);
        pushKeys();
    });
    self->caption = gtk_label_new("");
    gtk_widget_set_margin_start(self->caption, 16), gtk_widget_set_margin_end(self->caption, 16);
    gtk_widget_add_css_class(self->caption, "lacuna-caption");
    gtk_label_set_wrap(GTK_LABEL(self->caption), TRUE);
    gtk_label_set_justify(GTK_LABEL(self->caption), GTK_JUSTIFY_CENTER);
    gtk_label_set_lines(GTK_LABEL(self->caption), 2);
    gtk_label_set_ellipsize(GTK_LABEL(self->caption), PANGO_ELLIPSIZE_END);
    gtk_widget_set_size_request(self->caption, -1, 44);

    GtkWidget *edit = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14), *prompt = gtk_label_new("Begin every story with"), *hint = gtk_label_new("Return begins. Escape goes back. Leave it empty for a surprise.");
    self->opening = gtk_text_new();
    gtk_text_set_max_length(GTK_TEXT(self->opening), 200);
    gtk_text_set_placeholder_text(GTK_TEXT(self->opening), "Once upon a time");
    gtk_widget_add_css_class(self->opening, "lacuna-opening");
    gtk_accessible_update_property(GTK_ACCESSIBLE(self->opening), GTK_ACCESSIBLE_PROPERTY_LABEL, "Opening line", -1);
    for (GtkWidget *l : {prompt, hint}) gtk_widget_add_css_class(l, "lacuna-prompt"), gtk_label_set_xalign(GTK_LABEL(l), 0), gtk_label_set_wrap(GTK_LABEL(l), TRUE);
    for (GtkWidget *c : {prompt, self->opening, hint}) gtk_box_append(GTK_BOX(edit), c);
    gtk_widget_set_valign(edit, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_start(edit, 48), gtk_widget_set_margin_end(edit, 48);
    g_signal_connect(self->opening, "activate", G_CALLBACK((+[](GtkText *t, gpointer) {
        g_autofree char *line = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(t))));
        self->openingText = line;
        closeOpening();
        newStory();
    })), nullptr);

    GtkWidget *broken = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16), *lost = gtk_label_new("The storyteller is missing"), *retry = gtk_button_new_with_label("Try Again");
    self->title = gtk_label_new("");
    gtk_widget_add_css_class(lost, "lacuna-opening"), gtk_widget_add_css_class(self->title, "lacuna-prompt");
    for (GtkWidget *l : {lost, self->title}) gtk_label_set_wrap(GTK_LABEL(l), TRUE), gtk_label_set_justify(GTK_LABEL(l), GTK_JUSTIFY_CENTER);
    gtk_widget_set_halign(retry, GTK_ALIGN_CENTER);
    g_signal_connect(retry, "clicked", G_CALLBACK((+[](GtkButton *, gpointer) { wake(); })), nullptr);
    for (GtkWidget *c : {lost, self->title, retry}) gtk_box_append(GTK_BOX(broken), c);
    gtk_widget_set_valign(broken, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_start(broken, 40), gtk_widget_set_margin_end(broken, 40);

    self->stack = gtk_stack_new();
    gtk_stack_set_hhomogeneous(GTK_STACK(self->stack), FALSE), gtk_stack_set_vhomogeneous(GTK_STACK(self->stack), FALSE);
    gtk_stack_add_named(GTK_STACK(self->stack), self->page, "story");
    gtk_stack_add_named(GTK_STACK(self->stack), edit, "opening");
    gtk_stack_add_named(GTK_STACK(self->stack), broken, "broken");
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(box), self->stack);
    gtk_box_append(GTK_BOX(box), self->caption);
    gtk_box_append(GTK_BOX(box), self->keys);
    gtk_widget_set_margin_bottom(self->keys, 22), gtk_widget_set_margin_start(self->keys, 16), gtk_widget_set_margin_end(self->keys, 16);
    gtk_window_set_child(self->window, box);
    // Small print grows on a very large window.
    g_signal_connect(w, "realize", G_CALLBACK((+[](GtkWidget *win, gpointer) {
        g_signal_connect(gtk_native_get_surface(GTK_NATIVE(win)), "layout", G_CALLBACK((+[](GdkSurface *, int width, int, gpointer window) {
            // Changing style in the middle of a layout is not allowed, so do it just after.
            static bool now = false;
            if (now == (width > 1700)) return;
            now = width > 1700;
            g_idle_add_once([](gpointer x) { now ? gtk_widget_add_css_class(GTK_WIDGET(x), "wide") : gtk_widget_remove_css_class(GTK_WIDGET(x), "wide"); }, window);
        })), win);
    })), nullptr);

    GtkEventController *k = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(k, GTK_PHASE_CAPTURE);
    g_signal_connect(k, "key-pressed", G_CALLBACK(keyDown), nullptr);
    g_signal_connect(k, "key-released", G_CALLBACK(keyUp), nullptr);
    gtk_widget_add_controller(w, k);
    g_signal_connect(w, "notify::is-active", G_CALLBACK((+[](GtkWindow *win, GParamSpec *, gpointer) {
        if (!gtk_window_is_active(win)) letGo();
        else keysReadLegends(self->keys);
    })), nullptr);
    g_signal_connect(w, "notify::fullscreened", G_CALLBACK((+[](GtkWindow *win, GParamSpec *, gpointer) { actionState("fullscreen", gtk_window_is_fullscreen(win)); })), nullptr);
    if (GdkSeat *seat = gdk_display_get_default_seat(gdk_display_get_default()))
        if (GdkDevice *kb = gdk_seat_get_keyboard(seat)) {
            g_signal_connect(kb, "notify::active-layout-index", G_CALLBACK((+[] { keysReadLegends(self->keys); })), nullptr);
            g_signal_connect(kb, "notify::layout-names", G_CALLBACK((+[] { keysReadLegends(self->keys); })), nullptr);
        }
    GtkSettings *s = gtk_settings_get_default();
    for (const char *p : {"notify::gtk-interface-color-scheme", "notify::gtk-enable-animations"})
        g_signal_connect(s, p, G_CALLBACK((+[] { dress(); })), nullptr);
    applyAppearance();
    dress();
    gtk_widget_grab_focus(self->page);
    gtk_window_present(self->window);
    wake();
}
}  // namespace

namespace lacuna {
const Look &look() { return dark ? kDark : kLight; }
bool stillness() { return still; }
}  // namespace lacuna

// Adds the bundled type for this process only.
void loadFonts() {
    std::error_code ec;
    for (const auto &f : std::filesystem::directory_iterator(dataDir() + "/fonts", ec))
        if (f.path().extension() == ".ttf") pango_font_map_add_font_file(pango_cairo_font_map_get_default(), f.path().c_str(), nullptr);
}

int main(int argc, char **argv) {
    g_set_prgname("io.github.lacuna.Lacuna");
    App app;
    self = &app;
    loadSettings();
    loadFonts();
    app.app = gtk_application_new("io.github.lacuna.Lacuna", GApplicationFlags(G_APPLICATION_HANDLES_OPEN | G_APPLICATION_NON_UNIQUE));
    g_signal_connect(app.app, "activate", G_CALLBACK((+[] { if (!self->window) build(); else gtk_window_present(self->window); })), nullptr);
    g_signal_connect(app.app, "open", G_CALLBACK((+[](GApplication *, GFile **files, int, const char *, gpointer) {
        if (!self->window) build();
        if (g_autofree char *p = g_file_get_path(files[0])) takeOpened(p);
    })), nullptr);
    g_signal_connect(app.app, "shutdown", G_CALLBACK((+[] {
        for (guint *id : {&self->askLater, &self->hushLater, &self->noticeLater}) g_clear_handle_id(id, g_source_remove);
        self->voice.reset();
    })), nullptr);
    const int status = g_application_run(G_APPLICATION(app.app), argc, argv);
    g_clear_object(&app.css);
    g_object_unref(app.app);
    return status;
}
