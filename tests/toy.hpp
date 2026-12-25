// A made-up random model in the real file format. For tests only, never shipped.
#pragma once
#include <cstdint>
#include <fstream>
#include <random>
#include <string>
#include <vector>
struct Toy {
    int32_t h[7]{48, 96, 6, 6, 6, 300, 64};
    std::vector<float> w;
    explicit Toy(int kv = 6, bool shared = true) {
        h[4] = kv;
        const size_t d = 48, L = 6, H = 96, V = 300, hs = 8, kd = size_t(kv) * hs;
        std::mt19937 g(7);
        std::normal_distribution<float> n(0.f, 0.15f);
        auto put = [&](size_t c, bool norm = false) { while (c--) w.push_back(norm ? 1.f + n(g) : n(g)); };
        put(V * d), put(L * d, true), put(L * d * d), put(L * d * kd), put(L * d * kd), put(L * d * d);
        put(L * d, true), put(L * d * H), put(L * H * d), put(L * d * H), put(d, true), put(64 * hs);
        if (!shared) put(V * d), h[5] = -300;
    }
    void write(const std::string &p) const {
        std::ofstream o(p, std::ios::binary);
        o.write(reinterpret_cast<const char *>(h), sizeof h);
        o.write(reinterpret_cast<const char *>(w.data()), std::streamsize(w.size() * 4));
    }
};
