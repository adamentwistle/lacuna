#include "page.hpp"

#include <algorithm>
#include <cmath>

#include "look.hpp"

using namespace lacuna;

namespace {
struct Cell {
    PangoLayout *text = nullptr, *gloss = nullptr;
    std::string shown, glossed;
    float x = 0, y = 0, width = 0, inkWidth = 0;
    int line = 0;
    gint64 born = 0;
    bool altered = false;
};
struct State {
    Scene scene;
    std::vector<Cell> cells;
    std::function<void(int)> chosen;
    int selected = -1, laidWidth = -1, laidHeight = -1;
    float size = 0, lineHeight = 0, left = 0, total = 0, head = 0;
    Spring scroll;
    bool placed = false;
    double nudge = 0;
    guint tick = 0;
    gint64 last = 0;
};
constexpr gint64 kArrive = 170000;  // microseconds for a word to appear
}  // namespace

struct LacunaPage { GtkWidget parent; State *s; };
struct LacunaPageClass { GtkWidgetClass parent; };
G_DEFINE_TYPE(LacunaPage, lacuna_page, GTK_TYPE_WIDGET)

namespace {
State &state(GtkWidget *w) { return *reinterpret_cast<LacunaPage *>(w)->s; }

PangoLayout *layout(GtkWidget *w, const std::string &t, const char *face, float px) {
    PangoLayout *l = gtk_widget_create_pango_layout(w, t.c_str());
    PangoFontDescription *f = pango_font_description_from_string(face);
    pango_font_description_set_absolute_size(f, double(px) * PANGO_SCALE);
    pango_layout_set_font_description(l, f);
    pango_font_description_free(f);
    return l;
}
// Straight marks become the curly ones a typesetter would use. `speaking` says whether a quotation is already open,
// which decides a mark that stands alone.
std::string typeset(const std::string &raw, bool speaking) {
    std::string out;
    for (size_t i = 0; i < raw.size(); ++i) {
        const bool start = i == 0 || raw[i - 1] == '(' || raw[i - 1] == '-' || (raw[i - 1] == '"' && i == 1);
        if (raw[i] == '"') out += (raw.size() > 1 ? start : !speaking) ? "“" : "”";
        else if (raw[i] == '\'') out += start && raw.size() > 1 ? "‘" : "’";
        else out += raw[i];
    }
    return validUtf8(out);
}
void clear(Cell &c) { g_clear_object(&c.text); g_clear_object(&c.gloss); c.shown.clear(), c.glossed.clear(); }

void arrange(GtkWidget *w) {
    State &s = state(w);
    const int W = gtk_widget_get_width(w), H = gtk_widget_get_height(w);
    if (W <= 0 || H <= 0) return;
    if (W != s.laidWidth || H != s.laidHeight) {
        for (Cell &c : s.cells) clear(c);
        s.laidWidth = W, s.laidHeight = H;
        s.placed = false;
    }
    s.size = std::round(std::clamp(std::min(float(W) / 21.f, float(H) / 7.2f), 19.f, 58.f + std::max(0.f, float(W) - 1400.f) * .035f));
    const float small = std::max(11.f, s.size * .36f);
    // Small type needs more room below, because the word underneath never gets smaller than can be read.
    s.lineHeight = std::round(std::max(s.size * 1.78f, s.size * 1.24f + small * 1.5f));
    const float measure = std::min(float(W) - s.size * 1.6f, s.size * 21.f);
    s.left = std::round((float(W) - measure) / 2.f);
    const float space = s.size * .3f;
    // In a tall window the first line starts a little way down, not pinned to the ceiling.
    s.head = std::round(std::clamp((float(H) - s.lineHeight * 6.f) * .4f, 0.f, float(H) * .22f));
    float x = 0, y = s.head;
    int line = 0;
    bool speaking = false;
    s.cells.resize(s.scene.words.size());
    for (size_t i = 0; i < s.cells.size(); ++i) {
        Cell &c = s.cells[i];
        const Word &d = s.scene.words[i];
        if (d.breaks) speaking = false;
        const std::string text = typeset(d.text, speaking);
        if (!c.text || c.shown != text || c.altered != d.altered) {
            g_clear_object(&c.text);
            c.text = layout(w, text, d.altered ? "Noto Serif Display Medium Italic" : "Noto Serif Display", s.size);
            c.shown = text, c.altered = d.altered;
        }
        const std::string gloss = d.altered ? (d.intact.empty() ? "(end)" : typeset(d.intact, speaking)) : "";
        if (std::count(d.text.begin(), d.text.end(), '"') % 2) speaking = !speaking;
        if (c.glossed != gloss || (!gloss.empty() && !c.gloss)) {
            g_clear_object(&c.gloss);
            if (!gloss.empty()) c.gloss = layout(w, gloss, "Noto Serif", small);
            c.glossed = gloss;
        }
        // A runaway word is shortened to the line it is on.
        pango_layout_set_ellipsize(c.text, PANGO_ELLIPSIZE_END);
        int tw = 0, gw = 0;
        pango_layout_set_width(c.text, -1);
        pango_layout_get_pixel_size(c.text, &tw, nullptr);
        if (float(tw) > measure) pango_layout_set_width(c.text, int(measure) * PANGO_SCALE);
        pango_layout_get_pixel_size(c.text, &tw, nullptr);
        if (c.gloss) pango_layout_get_pixel_size(c.gloss, &gw, nullptr);
        c.inkWidth = float(tw), c.width = float(std::max(tw, gw));
        if (d.breaks && i) x = 0, ++line, y += s.lineHeight + (d.breaks > 0 ? s.size * .45f : 0);
        else if (x > 0 && x + c.width > measure) x = 0, ++line, y += s.lineHeight;
        c.x = x, c.y = y, c.line = line;
        x += c.width + space;
    }
    s.total = s.cells.empty() ? 0 : y + s.lineHeight;
    // Keep the line being told, or the chosen word, comfortably in view.
    const float view = float(H), focus = s.cells.empty() ? 0 : s.cells[s.selected >= 0 ? size_t(s.selected) : s.cells.size() - 1].y;
    float goal = s.selected >= 0 ? focus + s.lineHeight * .5f - view * .5f : focus + s.lineHeight - view;
    goal = std::clamp(goal + float(s.nudge), 0.f, std::max(0.f, s.total - view));
    // Stop where a line begins, so that the top line is never sliced.
    if (goal > 0 && s.nudge == 0)
        for (const Cell &c : s.cells)
            if (c.y >= goal - 1) { goal = c.y; break; }
    s.scroll.goal = goal;
    if (!s.placed) s.scroll.at = goal, s.scroll.speed = 0, s.placed = true;
}

gboolean tick(GtkWidget *w, GdkFrameClock *clock, gpointer) {
    State &s = state(w);
    const gint64 now = gdk_frame_clock_get_frame_time(clock);
    const float dt = s.last ? std::min(.05f, float(now - s.last) / 1e6f) : .016f;
    s.last = now;
    bool moving = s.scroll.step(dt, 120, 22);
    for (const Cell &c : s.cells) moving |= now - c.born < kArrive;
    gtk_widget_queue_draw(w);
    if (moving && !stillness()) return G_SOURCE_CONTINUE;
    s.tick = 0;
    return G_SOURCE_REMOVE;
}
void animate(GtkWidget *w) {
    State &s = state(w);
    gtk_widget_queue_draw(w);
    if (s.tick) return;
    s.last = 0;
    s.tick = gtk_widget_add_tick_callback(w, tick, nullptr, nullptr);
}
}  // namespace

