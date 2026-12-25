#include "sound.hpp"

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <numbers>

namespace lacuna {
namespace {
// Six stages from low to high, six voices each, all from one open D chord with a ninth.
float pitch(int i) {
    constexpr int notes[36] = {-31, -24, -19, -12, -7,  0,   -24, -19, -12, -10, -7,  0,   -19, -12, -8, -5, 0, 2,
                               -12, -7,  -5,  0,   4,   7,   -7,  0,   4,   7,   12,  14,  0,   7,   12, 14, 16, 19};
    return 293.66f * std::pow(2.f, float(notes[i]) / 12.f);
}
}  // namespace

void Sound::render(float *out, int frames, int rate, Synth &s) {
    static const auto pitches = [] { std::array<float, 36> p{}; for (int i = 0; i < 36; ++i) p[size_t(i)] = pitch(i); return p; }();
    const float dt = 1.f / float(rate);
    const float glide = 1.f - std::exp(-dt / .06f), swell = 1.f - std::exp(-dt / .35f);
    std::array<float, 36> slow;  // changes far too slowly to need every sample
    for (int i = 0; i < 36; ++i) slow[size_t(i)] = float(std::sin(s.time * (.31 + .037 * i) + i));
    for (int n = 0; n < frames; ++n) {
        s.level += ((s.audible ? 1.f : 0.f) - s.level) * swell;
        s.time += double(dt);
        float mix = 0, strain = 0;
        s.drag += (s.pull - s.drag) * glide;
        for (const float b : s.bend) strain = std::max(strain, b);
        for (int i = 0; i < 36; ++i) {
            const bool down = s.held >> i & 1;
            s.bend[i] += ((down ? 1.f : 0.f) - s.bend[i]) * glide;
            const float f = pitches[size_t(i)] * (1.f - (.012f + .075f * s.drag) * s.bend[i]);  // from a shade to more than a semitone flat
            s.phase[i] += double(f * dt);
            s.phase[i] -= std::floor(s.phase[i]);
            const float breath = .6f + .4f * slow[size_t(i)];
            const float tone = std::sin(2 * std::numbers::pi_v<float> * float(s.phase[i]));
            // The rest of the chord steps back so that the bent voice is plainly heard.
            mix += tone * (breath * (1.f - .45f * strain) + 6.f * s.bend[i]) * std::sqrt(110.f / (110.f + pitches[size_t(i)]));
        }
        const float v = std::tanh(mix * .0075f * s.level);
        out[2 * n] = out[2 * n + 1] = v;
    }
}

struct Sound::Impl {
    pw_thread_loop *loop{};
    pw_stream *stream{};
    Synth synth;
    std::atomic<uint64_t> held{0};
    std::atomic<float> pull{0};
    std::atomic<bool> audible{false}, failed{false};
    bool tried = false, active = false;

    static void process(void *data) {
        auto *me = static_cast<Impl *>(data);
        pw_buffer *b = pw_stream_dequeue_buffer(me->stream);
        if (!b) return;
        spa_data &d = b->buffer->datas[0];
        if (d.data) {
            uint32_t frames = d.maxsize / 8;
            if (b->requested) frames = std::min(frames, uint32_t(b->requested));
            me->synth.held = me->held, me->synth.audible = me->audible, me->synth.pull = me->pull;
            render(static_cast<float *>(d.data), int(frames), 48000, me->synth);
            d.chunk->offset = 0, d.chunk->stride = 8, d.chunk->size = frames * 8;
        }
        pw_stream_queue_buffer(me->stream, b);
    }
    static void changed(void *data, pw_stream_state, pw_stream_state now, const char *) {
        if (now == PW_STREAM_STATE_ERROR) static_cast<Impl *>(data)->failed = true;
    }
    void start() {
        tried = true;
        pw_init(nullptr, nullptr);
        loop = pw_thread_loop_new("lacuna-sound", nullptr);
        if (!loop) { failed = true; return; }
        static const pw_stream_events events = [] { pw_stream_events e{}; e.version = PW_VERSION_STREAM_EVENTS; e.state_changed = changed; e.process = process; return e; }();
        stream = pw_stream_new_simple(pw_thread_loop_get_loop(loop), "Lacuna",
            pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Playback", PW_KEY_MEDIA_ROLE, "Music", nullptr), &events, this);
        uint8_t space[1024];
        spa_pod_builder pod{};
        spa_pod_builder_init(&pod, space, sizeof space);
        spa_audio_info_raw info{};
        info.format = SPA_AUDIO_FORMAT_F32, info.rate = 48000, info.channels = 2;
        info.position[0] = SPA_AUDIO_CHANNEL_FL, info.position[1] = SPA_AUDIO_CHANNEL_FR;
        const spa_pod *params[] = {spa_format_audio_raw_build(&pod, SPA_PARAM_EnumFormat, &info)};
        if (!stream || pw_stream_connect(stream, PW_DIRECTION_OUTPUT, PW_ID_ANY, pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS), params, 1) < 0 ||
            pw_thread_loop_start(loop) < 0) failed = true;
        active = true;
    }
    ~Impl() {
        if (loop) pw_thread_loop_stop(loop);
        if (stream) pw_stream_destroy(stream);
        if (loop) pw_thread_loop_destroy(loop);
        if (tried) pw_deinit();
    }
};

Sound::Sound() : impl_(std::make_unique<Impl>()) {}
Sound::~Sound() = default;
bool Sound::failed() const { return impl_->failed; }
void Sound::play(uint64_t held, bool audible, float pull) {
    Impl &i = *impl_;
    i.held = held, i.audible = audible, i.pull = pull;
    if (audible && !i.tried) i.start();
    if (!i.stream || i.failed || i.active == audible) return;
    // Going quiet keeps the stream alive; the caller asks again once the fade is over.
    if (audible) {
        pw_thread_loop_lock(i.loop), pw_stream_set_active(i.stream, true), pw_thread_loop_unlock(i.loop);
        i.active = true;
    } else {
        pw_thread_loop_lock(i.loop);
        if (i.synth.level < .001f) pw_stream_set_active(i.stream, false), i.active = false;
        pw_thread_loop_unlock(i.loop);
    }
}
}  // namespace lacuna
