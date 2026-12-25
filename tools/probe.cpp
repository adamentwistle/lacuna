// Measures how soon, and how strongly, touching parts of the model changes the story.
// usage: probe model.bin tokenizer.bin [stories=200] [--samples]
#include "engine.hpp"
#include "keymap.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <mutex>
#include <thread>

using namespace lacuna;
namespace {
constexpr int kOnset = 40, kHold = 24, kAfter = 24;
struct Case { std::string name; std::function<void(Touch &)> apply; bool mean = false; };
struct Tally {
    long runs = 0, by3 = 0, by6 = 0, by12 = 0, by24 = 0, held = 0, heldChanged = 0, after = 0, afterChanged = 0;
    long lateAfter = 0, lateChanged = 0, repeats = 0, odd = 0;
    double surprise = 0;
    void add(const Tally &o) {
        runs += o.runs, by3 += o.by3, by6 += o.by6, by12 += o.by12, by24 += o.by24, held += o.held;
        heldChanged += o.heldChanged, after += o.after, afterChanged += o.afterChanged;
        lateAfter += o.lateAfter, lateChanged += o.lateChanged, repeats += o.repeats, odd += o.odd, surprise += o.surprise;
    }
};
void parallel(int n, const std::function<void(int)> &f) {
    std::atomic<int> next{0};
    std::vector<std::jthread> pool;
    for (unsigned t = 0; t < std::max(1u, std::thread::hardware_concurrency() / 2); ++t)
        pool.emplace_back([&] { for (int i; (i = next++) < n;) f(i); });
}
// Two minds read the same words with the same noise. Only the first is touched.
// How unlikely the untouched mind finds a word, in nats at temperature 1.
double surprise(const std::vector<float> &l, int id) {
    const float top = *std::max_element(l.begin(), l.end());
    double z = 0;
    for (float v : l) z += std::exp(double(v - top));
    return std::log(z) - double(l[size_t(id)] - top);
}
struct Opening { Mind mind; int token = 1, prev = 0, pos = 0; bool ended = false; std::string text{}; };
Opening open(const std::shared_ptr<const Model> &m, uint64_t seed, const Tokenizer &tok) {
    Opening o{Mind(m)};
    Touch none(m->cfg);
    for (; o.pos < kOnset; ++o.pos) {
        const int a = Sampler{seed}.pick(o.mind.step(o.token, o.pos, none), o.pos);
        o.text += tok.decode(o.token, a);
        if (a == 1 || a == 2) { o.ended = true; break; }
        o.prev = o.token, o.token = a;
    }
    return o;
}
Tally run(const std::shared_ptr<const Model> &m, uint64_t seed, const Opening &o, const Case &c, const HeadMeans &means,
          const Tokenizer *tok, std::string *text) {
    Mind altered = o.mind, intact = o.mind;
    Touch none(m->cfg), touch(m->cfg);
    c.apply(touch);
    Sampler s{seed};
    Tally t;
    if (o.ended) return t;
    t.runs = 1;
    int token = o.token, prev = o.prev, first = -1;
    if (text) *text = o.text;
    const int end = std::min(m->cfg.context, kOnset + kHold + kAfter);
    for (int p = kOnset; p < end; ++p) {
        const bool held = p >= kOnset && p < kOnset + kHold;
        const int a = s.pick(altered.step(token, p, held ? touch : none, held && c.mean ? &means : nullptr), p);
        const int b = s.pick(intact.step(token, p, none), p);
        if (held) {
            const double e = surprise(intact.logits(), a);
            t.surprise += e, t.odd += e > 6.9;  // under one in a thousand
            ++t.held, t.heldChanged += a != b, t.repeats += a == token || a == prev;
            if (a != b && first < 0) first = p - kOnset + 1;
        } else if (p >= kOnset) {
            ++t.after, t.afterChanged += a != b;
            if (p >= kOnset + kHold + 8) ++t.lateAfter, t.lateChanged += a != b;
        }
        if (text) {
            if (p == kOnset) *text += " [";
            if (p == kOnset + kHold) *text += " ]";
            *text += tok->decode(token, a);
            if (held && a != b) *text += "{" + tok->decode(token, b) + "}";
        }
        if (a == 1 || a == 2) break;
        prev = token, token = a;
    }
    if (first > 0) t.by3 = first <= 3, t.by6 = first <= 6, t.by12 = first <= 12, t.by24 = 1;
    return t;
}
}  // namespace

