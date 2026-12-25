#include "keys.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "keymap.hpp"
#include "look.hpp"

using namespace lacuna;

struct LacunaKey {
    GtkWidget parent;
    int head;
    char *legend;
    Spring *press;
    bool held;
};
struct LacunaKeyClass { GtkWidgetClass parent; };
G_DEFINE_TYPE(LacunaKey, lacuna_key, GTK_TYPE_WIDGET)

struct LacunaKeys {
    GtkWidget parent;
    GtkWidget *key[36];
    KeyTouch *touched;
    guint tick;
    gint64 last;
    Spring *pull;
};
struct LacunaKeysClass { GtkWidgetClass parent; };
G_DEFINE_TYPE(LacunaKeys, lacuna_keys, GTK_TYPE_WIDGET)

namespace {
constexpr float kOffset[4] = {0.f, .5f, .75f, 1.25f};
constexpr float kAcross = 10.5f;
struct Place { int row, column; };
Place place(int head) {
    // Columns 1 to 7 hold four keys; the last three run out of letters.
    int column = 0, left = head;
    constexpr int size[10] = {4, 4, 4, 4, 4, 4, 4, 3, 3, 2};
    while (left >= size[column]) left -= size[column++];
    return {left, column};
}
void rounded(GtkSnapshot *s, float x, float y, float w, float h, float r, const GdkRGBA &c) {
    GskRoundedRect box;
    const graphene_rect_t b = GRAPHENE_RECT_INIT(x, y, w, h);
    gsk_rounded_rect_init_from_rect(&box, &b, r);
    gtk_snapshot_push_rounded_clip(s, &box);
    gtk_snapshot_append_color(s, &c, &b);
    gtk_snapshot_pop(s);
}
gboolean keysTick(GtkWidget *w, GdkFrameClock *clock, gpointer) {
    auto *self = reinterpret_cast<LacunaKeys *>(w);
    const gint64 now = gdk_frame_clock_get_frame_time(clock);
    const float dt = self->last ? std::min(.05f, float(now - self->last) / 1e6f) : .016f;
    self->last = now;
    bool moving = false;
    for (GtkWidget *k : self->key) {
        Spring &p = *reinterpret_cast<LacunaKey *>(k)->press;
        if (p.at == p.goal && p.speed == 0) continue;
        // Down is a finger, up is only the spring.
        moving |= p.goal > .5f ? p.step(dt, 2600, 90) : p.step(dt, 900, 38);
        gtk_widget_queue_draw(k);
    }
    if (Spring &pull = *self->pull; pull.at != pull.goal || pull.speed != 0) {
        moving |= pull.step(dt, 260, 32);
        for (GtkWidget *k : self->key) if (reinterpret_cast<LacunaKey *>(k)->held) gtk_widget_queue_draw(k);
    }
    if (moving) return G_SOURCE_CONTINUE;
    self->tick = 0;
    return G_SOURCE_REMOVE;
}
void animate(LacunaKeys *self) {
    if (self->tick) return;
    self->last = 0;
    self->tick = gtk_widget_add_tick_callback(GTK_WIDGET(self), keysTick, nullptr, nullptr);
}
void describe(LacunaKey *k) {
    g_autofree char *label = g_strdup_printf("%s, stage %d, part %d", k->legend, k->head / 6 + 1, k->head % 6 + 1);
    gtk_accessible_update_property(GTK_ACCESSIBLE(k), GTK_ACCESSIBLE_PROPERTY_LABEL, label, -1);
}
}  // namespace

