#include "engine.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numeric>

#if defined(__x86_64__) && defined(__gnu_linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
#define FAST_KERNEL __attribute__((target_clones("arch=x86-64-v3", "default")))
#else
#define FAST_KERNEL
#endif

namespace lacuna {
namespace {

FAST_KERNEL void matmul(float *out, const float *w, const float *x, int rows, int cols) {
    for (int r = 0; r < rows; ++r) {
        const float *row = w + size_t(r) * size_t(cols);
        float sum = 0.f;
#pragma omp simd reduction(+ : sum)
        for (int c = 0; c < cols; ++c) sum += row[c] * x[c];
        out[r] = sum;
    }
}

void rmsnorm(float *out, const float *x, const float *w, int n) {
    float ss = 0.f;
#pragma omp simd reduction(+ : ss)
    for (int i = 0; i < n; ++i) ss += x[i] * x[i];
    const float k = 1.f / std::sqrt(ss / float(n) + 1e-5f);
    for (int i = 0; i < n; ++i) out[i] = w[i] * x[i] * k;
}

void softmax(float *x, int n) {
    const float top = *std::max_element(x, x + n);
    float sum = 0.f;
    for (int i = 0; i < n; ++i) sum += x[i] = std::exp(x[i] - top);
    for (int i = 0; i < n; ++i) x[i] /= sum;
}

uint64_t mix(uint64_t z) {  // splitmix64
    z += 0x9e3779b97f4a7c15ULL;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

}  // namespace

std::shared_ptr<const Model> Model::load(const std::string &path, std::string &error) {
    static_assert(std::endian::native == std::endian::little);
    std::error_code ec;
    const auto bytes = std::filesystem::file_size(path, ec);
    std::ifstream in(path, std::ios::binary);
    if (ec || !in) {
        error = "The storyteller's file could not be opened.";
        return nullptr;
    }
    int32_t h[7];
    if (!in.read(reinterpret_cast<char *>(h), sizeof h)) {
        error = "The storyteller's file is too short to be a model.";
        return nullptr;
    }
    const bool shared = h[5] > 0;
    auto m = std::make_shared<Model>();
    Config &c = m->cfg;
    c = {h[0], h[1], h[2], h[3], h[4], h[5] == std::numeric_limits<int32_t>::min() ? 0 : std::abs(h[5]), h[6]};
    auto within = [](int v, int hi) { return v > 0 && v <= hi; };
    if (!within(c.dim, 8192) || !within(c.hidden, 65536) || !within(c.layers, 128) || !within(c.heads, 128) ||
        !within(c.kvHeads, c.heads) || !within(c.vocab, 1 << 20) || !within(c.context, 1 << 17) ||
        c.dim % c.heads || c.heads % c.kvHeads || c.headSize() % 2) {
        error = "The storyteller's file is damaged: its header makes no sense.";
        return nullptr;
    }
    const size_t d = size_t(c.dim), L = size_t(c.layers), hid = size_t(c.hidden), V = size_t(c.vocab);
    const size_t kd = size_t(c.kvHeads * c.headSize());
    const size_t sizes[] = {V * d,     L * d,       L * d * d,   L * d * kd,  L * d * kd,
                            L * d * d, L * d,       L * d * hid, L * d * hid, L * d * hid,
                            d,         size_t(c.context) * size_t(c.headSize()), shared ? 0 : V * d};
    const size_t total = std::accumulate(std::begin(sizes), std::end(sizes), size_t{0});
    if (bytes != sizeof h + total * sizeof(float)) {
        error = "The storyteller's file is damaged: it is the wrong length.";
        return nullptr;
    }
    m->data_.resize(total);
    if (!in.read(reinterpret_cast<char *>(m->data_.data()), std::streamsize(total * sizeof(float)))) {
        error = "The storyteller's file could not be read to the end.";
        return nullptr;
    }
    if (!std::all_of(m->data_.begin(), m->data_.end(), [](float f) { return std::isfinite(f); })) {
        error = "The storyteller's file is damaged: it holds impossible numbers.";
        return nullptr;
    }
    const float *p = m->data_.data();
    const float **slots[] = {&m->embedding, &m->rmsAtt, &m->wq, &m->wk, &m->wv, &m->wo,
                             &m->rmsFfn,    &m->w1,     &m->w2, &m->w3, &m->rmsFinal};
    for (size_t i = 0; i < std::size(slots); ++i) {
        *slots[i] = p;
        p += sizes[i];
    }
    p += sizes[11];  // precomputed rotary table, recomputed here instead
    m->classifier = shared ? m->embedding : p;
    return m;
}

bool Touch::untouched() const {
    auto one = [](float g) { return g == 1.f; };
    return std::all_of(head.begin(), head.end(), one) && std::all_of(mlp.begin(), mlp.end(), one);
}

Mind::Mind(std::shared_ptr<const Model> model) : model_(std::move(model)) {
    const Config &c = model_->cfg;
    const size_t d = size_t(c.dim), kd = size_t(c.kvHeads * c.headSize());
    x_.resize(d), xb_.resize(d), xb2_.resize(d), q_.resize(d), z_.resize(d);
    h1_.resize(size_t(c.hidden)), h2_.resize(size_t(c.hidden));
    att_.resize(size_t(c.context));
    keys_.resize(size_t(c.layers) * size_t(c.context) * kd);
    values_.resize(keys_.size());
    logits_.resize(size_t(c.vocab));
    headOut_.resize(size_t(c.layers) * d);
}

const std::vector<float> &Mind::step(int token, int pos, const Touch &touch, const HeadMeans *means) {
    const Model &m = *model_;
    const Config &c = m.cfg;
    const int d = c.dim, hs = c.headSize(), kd = c.kvHeads * hs, rep = c.heads / c.kvHeads;
    std::copy_n(m.embedding + size_t(token) * size_t(d), d, x_.data());

    for (int l = 0; l < c.layers; ++l) {
        const size_t L = size_t(l), D = size_t(d);
        rmsnorm(xb_.data(), x_.data(), m.rmsAtt + L * D, d);
        float *kCache = keys_.data() + L * size_t(c.context) * size_t(kd);
        float *vCache = values_.data() + L * size_t(c.context) * size_t(kd);
        float *k = kCache + size_t(pos) * size_t(kd), *v = vCache + size_t(pos) * size_t(kd);
        matmul(q_.data(), m.wq + L * D * D, xb_.data(), d, d);
        matmul(k, m.wk + L * D * size_t(kd), xb_.data(), kd, d);
        matmul(v, m.wv + L * D * size_t(kd), xb_.data(), kd, d);
        for (int i = 0; i < d; i += 2) {
            const float angle = float(pos) / std::pow(10000.f, float(i % hs) / float(hs));
            const float co = std::cos(angle), si = std::sin(angle);
            auto turn = [&](float *t) {
                const float a = t[i], b = t[i + 1];
                t[i] = a * co - b * si;
                t[i + 1] = a * si + b * co;
            };
            turn(q_.data());
            if (i < kd) turn(k);
        }
        float *raw = headOut_.data() + L * D;
        for (int h = 0; h < c.heads; ++h) {
            const float *q = q_.data() + h * hs;
            const int src = (h / rep) * hs;
            for (int t = 0; t <= pos; ++t) {
                const float *kt = kCache + size_t(t) * size_t(kd) + src;
                float s = 0.f;
#pragma omp simd reduction(+ : s)
                for (int i = 0; i < hs; ++i) s += q[i] * kt[i];
                att_[size_t(t)] = s / std::sqrt(float(hs));
            }
            softmax(att_.data(), pos + 1);
            float *out = raw + h * hs;
            std::fill_n(out, hs, 0.f);
            for (int t = 0; t <= pos; ++t) {
                const float a = att_[size_t(t)];
                const float *vt = vCache + size_t(t) * size_t(kd) + src;
                for (int i = 0; i < hs; ++i) out[i] += a * vt[i];
            }
            const float g = touch.head[size_t(l * c.heads + h)];
            const float *mean = means ? means->data() + L * D + size_t(h * hs) : nullptr;
            for (int i = 0; i < hs; ++i) {
                const float rest = mean ? mean[i] : 0.f;
                z_[size_t(h * hs + i)] = g == 1.f ? out[i] : rest + g * (out[i] - rest);
            }
        }
        matmul(xb2_.data(), m.wo + L * D * D, z_.data(), d, d);
        for (int i = 0; i < d; ++i) x_[size_t(i)] += xb2_[size_t(i)];

        rmsnorm(xb_.data(), x_.data(), m.rmsFfn + L * D, d);
        const size_t H = size_t(c.hidden);
        matmul(h1_.data(), m.w1 + L * D * H, xb_.data(), c.hidden, d);
        matmul(h2_.data(), m.w3 + L * D * H, xb_.data(), c.hidden, d);
        for (size_t i = 0; i < H; ++i) h1_[i] = h1_[i] / (1.f + std::exp(-h1_[i])) * h2_[i];
        matmul(xb2_.data(), m.w2 + L * D * H, h1_.data(), d, c.hidden);
        for (int i = 0; i < d; ++i) x_[size_t(i)] += touch.mlp[L] * xb2_[size_t(i)];
    }
    rmsnorm(xb_.data(), x_.data(), m.rmsFinal, d);
    matmul(logits_.data(), m.classifier, xb_.data(), c.vocab, d);
    return logits_;
}

int Sampler::pick(const std::vector<float> &logits, int pos) const {
    const auto best = std::max_element(logits.begin(), logits.end());
    if (temperature <= 0.f) return int(best - logits.begin());
    // Anything this far below the favourite cannot survive the top-p cut in practice.
    std::vector<std::pair<float, int>> cand;
    float sum = 0.f;
    for (size_t i = 0; i < logits.size(); ++i) {
        const float p = std::exp((logits[i] - *best) / temperature);
        sum += p;
        if (p > 1e-6f) cand.emplace_back(p, int(i));
    }
    std::sort(cand.begin(), cand.end(), [](auto &a, auto &b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    float kept = 0.f, score = -std::numeric_limits<float>::infinity();
    int choice = cand.front().second;
    for (auto [p, id] : cand) {
        const uint64_t r = mix(mix(seed ^ mix(uint64_t(pos))) ^ uint64_t(id));
        const double u = (double(r >> 11) + 0.5) * 0x1p-53;
        const float s = std::log(p) - float(std::log(-std::log(u)));  // Gumbel-max
        if (s > score) score = s, choice = id;
        if ((kept += p) >= topP * sum) break;
    }
    return choice;
}

std::shared_ptr<const Tokenizer> Tokenizer::load(const std::string &path, int vocab, std::string &error) {
    std::ifstream in(path, std::ios::binary);
    auto t = std::make_shared<Tokenizer>();
    int32_t longest = 0;
    bool ok = bool(in.read(reinterpret_cast<char *>(&longest), 4));
    for (int i = 0; ok && i < vocab; ++i) {
        float score = 0;
        int32_t len = 0;
        ok = in.read(reinterpret_cast<char *>(&score), 4) && in.read(reinterpret_cast<char *>(&len), 4) && len >= 0 &&
             len <= 4096;
        std::string s(ok ? size_t(len) : 0, '\0');
        ok = ok && bool(in.read(s.data(), len));
        t->pieces_.push_back(std::move(s));
        t->scores_.push_back(score);
    }
    if (!ok) {
        error = "The storyteller's vocabulary is missing or damaged.";
        return nullptr;
    }
    t->sorted_.resize(size_t(vocab));
    std::iota(t->sorted_.begin(), t->sorted_.end(), 0);
    std::stable_sort(t->sorted_.begin(), t->sorted_.end(),
                     [&](int a, int b) { return t->pieces_[size_t(a)] < t->pieces_[size_t(b)]; });
    return t;
}

int Tokenizer::find(const std::string &s) const {
    auto it = std::lower_bound(sorted_.begin(), sorted_.end(), s,
                               [&](int id, const std::string &v) { return pieces_[size_t(id)] < v; });
    return it != sorted_.end() && pieces_[size_t(*it)] == s ? *it : -1;
}

std::vector<int> Tokenizer::encode(const std::string &text, bool bos) const {
    std::vector<int> ids;
    if (bos) ids.push_back(1);
    if (text.empty()) return ids;
    if (int space = find(" "); space >= 0) ids.push_back(space);
    for (size_t i = 0; i < text.size();) {
        size_t n = 1;
        while (n < 4 && i + n < text.size() && (uint8_t(text[i + n]) & 0xC0) == 0x80) ++n;
        if (int id = find(text.substr(i, n)); id >= 0)
            ids.push_back(id);
        else  // raw bytes follow <unk>, <s>, </s>
            for (size_t b = 0; b < n; ++b) ids.push_back(int(uint8_t(text[i + b])) + 3);
        i += n;
    }
    for (;;) {  // merge the best scoring neighbours until none are left
        float best = -1e10f;
        int id = -1;
        size_t at = 0;
        for (size_t i = 0; i + 1 < ids.size(); ++i) {
            const int m = find(pieces_[size_t(ids[i])] + pieces_[size_t(ids[i + 1])]);
            if (m >= 0 && scores_[size_t(m)] > best) best = scores_[size_t(m)], id = m, at = i;
        }
        if (id < 0) return ids;
        ids[at] = id;
        ids.erase(ids.begin() + long(at) + 1);
    }
}

std::string Tokenizer::decode(int previous, int token) const {
    if (token < 0 || size_t(token) >= pieces_.size() || token == 1 || token == 2) return {};
    std::string s = pieces_[size_t(token)];
    if (previous == 1 && !s.empty() && s[0] == ' ') s.erase(0, 1);
    if (s.size() == 6 && s.starts_with("<0x") && s[5] == '>') {
        try {
            return std::string(1, char(std::stoi(s.substr(3, 2), nullptr, 16)));
        } catch (...) {
        }
    }
    return s;
}

}  // namespace lacuna
