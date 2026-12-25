// A quiet chord of thirty-six voices. A held key drags its own voice flat, as far as it drags the story.
#pragma once
#include <cstdint>
#include <memory>
namespace lacuna {
class Sound {
public:
    Sound();
    ~Sound();
    void play(uint64_t held, bool audible, float pull = 0);  // starts the stream the first time it is audible
    bool failed() const;
    static void render(float *out, int frames, int rate, struct Synth &s);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
struct Synth {
    double phase[36]{};
    float bend[36]{}, level = 0;
    double time = 0;
    uint64_t held = 0;
    float pull = 0;  // 0 to 1, how far apart the two minds are
    float drag = 0;
    bool audible = false;
};
}  // namespace lacuna