static void lacuna_key_snapshot(GtkWidget *w, GtkSnapshot *s) {
    auto *k = reinterpret_cast<LacunaKey *>(w);
    const Look &l = look();
    const float size = float(std::min(gtk_widget_get_width(w), gtk_widget_get_height(w)));
    const float travel = std::round(size * .13f), cap = size - travel, r = std::max(2.f, size * .07f);
    const float p = k->press->at, y = travel * std::clamp(.45f + .55f * p, -.05f, 1.f);
    const float raised = std::clamp(-p, 0.f, 1.f), sunk = std::clamp(p, 0.f, 1.f);
    const float top = raised > 0 ? travel * .45f * (1 - raised) : y;
    // Shades keep clear of the middle greys, where no legend reads well.
    float shade = std::clamp(raised, 0.f, 1.f);
    for (int n = 0; n < 2; ++n) shade = shade * shade * (3 - 2 * shade);
    const GdkRGBA plain = mix(l.face, l.ink, shade), face = mix(plain, l.mark, k->held ? sunk : sunk * .6f);
    const GdkRGBA text = mix(contrast(plain, l.ink) >= contrast(plain, l.page) ? l.ink : l.page, l.onMark, k->held ? sunk : 0);
    rounded(s, 0, top + 1, size, size - top - 1, r, mix(l.side, l.mark, sunk * .35f));
    rounded(s, 0, top, size, cap, r, face);
    PangoLayout *t = gtk_widget_create_pango_layout(w, k->legend);
    PangoFontDescription *f = pango_font_description_from_string("Noto Serif Medium");
    pango_font_description_set_absolute_size(f, double(size) * .29 * PANGO_SCALE);
    pango_layout_set_font_description(t, f);
    const graphene_point_t at = GRAPHENE_POINT_INIT(std::round(size * .16f), std::round(top + size * .07f));
    gtk_snapshot_save(s);
    gtk_snapshot_translate(s, &at);
    gtk_snapshot_append_layout(s, t, &text);
    gtk_snapshot_restore(s);
    pango_font_description_free(f);
    g_object_unref(t);
    // The measured pull, as a line along the foot of the key: none when the minds agree, full when they share nothing.
    if (k->held && sunk > .2f)
        if (auto *all = reinterpret_cast<LacunaKeys *>(gtk_widget_get_parent(w))) {
            const float thick = std::max(2.f, std::round(size * .055f)), inset = size * .14f;
            const graphene_rect_t line = GRAPHENE_RECT_INIT(inset, top + cap - thick * 2.f, (size - 2 * inset) * std::clamp(all->pull->at, 0.f, 1.f), thick);
            gtk_snapshot_append_color(s, &text, &line);
        }
}
static void lacuna_key_finalize(GObject *o) {
    auto *k = reinterpret_cast<LacunaKey *>(o);
    g_free(k->legend);
    delete k->press;
    G_OBJECT_CLASS(lacuna_key_parent_class)->finalize(o);
}
static void lacuna_key_class_init(LacunaKeyClass *c) {
    GTK_WIDGET_CLASS(c)->snapshot = lacuna_key_snapshot;
    G_OBJECT_CLASS(c)->finalize = lacuna_key_finalize;
    gtk_widget_class_set_accessible_role(GTK_WIDGET_CLASS(c), GTK_ACCESSIBLE_ROLE_TOGGLE_BUTTON);
}
static void lacuna_key_init(LacunaKey *k) { k->press = new Spring; k->legend = g_strdup(""); }

static void lacuna_keys_measure(GtkWidget *, GtkOrientation o, int across, int *min, int *natural, int *, int *) {
    if (o == GTK_ORIENTATION_HORIZONTAL) *min = 200, *natural = 660;
    else {
        // Comfortable at any width, larger only when there is a wall of space.
        const float wide = float(std::max(across, 0)), most = 62.f + std::max(0.f, wide - 1400.f) * .035f;
        *min = 16 * 4;
        *natural = across > 0 ? int(std::clamp(wide / kAcross, 16.f, most)) * 4 : 62 * 4;
    }
}
static void lacuna_keys_allocate(GtkWidget *w, int width, int height, int) {
    auto *self = reinterpret_cast<LacunaKeys *>(w);
    const float unit = std::floor(std::min(float(width) / kAcross, float(height) / 4.f));
    const float left = std::round((float(width) - unit * kAcross) / 2.f);
    const int gap = std::max(2, int(unit * .08f)), size = int(unit) - gap;
    for (int i = 0; i < 36; ++i) {
        const Place p = place(i);
        const graphene_point_t at = GRAPHENE_POINT_INIT(left + std::round((float(p.column) + kOffset[p.row]) * unit), float(p.row) * unit);
        int m, n;
        gtk_widget_measure(self->key[i], GTK_ORIENTATION_HORIZONTAL, -1, &m, &n, nullptr, nullptr);
        gtk_widget_allocate(self->key[i], size, size, -1, gsk_transform_translate(nullptr, &at));
    }
}
static GtkSizeRequestMode lacuna_keys_mode(GtkWidget *) { return GTK_SIZE_REQUEST_HEIGHT_FOR_WIDTH; }
static void lacuna_keys_dispose(GObject *o) {
    auto *self = reinterpret_cast<LacunaKeys *>(o);
    for (GtkWidget *&k : self->key) g_clear_pointer(&k, gtk_widget_unparent);
    delete std::exchange(self->touched, nullptr);
    delete std::exchange(self->pull, nullptr);
    G_OBJECT_CLASS(lacuna_keys_parent_class)->dispose(o);
}
static void lacuna_keys_class_init(LacunaKeysClass *c) {
    auto *w = GTK_WIDGET_CLASS(c);
    w->measure = lacuna_keys_measure, w->size_allocate = lacuna_keys_allocate, w->get_request_mode = lacuna_keys_mode;
    G_OBJECT_CLASS(c)->dispose = lacuna_keys_dispose;
    gtk_widget_class_set_accessible_role(w, GTK_ACCESSIBLE_ROLE_GROUP);
}
static void lacuna_keys_init(LacunaKeys *self) {
    self->pull = new Spring;
    for (int i = 0; i < 36; ++i) {
        auto *k = static_cast<LacunaKey *>(g_object_new(lacuna_key_get_type(), nullptr));
        k->head = i;
        self->key[i] = GTK_WIDGET(k);
        gtk_widget_set_parent(self->key[i], GTK_WIDGET(self));
        GtkGesture *g = gtk_gesture_click_new();
        auto send = [](GtkGesture *from, bool down) {
            auto *key = reinterpret_cast<LacunaKey *>(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(from)));
            auto *all = reinterpret_cast<LacunaKeys *>(gtk_widget_get_parent(GTK_WIDGET(key)));
            if (all && all->touched) (*all->touched)(key->head, down);
        };
        static auto forward = send;
        g_signal_connect(g, "pressed", G_CALLBACK((+[](GtkGesture *from, int, double, double, gpointer) { forward(from, true); })), nullptr);
        // "end" also covers a pointer that slid off or a gesture taken away.
        g_signal_connect(g, "end", G_CALLBACK((+[](GtkGesture *from, GdkEventSequence *, gpointer) { forward(from, false); })), nullptr);
        gtk_widget_add_controller(self->key[i], GTK_EVENT_CONTROLLER(g));
    }
}

