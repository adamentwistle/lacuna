#include "teller.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <sstream>

namespace lacuna {
namespace {
constexpr int kBos = 1, kEos = 2;
constexpr const char *kMagic = "lacuna take 1";

Touch pushed(const Config &c, uint64_t mask) {
    Touch t(c);
    for (int i = 0; i < std::min(kKeys, c.totalHeads()); ++i)
        if (mask >> i & 1) t.head[size_t(i)] = kPush[size_t(i)];
    return t;
}
bool startsWord(const std::string &s) { return !s.empty() && (s[0] == ' ' || s[0] == '\n'); }
std::string trimmed(const std::string &s) {
    const size_t a = s.find_first_not_of(" \n"), b = s.find_last_not_of(" \n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
// The share of chances on which two minds disagree about the next token (total variation).
float distance(const std::vector<float> &a, const std::vector<float> &b, float temperature) {
    const float ta = *std::max_element(a.begin(), a.end()), tb = *std::max_element(b.begin(), b.end()), k = 1 / std::max(temperature, .05f);
    thread_local std::vector<float> pa, pb;
    pa.resize(a.size()), pb.resize(b.size());
    float za = 0, zb = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        const float x = (a[i] - ta) * k, y = (b[i] - tb) * k;
        za += pa[i] = x > -16 ? std::exp(x) : 0, zb += pb[i] = y > -16 ? std::exp(y) : 0;
    }
    float apart = 0;
    for (size_t i = 0; i < a.size(); ++i) apart += std::fabs(pa[i] / za - pb[i] / zb);
    return std::clamp(apart / 2, 0.f, 1.f);
}
double logProb(const std::vector<float> &l, int id) {
    const float top = *std::max_element(l.begin(), l.end());
    double z = 0;
    for (float v : l) z += std::exp(double(v - top));
    return double(l[size_t(id)] - top) - std::log(z);
}
}  // namespace

std::string validUtf8(const std::string &s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        const auto c = uint8_t(s[i]);
        const size_t n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
        bool ok = n && i + n <= s.size() && c != 0;
        for (size_t k = 1; ok && k < n; ++k) ok = (uint8_t(s[i + k]) & 0xC0) == 0x80;
        if (ok && n == 3) ok = !(c == 0xE0 && uint8_t(s[i + 1]) < 0xA0) && !(c == 0xED && uint8_t(s[i + 1]) > 0x9F);
        if (ok && n == 4) ok = !(c == 0xF0 && uint8_t(s[i + 1]) < 0x90) && !(c == 0xF4 && uint8_t(s[i + 1]) > 0x8F);
        if (ok) out += s.substr(i, n), i += n;
        else out += "·", ++i;  // a byte that is no letter in any script
    }
    return out;
}

Teller::Teller(std::shared_ptr<const Model> model, std::shared_ptr<const Tokenizer> tok)
    : model_(std::move(model)), tok_(std::move(tok)), none_(model_->cfg), intact_(model_), altered_(model_) {}

void Teller::begin(uint64_t seed, const std::string &opening) {
    Take t;
    t.seed = seed;
    auto ids = tok_->encode(opening);
    ids.erase(ids.begin());
    // Leave the storyteller room to say something of its own.
    if (const size_t room = size_t(model_->cfg.context) / 2; ids.size() > room) ids.resize(room);
    t.tokens = ids;
    t.masks.assign(ids.size(), 0);
    t.openingTokens = int(ids.size());
    begin(t);
    while (int(tokens_.size()) < openingTokens_) next(0);
}

void Teller::begin(const Take &take) {
    script_ = take;
    cursor_ = 0;
    openingTokens_ = take.openingTokens;
    sampler_ = Sampler{take.seed};
    tokens_.clear(), masks_.clear(), words_.clear();
    lastMask_ = 0;
    over_ = false;
    intact_.step(kBos, 0, none_);
}

bool Teller::next(uint64_t mask) {
    if (over_) return false;
    const int pos = int(tokens_.size());  // logits at `pos` choose the token that lands at pos + 1
    const int previous = tokens_.empty() ? kBos : tokens_.back();
    if (replaying()) mask = script_.masks[cursor_];
    if (mask) {
        // A fresh hold starts from a healthy mind that has read the same words.
        if (!lastMask_) altered_ = intact_;
        altered_.step(previous, pos, pushed(model_->cfg, mask));
    }
    lastMask_ = mask;
    const int plain = sampler_.pick(intact_.logits(), pos);
    int token = mask ? sampler_.pick(altered_.logits(), pos) : plain;
    const bool opening = pos < openingTokens_;
    if (replaying()) token = script_.tokens[cursor_++];
    if (token == kBos || token == kEos) {
        over_ = true;
        return false;
    }
    const float strain = mask && !opening ? distance(intact_.logits(), altered_.logits(), sampler_.temperature) : 0.f;
    feed(token, mask, opening || !mask ? token : plain, opening, strain);
    const auto &t = words_.empty() ? std::string{} : words_.back().text;
    const bool sentence = !t.empty() && (t.back() == '.' || t.back() == '!' || t.back() == '?' || t.back() == '"');
    const int n = int(tokens_.size()), room = model_->cfg.context;
    if (n + 1 >= room || (!replaying() && !opening && n + 30 >= room && sentence)) over_ = true;
    else intact_.step(token, n, none_);
    return true;
}

// Lets the undisturbed mind finish the word it was about to say.
std::string Teller::wholeWord(int token) const {
    const int at = int(tokens_.size());
    std::string word = tok_->decode(tokens_.empty() ? kBos : tokens_.back(), token);
    if (token == kBos || token == kEos) return "";
    if (trimmed(word).empty() || !std::isalnum(uint8_t(word.back()))) return trimmed(word);
    Mind mind = intact_;
    int last = token;
    for (int i = 1; i < 6 && at + i < model_->cfg.context; ++i) {
        const int t = sampler_.pick(mind.step(last, at + i, none_), at + i);
        const std::string piece = tok_->decode(last, t);
        if (piece.empty() || !(std::isalnum(uint8_t(piece[0])) || piece[0] == '\'' || uint8_t(piece[0]) >= 0x80)) break;
        word += piece;
        last = t;
    }
    return trimmed(word);
}

void Teller::feed(int token, uint64_t mask, int intactToken, bool opening, float strain) {
    const int previous = tokens_.empty() ? kBos : tokens_.back(), pos = int(tokens_.size());
    const std::string piece = tok_->decode(previous, token);
    const bool changed = token != intactToken;
    const bool blank = trimmed(piece).empty();
    const int lines = int(std::count(piece.begin(), piece.end(), '\n'));
    const bool afterBlank = !words_.empty() && words_.back().text.empty();
    std::string wanted, soFar = words_.empty() ? "" : words_.back().text;
    if (changed) {
        const std::string next = tok_->decode(previous, intactToken);
        wanted = validUtf8(wholeWord(intactToken));
        // It wanted to finish the word before: show that word whole, never a fragment or a lone comma.
        const bool joins = !next.empty() && (std::isalnum(uint8_t(next[0])) || uint8_t(next[0]) >= 0x80 || next[0] == '\'');
        if (!startsWord(next) && !afterBlank && !wanted.empty() && (joins || !startsWord(piece) || (!soFar.empty() && std::isalnum(uint8_t(soFar.back()))))) wanted = validUtf8(soFar) + wanted;
    }
    if (blank) {  // spacing only: remembered on an empty word that the next piece fills
        if (!afterBlank) words_.push_back({"", "", 0, pos, pos, 0, false, opening, 0, 0});
        words_.back().breaks += lines;
        words_.back().last = pos;
    } else {
        if (words_.empty() || (startsWord(piece) && !afterBlank)) words_.push_back({"", "", 0, pos, pos, 0, false, opening, 0, 0});
        words_.back().text += trimmed(piece);
        words_.back().last = pos;
        words_.back().breaks += lines;
    }
    Word &w = words_.back();
    w.pressed |= mask;
    w.strain = std::max(w.strain, strain);
    if (changed) {
        if (!w.altered) w.intact = wanted;
        w.altered = true;
        w.held |= mask;
    }
    tokens_.push_back(token);
    masks_.push_back(mask);
}

bool Teller::rewind() {
    size_t n = masks_.size();
    while (n > 0 && !masks_[n - 1]) --n;
    if (!n) return false;
    while (n > 0 && masks_[n - 1]) --n;
    Take t = take();
    t.tokens.resize(n), t.masks.resize(n);
    begin(t);
    while (replaying()) next(0);
    return true;
}

Take Teller::take() const {
    Take t;
    t.seed = script_.seed;
    t.openingTokens = openingTokens_;
    t.tokens = tokens_;
    t.masks = masks_;
    return t;
}

std::array<float, kKeys> Teller::ask(const Word &word) const {
    std::array<float, kKeys> out{};
    // The cache already holds this story, so any earlier moment can be thought again.
    Mind mind = intact_;
    const int last = std::min(word.last, word.first + 3);
    for (int p = word.first; p <= last; ++p) {
        const int before = p ? tokens_[size_t(p - 1)] : kBos, said = tokens_[size_t(p)];
        for (int h = 0; h < std::min(kKeys, model_->cfg.totalHeads()); ++h) {
            Touch t = none_;
            t.head[size_t(h)] = 0;
            out[size_t(h)] -= float(logProb(mind.step(before, p, t), said));
        }
        const float base = float(logProb(mind.step(before, p, none_), said));
        for (float &v : out) v += base;
    }
    return out;
}

std::string Take::save() const {
    std::ostringstream o;
    o << kMagic << "\nseed " << seed << "\nopening " << openingTokens << "\n";
    for (size_t i = 0; i < tokens.size(); ++i) {
        if (!i || masks[i] != masks[i - 1]) o << (i ? "\n" : "") << "keys " << std::hex << masks[i] << std::dec;
        o << ' ' << tokens[i];
    }
    o << "\nend\n";
    return o.str();
}

std::optional<Take> Take::parse(const std::string &text, int vocab, int context, std::string &error) {
    std::istringstream in(text);
    std::string line, word;
    auto bad = [&](const char *why) { error = why; return std::nullopt; };
    if (!std::getline(in, line) || line != kMagic) return bad("This is not a Lacuna take.");
    Take t;
    auto number = [](const std::string &s, auto &v, int base = 10) {
        auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v, base);
        return !s.empty() && ec == std::errc{} && p == s.data() + s.size();
    };
    std::string a, b, c, d;
    if (!(in >> a >> b >> c >> d) || a != "seed" || !number(b, t.seed) || c != "opening" || !number(d, t.openingTokens))
        return bad("This take is damaged: its first lines cannot be read.");
    std::getline(in, line);
    bool ended = false;
    while (std::getline(in, line)) {
        std::istringstream l(line);
        if (!(l >> word)) continue;
        if (word == "end") { ended = true; break; }
        uint64_t mask = 0;
        if (word != "keys" || !(l >> word) || !number(word, mask, 16) || mask >> kKeys)
            return bad("This take is damaged: a line of keys cannot be read.");
        while (l >> word) {
            int id = 0;
            if (!number(word, id) || id < 3 || id >= vocab) return bad("This take is damaged: it holds a word that does not exist.");
            t.tokens.push_back(id);
            t.masks.push_back(mask);
            if (int(t.tokens.size()) >= context) return bad("This take is longer than any story can be.");
        }
    }
    if (!ended) return bad("This take is cut short.");
    if (t.openingTokens < 0 || size_t(t.openingTokens) > t.tokens.size()) return bad("This take is damaged: its opening does not fit.");
    return t;
}

}  // namespace lacuna