int main(int argc, char **argv) {
    if (argc < 3) return std::fprintf(stderr, "usage: probe model tokenizer [stories] [--samples]\n"), 2;
    std::string err;
    auto m = Model::load(argv[1], err);
    auto tok = m ? Tokenizer::load(argv[2], m->cfg.vocab, err) : nullptr;
    if (!tok) return std::fprintf(stderr, "%s\n", err.c_str()), 1;
    const int stories = argc > 3 ? std::max(1, std::atoi(argv[3])) : 200;
    const bool samples = argc > 4 && std::string(argv[4]) == "samples";
    const Config &c = m->cfg;
    std::printf("layers %d heads %d total %d dim %d vocab %d context %d\n", c.layers, c.heads, c.totalHeads(), c.dim, c.vocab, c.context);

    HeadMeans means(size_t(c.layers * c.dim));
    {
        Mind a(m), b(m);
        Touch none(c);
        long n = 0;
        double secs = 0;
        for (int s = 0; s < 20; ++s) {
            int token = 1;
            for (int p = 0; p < std::min(c.context, 120); ++p) {
                const auto t0 = std::chrono::steady_clock::now();
                auto &l = a.step(token, p, none);
                b.step(token, p, none);
                token = Sampler{uint64_t(9000 + s)}.pick(l, p);
                secs += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                for (size_t i = 0; i < means.size(); ++i) means[i] += a.headOutputs()[i];
                ++n;
                if (token == 1 || token == 2) break;
            }
        }
        for (float &v : means) v /= float(n);
        std::printf("speed: %.0f tokens/s, one thread, two passes per token\n", double(n) / secs);
    }
    std::vector<Case> cases{{"nothing", [](Touch &) {}}};
    if (argc > 5 && std::string(argv[5]) == "played") {
        for (int h = 0; h < c.totalHeads() && h < kKeys; ++h)
            cases.push_back({"key " + std::to_string(h / c.heads + 1) + "." + std::to_string(h % c.heads + 1), [h](Touch &t) { t.head[size_t(h)] = kPush[size_t(h)]; }});
    } else {
    std::vector<float> gains{0.f, -1.f, 3.f};
    if (argc > 5) gains.clear();
    for (int i = 5; i < argc; ++i) gains.push_back(std::strtof(argv[i], nullptr));
    for (float gain : gains)
        for (int h = 0; h < c.totalHeads(); ++h)
            cases.push_back({"x" + std::to_string(int(gain)) + " " + std::to_string(h / c.heads + 1) + "." + std::to_string(h % c.heads + 1),
                             [h, gain](Touch &t) { t.head[size_t(h)] = gain; }});
    for (int l = 0; l < c.layers; ++l) {
        for (int h = 0; h + 1 < c.heads; h += 2)
            cases.push_back({"pair " + std::to_string(l + 1) + "." + std::to_string(h + 1) + "+" + std::to_string(h + 2),
                             [=](Touch &t) { t.head[size_t(l * c.heads + h)] = t.head[size_t(l * c.heads + h + 1)] = 0; }});
        cases.push_back({"layer " + std::to_string(l + 1), [=](Touch &t) { for (int h = 0; h < c.heads; ++h) t.head[size_t(l * c.heads + h)] = 0; }});
        cases.push_back({"mlp " + std::to_string(l + 1), [=](Touch &t) { t.mlp[size_t(l)] = 0; }});
    }
    }
    std::printf("%d stories, held for tokens %d to %d. Percent of stories changed within N tokens;\n"
                "then percent of tokens changed while held, in the 24 after, and in the last 16 of those.\n"
                "%-12s %5s %5s %5s %5s | %6s %6s %6s | %6s %6s %6s\n", stories, kOnset, kOnset + kHold, "case", "<=3", "<=6", "<=12", "<=24", "held", "after", "late", "repeat", "nats", "odd%");
    std::vector<Tally> total(cases.size());
    std::vector<std::string> text(cases.size());
    std::mutex lock;
    parallel(stories, [&](int s) {
        const uint64_t seed = uint64_t(s + 1);
        const Opening o = open(m, seed, *tok);
        for (size_t k = 0; k < cases.size(); ++k) {
            const Tally t = run(m, seed, o, cases[k], means, tok.get(), samples && s == 0 ? &text[k] : nullptr);
            std::scoped_lock g(lock);
            total[k].add(t);
        }
    });
    auto pc = [](long a, long b) { return b ? 100. * double(a) / double(b) : 0.; };
    for (size_t k = 0; k < cases.size(); ++k) {
        const Tally &t = total[k];
        std::printf("%-12s %5.0f %5.0f %5.0f %5.0f | %6.1f %6.1f %6.1f | %6.1f %6.2f %6.1f\n", cases[k].name.c_str(), pc(t.by3, t.runs), pc(t.by6, t.runs), pc(t.by12, t.runs),
                    pc(t.by24, t.runs), pc(t.heldChanged, t.held), pc(t.afterChanged, t.after), pc(t.lateChanged, t.lateAfter), pc(t.repeats, t.held), t.surprise / double(std::max(1L, t.held)), pc(t.odd, t.held));
        if (samples) std::printf("    %s\n", text[k].c_str());
    }
}
