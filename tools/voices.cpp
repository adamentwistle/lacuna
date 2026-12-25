// Asks whether each key has a manner of its own that a person could learn.
// usage: voices model.bin tokenizer.bin [stories=80]
#include "engine.hpp"
#include "keymap.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <thread>

using namespace lacuna;
int main(int argc, char **argv) {
    std::string e;
    if (argc < 3) return 2;
    const auto model = Model::load(argv[1], e);
    const auto tok = Tokenizer::load(argv[2], model->cfg.vocab, e);
    const int n = argc > 3 ? atoi(argv[3]) : 80;
    constexpr int kHold = 12;
    // said[story][key]: the words that changed during one hold
    std::vector<std::vector<std::vector<int>>> said(static_cast<size_t>(n), std::vector<std::vector<int>>(kKeys));
    std::atomic<int> next{0};
    {
        std::vector<std::jthread> pool;
        for (int t = 0; t < 8; ++t) pool.emplace_back([&] {
            for (int i; (i = next++) < n;) {
                const Touch none(model->cfg);
                const Sampler s{50000 + uint64_t(i)};
                Mind start(model);
                int token = 1, pos = 0;
                for (; pos < 20 + i % 40; ++pos) if ((token = s.pick(start.step(token, pos, none), pos)) < 3) break;
                if (token < 3) continue;
                for (int k = 0; k < kKeys; ++k) {
                    Mind plain = start, bent = start;
                    Touch touch(model->cfg);
                    touch.head[size_t(k)] = kPush[size_t(k)];
                    for (int j = 0, w = token; j < kHold && w > 2; ++j) {
                        const int a = s.pick(bent.step(w, pos + j, touch), pos + j), b = s.pick(plain.step(w, pos + j, none), pos + j);
                        if (a != b) said[size_t(i)][size_t(k)].push_back(a);
                        w = a;
                    }
                }
            }
        });
    }
    // Learn from the first three quarters, then guess the key in the rest.
    const int learn = n * 3 / 4;
    std::vector<std::map<int, double>> count(kKeys);
    std::vector<double> total(kKeys);
    std::map<int, double> all;
    double every = 0;
    for (int i = 0; i < learn; ++i) for (int k = 0; k < kKeys; ++k) for (int t : said[size_t(i)][size_t(k)]) ++count[size_t(k)][t], ++total[size_t(k)], ++all[t], ++every;
    auto score = [&](int k, const std::vector<int> &words) {
        double s = 0;
        for (int t : words) {
            const double base = ((all.count(t) ? all[t] : 0) + .5) / (every + 16000);
            s += std::log(((count[size_t(k)].count(t) ? count[size_t(k)][t] : 0) + 20 * base) / (total[size_t(k)] + 20));
        }
        return s;
    };
    long guesses = 0, right = 0, four = 0;
    std::vector<int> hit(kKeys), seen(kKeys);
    for (int i = learn; i < n; ++i) for (int k = 0; k < kKeys; ++k) {
        const auto &w = said[size_t(i)][size_t(k)];
        if (w.empty()) continue;
        std::vector<double> s;
        for (int j = 0; j < kKeys; ++j) s.push_back(score(j, w));
        const bool best = std::max_element(s.begin(), s.end()) - s.begin() == k;
        // The same question with only four keys to choose from.
        bool top = true;
        for (int d : {7, 16, 25}) top &= s[size_t(k)] > s[size_t((k + d) % kKeys)];
        ++guesses, right += best, four += top, hit[size_t(k)] += best, ++seen[size_t(k)];
    }
    printf("key named from the words of one hold: %.1f%% of 36 (chance 2.8%%), %.1f%% of 4 (chance 25%%), %ld holds\n", 100. * double(right) / double(guesses), 100. * double(four) / double(guesses), guesses);
    const char *names = "1QAZ2WSX3EDC4RFV5TGB6YHN7UJM8IK9OL0P";
    for (int k = 0; k < kKeys; ++k) {
        std::vector<std::pair<double, int>> own;
        for (auto &[t, c] : count[size_t(k)]) if (c >= 3) own.push_back({c * std::log(c / total[size_t(k)] / (all[t] / every)), t});
        std::sort(own.rbegin(), own.rend());
        printf("%c %3d%% ", names[k], seen[size_t(k)] ? 100 * hit[size_t(k)] / seen[size_t(k)] : 0);
        for (size_t j = 0; j < std::min<size_t>(9, own.size()); ++j) printf("[%s]%.0f ", tok->decode(1000, own[j].second).c_str(), count[size_t(k)][own[j].second]);
        puts("");
    }
}