static void lacuna_page_snapshot(GtkWidget *w, GtkSnapshot *snap) {
    State &s = state(w);
    const Look &l = look();
    const int W = gtk_widget_get_width(w), H = gtk_widget_get_height(w);
    const gint64 now = gdk_frame_clock_get_frame_time(gtk_widget_get_frame_clock(w));
    const float top = std::round(s.scroll.at * float(gtk_widget_get_scale_factor(w))) / float(gtk_widget_get_scale_factor(w));
    const graphene_rect_t all = GRAPHENE_RECT_INIT(0, 0, float(W), float(H));
    gtk_snapshot_push_clip(snap, &all);
    auto put = [&](PangoLayout *t, float x, float y, GdkRGBA c, float alpha) {
        c.alpha *= alpha;
        const graphene_point_t at = GRAPHENE_POINT_INIT(std::round(x), y);
        gtk_snapshot_save(snap);
        gtk_snapshot_translate(snap, &at);
        gtk_snapshot_append_layout(snap, t, &c);
        gtk_snapshot_restore(snap);
    };
    for (size_t i = 0; i < s.cells.size(); ++i) {
        const Cell &c = s.cells[i];
        const float y = c.y - top;
        if (!c.text || y > float(H) || y + s.lineHeight < 1) continue;
        const float age = stillness() ? 1.f : std::clamp(float(now - c.born) / float(kArrive), 0.f, 1.f);
        const float show = 1 - (1 - age) * (1 - age);
        const bool opening = s.scene.words[i].opening;
        const float x = s.left + c.x;
        if (int(i) == s.selected) {
            // Half brackets, the editor's own way of pointing at a word.
            const float pad = s.size * .07f, up = y + s.size * .2f, low = y + s.size * 1.28f, arm = s.size * .16f, t = std::max(1.5f, s.size * .045f);
            const float a = x - pad, b = x + c.inkWidth + pad;
            const float side = (low - up) * .42f;
            for (const graphene_rect_t &r : {GRAPHENE_RECT_INIT(a - t, up, t, side), GRAPHENE_RECT_INIT(a - t, up, arm, t),
                                             GRAPHENE_RECT_INIT(b, low - side, t, side), GRAPHENE_RECT_INIT(b + t - arm, low - t, arm, t)})
                gtk_snapshot_append_color(snap, &l.ink, &r);
        }
        put(c.text, x, y + (1 - show) * s.size * .06f, c.altered ? l.mark : opening ? l.soft : l.ink, show);
        // A key was down but the word stood: a line beneath it, as heavy as the pull was.
        if (const Word &d = s.scene.words[i]; d.pressed && !d.altered && !opening) {
            GdkRGBA mark = l.mark;
            mark.alpha *= show;
            const float thick = std::max(1.f, s.size * (.018f + .07f * d.strain));
            const graphene_rect_t line = GRAPHENE_RECT_INIT(std::round(x), y + s.size * 1.27f, c.inkWidth, thick);
            gtk_snapshot_append_color(snap, &mark, &line);
        }
        if (c.gloss) put(c.gloss, x + s.size * .03f, y + s.size * 1.24f, l.ink, show);
    }
    // A soft edge only while lines are passing under it.
    if (const float off = std::min(1.f, std::fabs(s.scroll.goal - s.scroll.at) / (s.size * .3f)); top > 1 && (off > .01f || s.nudge != 0)) {
        const float h = std::min(s.size * .9f, top) * (s.nudge != 0 ? 1.f : off);
        const GdkRGBA clearPage{l.page.red, l.page.green, l.page.blue, 0};
        const GskColorStop stops[] = {{0, l.page}, {1, clearPage}};
        const graphene_rect_t band = GRAPHENE_RECT_INIT(0, 0, float(W), h);
        const graphene_point_t a = GRAPHENE_POINT_INIT(0, 0), b = GRAPHENE_POINT_INIT(0, h);
        gtk_snapshot_append_linear_gradient(snap, &band, &a, &b, stops, 2);
    }
    gtk_snapshot_pop(snap);
}
static void lacuna_page_allocate(GtkWidget *w, int, int, int) { arrange(w); }
static void lacuna_page_measure(GtkWidget *, GtkOrientation o, int, int *min, int *natural, int *, int *) {
    *min = o == GTK_ORIENTATION_HORIZONTAL ? 200 : 96, *natural = o == GTK_ORIENTATION_HORIZONTAL ? 900 : 420;
}
static void lacuna_page_finalize(GObject *o) {
    State *s = reinterpret_cast<LacunaPage *>(o)->s;
    for (Cell &c : s->cells) clear(c);
    delete s;
    G_OBJECT_CLASS(lacuna_page_parent_class)->finalize(o);
}
static void lacuna_page_class_init(LacunaPageClass *c) {
    auto *w = GTK_WIDGET_CLASS(c);
    w->snapshot = lacuna_page_snapshot, w->size_allocate = lacuna_page_allocate, w->measure = lacuna_page_measure;
    G_OBJECT_CLASS(c)->finalize = lacuna_page_finalize;
    gtk_widget_class_set_accessible_role(w, GTK_ACCESSIBLE_ROLE_DOCUMENT);
}
static void lacuna_page_init(LacunaPage *p) {
    p->s = new State;
    auto *w = GTK_WIDGET(p);
    GtkGesture *click = gtk_gesture_click_new();
    g_signal_connect(click, "pressed", G_CALLBACK((+[](GtkGesture *g, int, double x, double y, gpointer) {
        GtkWidget *page = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
        State &s = state(page);
        for (size_t i = 0; i < s.cells.size(); ++i) {
            const Cell &c = s.cells[i];
            const float cx = s.left + c.x, cy = c.y - s.scroll.at;
            if (float(x) >= cx - 3 && float(x) <= cx + c.width + 3 && float(y) >= cy && float(y) < cy + s.lineHeight) {
                if (s.chosen) s.chosen(int(i));
                return;
            }
        }
    })), nullptr);
    gtk_widget_add_controller(w, GTK_EVENT_CONTROLLER(click));
    GtkEventController *wheel = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
    g_signal_connect(wheel, "scroll", G_CALLBACK((+[](GtkEventControllerScroll *c, double, double dy, gpointer) -> gboolean {
        GtkWidget *page = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(c));
        State &s = state(page);
        const double unit = gtk_event_controller_scroll_get_unit(c) == GDK_SCROLL_UNIT_WHEEL ? double(s.lineHeight) : 1.;
        const float before = s.scroll.goal;
        const double old = s.nudge;
        s.nudge += dy * unit;
        arrange(page);
        // Forget any distance beyond the first or last line.
        s.nudge = old + double(s.scroll.goal - before);
        animate(page);
        return TRUE;
    })), nullptr);
    gtk_widget_add_controller(w, wheel);
}

