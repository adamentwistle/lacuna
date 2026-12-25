#include "voice.hpp"

#include <glib.h>

#include <chrono>
#include <new>
#include <utility>

namespace lacuna {
namespace {
constexpr auto kPace = std::chrono::milliseconds(240);
}

Voice::Voice(std::string dataDir, Listener listener)
    : dataDir_(std::move(dataDir)), listener_(std::make_shared<Listener>(std::move(listener))),
      thread_([this](std::stop_token s) { run(s); }) {}

Voice::~Voice() {
    thread_.request_stop();
    wake_.notify_all();
    thread_.join();
}

void Voice::post(std::function<void()> f) {
    // The weak pointer lets late messages fall on deaf ears once the window has gone.
    struct Note { std::weak_ptr<Listener> to; std::function<void()> f; };
    g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer p) -> gboolean {
        auto *n = static_cast<Note *>(p);
        if (auto alive = n->to.lock()) n->f();
        return G_SOURCE_REMOVE;
    }, new Note{listener_, std::move(f)}, [](gpointer p) { delete static_cast<Note *>(p); });
}

void Voice::enqueue(std::function<void(Teller &)> f, bool afresh) {
    // A new story makes everything still waiting pointless, so quick keys never pile up on a slow computer.
    { std::scoped_lock g(lock_); if (afresh) jobs_.clear(); jobs_.push_back(std::move(f)); }
    wake_.notify_all();
}
void Voice::setKeys(uint64_t mask) { std::scoped_lock g(lock_); struck_ |= mask & ~keys_; keys_ = mask; }
void Voice::setPaused(bool paused) {
    { std::scoped_lock g(lock_); paused_ = paused; if (paused) struck_ = 0; }
    wake_.notify_all();
}
void Voice::begin(uint64_t seed, std::string opening) {
    enqueue([=, this](Teller &t) { t.begin(seed, opening); ++story_; publish(t, 0); }, true);
}
void Voice::begin(Take take) { enqueue([take = std::move(take), this](Teller &t) { t.begin(take); ++story_; publish(t, 0); }, true); }
void Voice::restore(Take take) {
    enqueue([take = std::move(take), this](Teller &t) { t.begin(take); while (t.replaying() && t.next(0)) {} ++story_; publish(t, 0); }, true);
}
void Voice::open(std::string text) {
    enqueue([text = std::move(text), this](Teller &t) {
        std::string error;
        if (auto take = Take::parse(text, vocab_, context_, error)) t.begin(*take), ++story_, publish(t, 0);
        else post([l = listener_.get(), error] { l->takeRefused(error); });
    });
}
void Voice::rewind() { enqueue([this](Teller &t) { if (t.rewind()) ++story_, publish(t, 0); }); }
void Voice::ask(int word) {
    { std::scoped_lock g(lock_); question_ = word; }
    enqueue([this](Teller &t) {
        int w;
        { std::scoped_lock g(lock_); w = std::exchange(question_, -1); }
        if (w < 0 || size_t(w) >= t.words().size()) return;
        post([l = listener_.get(), w, a = t.ask(t.words()[size_t(w)])] { l->answer(w, a); });
    });
}

void Voice::publish(const Teller &t, uint64_t mask) {
    auto s = std::make_shared<Scene>(Scene{t.words(), t.take(), t.over(), t.replaying(), mask, story_});
    post([l = listener_.get(), s] { l->scene(*s); });
}

void Voice::run(std::stop_token stop) {
    std::string error;
    std::unique_ptr<Teller> teller;
    try {
        auto model = Model::load(dataDir_ + "/stories15M.bin", error);
        if (model && model->cfg.totalHeads() != kKeys) error = "This storyteller has the wrong number of parts for a keyboard.", model = nullptr;
        auto tok = model ? Tokenizer::load(dataDir_ + "/tokenizer.bin", model->cfg.vocab, error) : nullptr;
        if (tok) {
            vocab_ = model->cfg.vocab, context_ = model->cfg.context;
            teller = std::make_unique<Teller>(model, tok);
        }
    } catch (const std::bad_alloc &) {
        error = "There is not enough free memory to wake the storyteller.";
    }
    if (!teller) return post([l = listener_.get(), error] { l->failed(error); });
    post([l = listener_.get()] { l->ready(); });

    auto due = std::chrono::steady_clock::now();
    bool begun = false;
    std::unique_lock g(lock_);
    while (!stop.stop_requested()) {
        if (!jobs_.empty()) {
            auto job = std::move(jobs_.front());
            jobs_.pop_front();
            g.unlock();
            job(*teller);
            begun = true;
            g.lock();
            continue;
        }
        const bool idle = !begun || paused_ || teller->over();
        if (idle) {
            wake_.wait(g, stop, [&] { return !jobs_.empty() || (begun && !paused_ && !teller->over()); });
            due = std::chrono::steady_clock::now() + kPace / 2;
            continue;
        }
        if (wake_.wait_until(g, stop, due, [&] { return !jobs_.empty() || paused_; })) continue;
        if (stop.stop_requested()) break;
        // A tap shorter than one word still counts for one word.
        const uint64_t mask = keys_ | std::exchange(struck_, 0);
        g.unlock();
        const uint64_t used = teller->replaying() ? teller->scriptMask() : mask;
        teller->next(mask);
        publish(*teller, used);
        // After sleep or a stall, carry on at reading pace instead of racing to catch up.
        due = std::max(due + kPace, std::chrono::steady_clock::now());
        g.lock();
    }
}

}  // namespace lacuna
