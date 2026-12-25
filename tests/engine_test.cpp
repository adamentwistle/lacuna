#include "engine.hpp"
#include "toy.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>

using namespace lacuna;
namespace {
std::string tmp(const std::string &n) { return (std::filesystem::path(testing::TempDir()) / ("lacuna-" + n)).string(); }

// Independent reference: recomputes the whole sequence in doubles with no cache.
std::vector<double> reference(const Toy &toy, const std::vector<int> &tokens, const Touch &touch) {
    const size_t d = 48, L = 6, H = 96, V = 300, N = 6, hs = 8, kv = size_t(toy.h[4]), kd = kv * hs, T = tokens.size();
    const float *p = toy.w.data();
    auto take = [&](size_t n) { auto r = p; p += n; return r; };
    auto E = take(V * d), ra = take(L * d), wq = take(L * d * d), wk = take(L * d * kd), wv = take(L * d * kd),
         wo = take(L * d * d), rf = take(L * d), w1 = take(L * d * H), w2 = take(L * d * H), w3 = take(L * d * H),
         rl = take(d);
    take(64 * hs);
    auto C = toy.h[5] < 0 ? p : E;
    using Vec = std::vector<double>;
    auto mul = [](const float *w, const Vec &x, size_t r) {
        Vec o(r);
        for (size_t i = 0; i < r; ++i) for (size_t j = 0; j < x.size(); ++j) o[i] += double(w[i * x.size() + j]) * x[j];
        return o;
    };
    auto norm = [&](const Vec &x, const float *w) {
        double s = 0;
        for (double v : x) s += v * v;
        s = 1 / std::sqrt(s / double(d) + 1e-5);
        Vec o(d);
        for (size_t i = 0; i < d; ++i) o[i] = x[i] * s * double(w[i]);
        return o;
    };
    std::vector<Vec> X(T);
    for (size_t t = 0; t < T; ++t) X[t].assign(E + size_t(tokens[t]) * d, E + size_t(tokens[t] + 1) * d);
    for (size_t l = 0; l < L; ++l) {
        std::vector<Vec> q(T), k(T), v(T);
        for (size_t t = 0; t < T; ++t) {
            auto n = norm(X[t], ra + l * d);
            q[t] = mul(wq + l * d * d, n, d), k[t] = mul(wk + l * d * kd, n, kd), v[t] = mul(wv + l * d * kd, n, kd);
            auto rot = [&](Vec &a) {
                for (size_t i = 0; i < a.size(); i += 2) {
                    double th = double(t) * std::pow(10000.0, -double(i % hs) / double(hs)), x = a[i], y = a[i + 1];
                    a[i] = x * std::cos(th) - y * std::sin(th), a[i + 1] = x * std::sin(th) + y * std::cos(th);
                }
            };
            rot(q[t]), rot(k[t]);
        }
        for (size_t t = 0; t < T; ++t) {
            Vec z(d);
            for (size_t h = 0; h < N; ++h) {
                const size_t s = h * kv / N * hs;
                Vec a(t + 1);
                double sum = 0;
                for (size_t u = 0; u <= t; ++u) {
                    for (size_t i = 0; i < hs; ++i) a[u] += q[t][h * hs + i] * k[u][s + i];
                    sum += a[u] = std::exp(a[u] / std::sqrt(double(hs)));
                }
                for (size_t u = 0; u <= t; ++u)
                    for (size_t i = 0; i < hs; ++i)
                        z[h * hs + i] += double(touch.head[l * N + h]) * a[u] / sum * v[u][s + i];
            }
            auto o = mul(wo + l * d * d, z, d);
            for (size_t i = 0; i < d; ++i) X[t][i] += o[i];
            auto n = norm(X[t], rf + l * d);
            auto a = mul(w1 + l * d * H, n, H), b = mul(w3 + l * d * H, n, H);
            for (size_t i = 0; i < H; ++i) a[i] = a[i] / (1 + std::exp(-a[i])) * b[i];
            o = mul(w2 + l * d * H, a, d);
            for (size_t i = 0; i < d; ++i) X[t][i] += double(touch.mlp[l]) * o[i];
        }
    }
    return mul(C, norm(X.back(), rl), V);
}

void compare(const Toy &toy, bool touched) {
    const auto path = tmp("toy.bin");
    toy.write(path);
    std::string err;
    auto m = Model::load(path, err);
    ASSERT_TRUE(m) << err;
    Touch touch(m->cfg);
    if (touched) touch.head[3] = 0, touch.head[20] = -1, touch.head[35] = 2.5f, touch.mlp[2] = 0;
    Mind mind(m);
    std::vector<int> seq;
    for (int t = 0; t < 12; ++t) {
        seq.push_back((t * 37 + 5) % 300);
        auto &got = mind.step(seq.back(), t, touch);
        auto want = reference(toy, seq, touch);
        for (size_t i = 0; i < want.size(); ++i) ASSERT_NEAR(double(got[i]), want[i], 2e-3) << "t=" << t << " i=" << i;
    }
}
}  // namespace

