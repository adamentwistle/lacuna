// Asks whether a story can be bent towards a chosen word on purpose, or only by luck.
// usage: aim model.bin tokenizer.bin [stories=24]
#include "engine.hpp"
#include "keymap.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <thread>

using namespace lacuna;
namespace {
constexpr int kEnd = 200, kHoldFor = 6;
std::shared_ptr<const Model> model;
std::shared_ptr<const Tokenizer> tok;
void parallel(int n, const std::function<void(int)> &f) {
    std::atomic<int> next{0};
    std::vector<std::jthread> pool;
    for (int t = 0; t < 8; ++t) pool.emplace_back([&] { for (int i; (i = next++) < n;) f(i); });
}
Touch pushed(uint64_t mask) {
    Touch t(model->cfg);
    for (int h = 0; h < kKeys; ++h) if (mask >> h & 1) t.head[size_t(h)] = kPush[size_t(h)];
    return t;
}
struct State { Mind mind; int token = 1, pos = 0; bool over = false; };
// Says one token. `key` below 0 leaves the mind alone.
int say(State &s, const Mind *&bent, Mind &scratch, int key, uint64_t seed, const Touch &none, const Touch &touch) {
    s.mind.step(s.token, s.pos, none);
    const std::vector<float> *l = &s.mind.logits();
    if (key >= 0) { l = &scratch.step(s.token, s.pos, touch); bent = &scratch; }
    const int t = Sampler{seed}.pick(*l, s.pos);
    ++s.pos, s.token = t;
    if (t == 1 || t == 2 || s.pos >= kEnd) s.over = true;
    return t;
}
double logp(const std::vector<float> &l, int id) {
    const float top = *std::max_element(l.begin(), l.end());
    double z = 0;
    for (float v : l) z += std::exp(double(v - top));
    return double(l[size_t(id)] - top) - std::log(z);
}
struct Run { bool hit = false; double best = -99; int at = 0; };
// Holds `key` for `hold` tokens, then lets go and listens for `listen` tokens.
Run listen(State &s, int key, int hold, int listenFor, uint64_t seed, int target, std::vector<int> *said = nullptr) {
    static const Touch none(model->cfg);
    const Touch touch = pushed(key >= 0 ? 1ull << key : 0);
    Mind scratch = s.mind;
    const Mind *bent = nullptr;
    Run r;
    for (int i = 0; i < hold + listenFor && !s.over; ++i) {
        const int t = say(s, bent, scratch, i < hold ? key : -1, seed, none, touch);
        r.best = std::max(r.best, logp(s.mind.logits(), target));
        if (said) said->push_back(t);
        if (t == target) { r.hit = true; r.at = s.pos; return r; }
    }
    return r;
}
}  // namespace
int main(int argc, char **argv) {
    std::string e;
    if (argc < 3) return 2;
    model = Model::load(argv[1], e), tok = Tokenizer::load(argv[2], model->cfg.vocab, e);
    const int n = argc > 3 ? atoi(argv[3]) : 24;
    std::map<int, long> common;  // how many untouched stories contain each word
    std::vector<std::vector<int>> plain(400);
    parallel(400, [&](int i) { State s{Mind(model)}; listen(s, -1, 0, kEnd, 9000 + uint64_t(i), 0, &plain[size_t(i)]); });
    for (auto &p : plain) for (int t : std::set<int>(p.begin(), p.end())) ++common[t];
    auto nice = [&](int t) {
        const std::string w = tok->decode(5000, t);
        if (w.size() < 4 || w[0] != ' ') return false;
        for (size_t i = 1; i < w.size(); ++i) if (w[i] < 'a' || w[i] > 'z') return false;
        static const std::set<std::string> things{"apple","ball","bear","bee","bell","bird","boat","book","box","bread","bridge","bug","bus","butterfly","cake","candy","car","castle","cat","chair","cloud","coat","cookie","cow","crab","cup","dog","doll","door","dragon","dress","drum","duck","egg","elephant","farm","fire","fish","flower","forest","fox","frog","garden","ghost","gift","giraffe","goat","grass","hat","hill","horse","house","ice","jar","key","king","kite","lake","lamp","leaf","lion","map","mirror","monkey","monster","moon","mouse","mud","nest","ocean","owl","paint","park","pig","pirate","plane","pond","prince","princess","puppy","puzzle","queen","rabbit","rain","ring","river","robot","rock","rope","sand","school","sea","ship","shoe","snake","snow","spider","spoon","squirrel","star","stick","stone","storm","sun","swing","tiger","tooth","tower","toy","train","tree","truck","turtle","umbrella","whale","wind","window","witch","wolf","worm","zoo"};
        return things.count(w.substr(1)) > 0;
    };
    double rnd = 0, aimd = 0, aimTries = 0, blind = 0; long cases = 0;
    std::array<double, 5> within{};
    for (int k = 0; k < n; ++k) {
        const uint64_t seed = 70000 + uint64_t(k);
        std::set<int> own;
        std::vector<int> base;
        { State s{Mind(model)}; listen(s, -1, 0, kEnd, seed, 0, &base); own.insert(base.begin(), base.end()); }
        // Which words does one key, held once, bring?
        std::map<int, std::set<int>> found;
        std::mutex lock;
        std::vector<int> onsets{8, 16, 26, 38, 52};
        std::vector<State> at;
        for (int o : onsets) { State s{Mind(model)}; listen(s, -1, 0, o, seed, 0); at.push_back(s); }
        parallel(int(onsets.size()) * kKeys, [&](int j) {
            State s = at[size_t(j / kKeys)];
            std::vector<int> said;
            listen(s, j % kKeys, kHoldFor, 34, seed, 0, &said);
            std::scoped_lock g(lock);
            for (int t : said) if (nice(t) && !own.count(t)) found[t].insert(j);
        });
        std::vector<std::pair<int, int>> order;
        for (auto &[t, js] : found) if (js.size() >= 5) order.push_back({int(js.size()), t});
        if (order.empty()) { printf("%d: nothing\n", k); continue; }
        std::sort(order.begin(), order.end());
        const int target = order[(seed * 7919) % order.size()].second;
        printf("%2d words reachable %3zu  target%s  one-hold ways %zu of %zu\n", k, order.size(), tok->decode(5000, target).c_str(), found[target].size(), onsets.size() * kKeys);
        // Blind player: a random key every so often until the story ends.
        std::atomic<int> hits{0}, hitsAim{0}, tries{0}, blindBest{0};
        std::array<std::atomic<int>, 5> w{};
        constexpr int reps = 12;
        parallel(reps, [&](int r) {
            std::mt19937 rng(unsigned(r) * 77u + unsigned(k));
            State s{Mind(model)};
            Run x = listen(s, -1, 0, 8, seed, target);
            while (!s.over && !x.hit) x = listen(s, int(rng() % kKeys), kHoldFor, 10, seed, target);
            hits += x.hit;
        });
        // Players who may take a hold back. One keeps whatever leaves the word likeliest, one keeps a try at random.
        for (bool sees : {true, false}) parallel(reps, [&](int r) {
            std::mt19937 rng(unsigned(r) * 991u + unsigned(k));
            State s{Mind(model)};
            Run x = listen(s, -1, 0, 8, seed, target);
            int used = 0;
            while (!s.over && !x.hit && used < 24) {
                std::vector<std::pair<double, State>> options;
                for (int i = 0; i < 4 && !x.hit; ++i) {
                    State c = s;
                    x = listen(c, int(rng() % kKeys), kHoldFor, 10, seed, target), ++used;
                    options.push_back({sees ? x.best : double(rng() % 1000), std::move(c)});
                }
                if (!x.hit) s = std::max_element(options.begin(), options.end(), [](auto &a, auto &b) { return a.first < b.first; })->second;
            }
            if (sees) { hitsAim += x.hit; tries += used; const int b[]{4, 8, 16, 24, 40}; for (size_t i = 0; i < 5; ++i) if (x.hit && used <= b[i]) ++w[i]; }
            else blindBest += x.hit;
        });
        rnd += double(hits) / reps, aimd += double(hitsAim) / reps, blind += double(blindBest) / reps, aimTries += double(tries) / reps, ++cases;
        for (size_t i = 0; i < 5; ++i) within[i] += double(w[i]) / reps;
        printf("   random %.0f%%  take-back, by luck %.0f%%  take-back, by likelihood %.0f%%\n", 100. * hits / reps, 100. * blindBest / reps, 100. * hitsAim / reps);
        fflush(stdout);
    }
    printf("mean over %ld: random %.1f%%  take-back by luck %.1f%%  by likelihood %.1f%% using %.1f holds\n", cases, 100 * rnd / double(cases), 100 * blind / double(cases), 100 * aimd / double(cases), aimTries / double(cases));
    printf("by likelihood, within 4 8 16 24 40 holds:"); for (double v : within) printf(" %.0f%%", 100 * v / double(cases)); puts("");
}