namespace lacuna {
GtkWidget *pageNew(std::function<void(int)> chosen) {
    auto *p = GTK_WIDGET(g_object_new(lacuna_page_get_type(), nullptr));
    state(p).chosen = std::move(chosen);
    gtk_accessible_update_property(GTK_ACCESSIBLE(p), GTK_ACCESSIBLE_PROPERTY_LABEL, "The story", -1);
    return p;
}
void pageSetScene(GtkWidget *w, const Scene &scene) {
    State &s = state(w);
    const bool fresh = scene.story != s.scene.story;
    const size_t before = fresh ? 0 : s.cells.size();
    s.scene = scene;
    if (fresh) {
        for (Cell &c : s.cells) clear(c);
        s.cells.clear(), s.selected = -1, s.placed = false;
    }
    s.nudge = 0;
    if (s.selected >= int(scene.words.size())) s.selected = -1;
    arrange(w);
    GdkFrameClock *clock = gtk_widget_get_frame_clock(w);
    const gint64 now = clock ? gdk_frame_clock_get_frame_time(clock) : g_get_monotonic_time();
    for (size_t i = before; i < s.cells.size(); ++i) s.cells[i].born = now;
    std::string all;
    for (const Word &d : scene.words) all += validUtf8(d.text) + (d.altered ? " (meant " + d.intact + ") " : " ");
    gtk_accessible_update_property(GTK_ACCESSIBLE(w), GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, all.c_str(), -1);
    animate(w);
}
void pageSelect(GtkWidget *w, int word) {
    State &s = state(w);
    s.selected = word < int(s.cells.size()) ? word : -1;
    s.nudge = 0;
    arrange(w);
    animate(w);
}
int pageNeighbour(GtkWidget *w, int word, int lines) {
    const State &s = state(w);
    if (word < 0 || size_t(word) >= s.cells.size()) return int(s.cells.size()) - 1;
    const Cell &from = s.cells[size_t(word)];
    int best = word;
    float distance = 1e9f;
    for (size_t i = 0; i < s.cells.size(); ++i) {
        if (s.cells[i].line != from.line + lines) continue;
        const float d = std::fabs(s.cells[i].x + s.cells[i].width / 2 - from.x - from.width / 2);
        if (d < distance) distance = d, best = int(i);
    }
    return best;
}
}  // namespace lacuna
