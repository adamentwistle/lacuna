// Runs the storyteller on its own thread and reports back on the main loop.
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

#include "teller.hpp"

namespace lacuna {

struct Scene {
    std::vector<Word> words;
    Take take;
    bool over = false, replaying = false;
    uint64_t mask = 0;  // keys that shaped the latest word
    unsigned story = 0; // changes with each new story, take or rewind
};

class Voice {
public:
    struct Listener {
        std::function<void()> ready;
        std::function<void(std::string)> failed;
        std::function<void(const Scene &)> scene;
        std::function<void(int word, std::array<float, kKeys>)> answer;
        std::function<void(std::string)> takeRefused;
    };
    Voice(std::string dataDir, Listener listener);
    ~Voice();
    void setKeys(uint64_t mask);
    void setPaused(bool paused);
    void begin(uint64_t seed, std::string opening);
    void begin(Take take);
    void restore(Take take);  // the whole story at once
    void open(std::string takeText);
    void rewind();
    void ask(int word);  // a newer question replaces an unanswered one

private:
    void run(std::stop_token stop);
    void post(std::function<void()> f);
    void enqueue(std::function<void(Teller &)> f, bool afresh = false);
    void publish(const Teller &t, uint64_t mask);

    std::string dataDir_;
    std::shared_ptr<Listener> listener_;
    std::mutex lock_;
    std::condition_variable_any wake_;
    std::deque<std::function<void(Teller &)>> jobs_;
    uint64_t keys_ = 0, struck_ = 0;
    int question_ = -1;
    bool paused_ = false;
    unsigned story_ = 0;
    int vocab_ = 0, context_ = 0;
    std::jthread thread_;
};

}  // namespace lacuna
