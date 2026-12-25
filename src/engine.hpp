// A small Llama-family inference engine whose attention heads can be played.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace lacuna {

struct Config {
    int dim = 0, hidden = 0, layers = 0, heads = 0, kvHeads = 0, vocab = 0, context = 0;
    int headSize() const { return heads ? dim / heads : 0; }
    int totalHeads() const { return layers * heads; }
};

// Read-only weights in the llama2.c "legacy" float32 layout. Shared by every Mind.
class Model {
public:
    // Returns nullptr and fills `error` with a readable reason if the file is unusable.
    static std::shared_ptr<const Model> load(const std::string &path, std::string &error);

    Config cfg;
    const float *embedding{}, *rmsAtt{}, *wq{}, *wk{}, *wv{}, *wo{};
    const float *rmsFfn{}, *w1{}, *w2{}, *w3{}, *rmsFinal{}, *classifier{};

private:
    std::vector<float> data_;
};

// What is done to the model while it thinks. 1 is untouched, 0 is silence.
struct Touch {
    std::vector<float> head;  // layers * heads
    std::vector<float> mlp;   // layers
    explicit Touch(const Config &c) : head(size_t(c.totalHeads()), 1.f), mlp(size_t(c.layers), 1.f) {}
    bool untouched() const;
};

// Average output of every head, used to replace a head with its typical value.
using HeadMeans = std::vector<float>;  // layers * heads * headSize

// One running copy of the model: a KV cache and the logits for the next token.
class Mind {
public:
    explicit Mind(std::shared_ptr<const Model> model);
    // Feed `token` at `pos`. Returns the logits for pos + 1, valid until the next call.
    const std::vector<float> &step(int token, int pos, const Touch &touch, const HeadMeans *means = nullptr);
    const std::vector<float> &logits() const { return logits_; }
    // Raw output of each head from the last step, before gain. layers * heads * headSize.
    const std::vector<float> &headOutputs() const { return headOut_; }
    const Model &model() const { return *model_; }

private:
    std::shared_ptr<const Model> model_;
    std::vector<float> x_, xb_, xb2_, h1_, h2_, q_, z_, att_, keys_, values_, logits_, headOut_;
};

// Chooses words with noise tied to (seed, position, token), so two minds given the
// same noise differ only where their opinions differ.
struct Sampler {
    uint64_t seed = 1;
    float temperature = 0.8f;  // 0 is greedy
    float topP = 0.9f;
    int pick(const std::vector<float> &logits, int pos) const;
};

class Tokenizer {
public:
    static std::shared_ptr<const Tokenizer> load(const std::string &path, int vocab, std::string &error);
    std::vector<int> encode(const std::string &text, bool bos = true) const;
    // Bytes that `token` adds after `previous`.
    std::string decode(int previous, int token) const;

private:
    std::vector<std::string> pieces_;
    std::vector<float> scores_;
    std::vector<int> sorted_;
    int find(const std::string &s) const;
};

}  // namespace lacuna