namespace lacuna {
GtkWidget *keysNew(KeyTouch touched) {
    auto *self = static_cast<LacunaKeys *>(g_object_new(lacuna_keys_get_type(), nullptr));
    self->touched = new KeyTouch(std::move(touched));
    gtk_accessible_update_property(GTK_ACCESSIBLE(self), GTK_ACCESSIBLE_PROPERTY_LABEL, "Parts of the storyteller's mind", -1);
    keysReadLegends(GTK_WIDGET(self));
    return GTK_WIDGET(self);
}
void keysSetHeld(GtkWidget *w, uint64_t held) {
    auto *self = reinterpret_cast<LacunaKeys *>(w);
    for (int i = 0; i < 36; ++i) {
        auto *k = reinterpret_cast<LacunaKey *>(self->key[i]);
        const bool down = held >> i & 1;
        if (down != k->held) gtk_accessible_update_state(GTK_ACCESSIBLE(k), GTK_ACCESSIBLE_STATE_PRESSED, down ? GTK_ACCESSIBLE_TRISTATE_TRUE : GTK_ACCESSIBLE_TRISTATE_FALSE, -1);
        k->held = down;
        k->press->goal = down ? 1.f : 0.f;
    }
    animate(self);
}
void keysSetRaised(GtkWidget *w, const std::array<float, 36> &amount) {
    auto *self = reinterpret_cast<LacunaKeys *>(w);
    for (int i = 0; i < 36; ++i) {
        auto *k = reinterpret_cast<LacunaKey *>(self->key[i]);
        if (!k->held) k->press->goal = -std::clamp(amount[size_t(i)], 0.f, 1.f);
    }
    animate(self);
}
void keysSetPull(GtkWidget *w, float pull) {
    auto *self = reinterpret_cast<LacunaKeys *>(w);
    if (self->pull->goal == pull) return;
    self->pull->goal = pull;
    animate(self);
}
void keysReadLegends(GtkWidget *w) {
    auto *self = reinterpret_cast<LacunaKeys *>(w);
    GdkDisplay *d = gtk_widget_get_display(w);
    GdkSeat *seat = gdk_display_get_default_seat(d);
    GdkDevice *kb = seat ? gdk_seat_get_keyboard(seat) : nullptr;
    const int group = kb ? std::max(0, gdk_device_get_active_layout_index(kb)) : 0;
    for (int i = 0; i < 36; ++i) {
        auto *k = reinterpret_cast<LacunaKey *>(self->key[i]);
        guint value = 0;
        gunichar c = 0;
        if (gdk_display_translate_key(d, guint(kEvdev[size_t(i)] + 8), GdkModifierType(0), group, &value, nullptr, nullptr, nullptr))
            c = g_unichar_toupper(gdk_keyval_to_unicode(value));
        // Some layouts, such as French, keep the digits on Shift.
        if (place(i).row == 0 && !g_unichar_isdigit(c) &&
            gdk_display_translate_key(d, guint(kEvdev[size_t(i)] + 8), GDK_SHIFT_MASK, group, &value, nullptr, nullptr, nullptr) && g_unichar_isdigit(gdk_keyval_to_unicode(value)))
            c = gdk_keyval_to_unicode(value);
        if (!c || !g_unichar_isgraph(c)) c = gunichar("1QAZ2WSX3EDC4RFV5TGB6YHN7UJM8IK9OL0P"[i]);
        char text[7]{};
        g_unichar_to_utf8(c, text);
        if (g_strcmp0(text, k->legend) == 0) continue;
        g_free(k->legend);
        k->legend = g_strdup(text);
        describe(k);
        gtk_widget_queue_draw(self->key[i]);
    }
}
std::string keysLegend(GtkWidget *w, int head) { return reinterpret_cast<LacunaKey *>(reinterpret_cast<LacunaKeys *>(w)->key[head])->legend; }
}  // namespace lacuna