TEST(Engine, MatchesReference) { compare(Toy(), false); }
TEST(Engine, MatchesReferenceWithTouches) { compare(Toy(), true); }
TEST(Engine, GroupedKeysAndOwnClassifier) { compare(Toy(3, false), true); }

TEST(Engine, SilencingAHeadEqualsZeroingItsProjection) {
    Toy a, b;
    const size_t d = 48, wo = 300 * d + 6 * d + 3 * 6 * d * d;
    for (size_t r = 0; r < d; ++r)
        for (size_t c = 2 * 8; c < 3 * 8; ++c) b.w[wo + 4 * d * d + r * d + c] = 0;  // layer 4, head 2
    a.write(tmp("a.bin")), b.write(tmp("b.bin"));
    std::string e;
    auto ma = Model::load(tmp("a.bin"), e), mb = Model::load(tmp("b.bin"), e);
    ASSERT_TRUE(ma && mb);
    Touch quiet(ma->cfg), none(mb->cfg);
    quiet.head[4 * 6 + 2] = 0;
    EXPECT_FALSE(quiet.untouched());
    Mind x(ma), y(mb);
    for (int t = 0; t < 8; ++t) {
        auto &p = x.step(t + 9, t, quiet);
        auto &q = y.step(t + 9, t, none);
        for (size_t i = 0; i < p.size(); ++i) ASSERT_NEAR(p[i], q[i], 1e-4);
    }
}

TEST(Engine, RejectsBadFiles) {
    std::string e;
    EXPECT_FALSE(Model::load(tmp("nothing-here"), e));
    Toy t;
    t.w.pop_back();
    t.write(tmp("short.bin"));
    EXPECT_FALSE(Model::load(tmp("short.bin"), e));
    Toy n;
    n.w[1000] = NAN;
    n.write(tmp("nan.bin"));
    EXPECT_FALSE(Model::load(tmp("nan.bin"), e));
    for (int32_t bad : {0, -1, INT32_MIN, INT32_MAX}) for (int f = 0; f < 7; ++f) {
        if (f == 5 && bad == -1) continue;
        Toy h;
        h.h[f] = bad;
        h.write(tmp("hdr.bin"));
        EXPECT_FALSE(Model::load(tmp("hdr.bin"), e)) << f << " " << bad;
    }
    std::ofstream(tmp("tiny.bin")) << "hi";
    EXPECT_FALSE(Model::load(tmp("tiny.bin"), e));
    EXPECT_FALSE(e.empty());
}

TEST(Sampler, SharedNoiseIsRepeatableAndFollowsTheOdds) {
    std::vector<float> l{0, 1, 2, -20};
    int n[4]{};
    for (int p = 0; p < 20000; ++p) {
        Sampler s{42, 1.f, 1.f};
        const int c = s.pick(l, p);
        EXPECT_EQ(c, s.pick(l, p));
        ++n[c];
    }
    const double z = 1 + std::exp(1) + std::exp(2);
    EXPECT_NEAR(n[0] / 20000., 1 / z, .015);
    EXPECT_NEAR(n[2] / 20000., std::exp(2) / z, .015);
    EXPECT_EQ(n[3], 0);
    EXPECT_EQ((Sampler{1, 0.f, 1.f}.pick(l, 0)), 2);
}

TEST(Tokenizer, MergesAndSpeaksBytes) {
    std::vector<std::string> v{"<unk>", "<s>", "</s>"};
    for (int i = 0; i < 256; ++i) { char b[8]; snprintf(b, sizeof b, "<0x%02X>", i); v.push_back(b); }
    for (auto s : {" ", "c", "a", "t", "ca", "cat", " cat"}) v.push_back(s);
    std::ofstream o(tmp("tok.bin"), std::ios::binary);
    int32_t mx = 6;
    o.write(reinterpret_cast<char *>(&mx), 4);
    for (size_t i = 0; i < v.size(); ++i) {
        float s = v[i] == " cat" ? -1.f : -float(i);
        int32_t n = int32_t(v[i].size());
        o.write(reinterpret_cast<char *>(&s), 4), o.write(reinterpret_cast<char *>(&n), 4), o << v[i];
    }
    o.close();
    std::string e;
    auto t = Tokenizer::load(tmp("tok.bin"), int(v.size()), e);
    ASSERT_TRUE(t) << e;
    EXPECT_EQ(t->encode("cat"), (std::vector<int>{1, 265}));
    EXPECT_EQ(t->decode(1, 265), "cat");
    EXPECT_EQ(t->decode(5, 265), " cat");
    std::string back;
    int prev = 1;
    for (int id : t->encode("caté")) back += t->decode(prev, id), prev = id;
    EXPECT_EQ(back, "caté");
    EXPECT_FALSE(Tokenizer::load(tmp("tok.bin"), 9999, e));
}
