// Tells one story, word by word, with some heads pushed the wrong way.
#pragma once
#include <array>
#include <optional>
#include <string>
#include <vector>

#include "engine.hpp"
#include "keymap.hpp"

namespace lacuna {

struct Word {
    std::string text;    // as told, without the space before it
    std::string intact;  // whole word the undisturbed mind would have said here, if different
    uint64_t held = 0;   // keys that were down when it went astray
    int first = 0, last = 0;  // token positions
    int breaks = 0;      // new lines before it
    bool altered = false, opening = false;
    uint64_t pressed = 0;  // keys that were down while it was said, whether or not it changed
    float strain = 0;    // how far apart the two minds were over it, 0 to 1
    bool operator==(const Word &) const = default;
};

// Everything needed to tell the same story again.
struct Take {
    uint64_t seed = 1;
    int openingTokens = 0;
    std::vector<int> tokens;      // token i was fed or said at position i + 1
    std::vector<uint64_t> masks;  // keys down when token i was chosen
    std::string save() const;
    static std::optional<Take> parse(const std::string &text, int vocab, int context, std::string &error);
    bool operator==(const Take &) const = default;
};

class Teller {
public:
    Teller(std::shared_ptr<const Model> model, std::shared_ptr<const Tokenizer> tok);
    void begin(uint64_t seed, const std::string &opening);
    void begin(const Take &take);         // told again with the same words, via next()
    bool next(uint64_t mask);             // says one token; false once the story is over
    bool over() const { return over_; }
    bool replaying() const { return cursor_ < script_.tokens.size(); }
    uint64_t scriptMask() const { return replaying() ? script_.masks[cursor_] : 0; }
    bool rewind();                        // back to just before the last hold; false if there was none
    const std::vector<Word> &words() const { return words_; }
    Take take() const;
    // How much less likely the word becomes when each head alone falls silent, in nats.
    std::array<float, kKeys> ask(const Word &word) const;

private:
    void feed(int token, uint64_t mask, int intactToken, bool opening, float strain);
    std::string wholeWord(int token) const;

    std::shared_ptr<const Model> model_;
    std::shared_ptr<const Tokenizer> tok_;
    Touch none_;
    Mind intact_, altered_;
    Sampler sampler_;
    std::vector<int> tokens_;
    std::vector<uint64_t> masks_;
    std::vector<Word> words_;
    Take script_;
    size_t cursor_ = 0;
    int openingTokens_ = 0;
    uint64_t lastMask_ = 0;
    bool over_ = false;
};

std::string validUtf8(const std::string &s);  // replaces broken sequences

}  // namespace lacuna
