#include "Sound.h"
#include <cmath>

namespace wp {
std::vector<int16_t> mixSounds(const std::vector<SoundClip>& clips, int frames, int fps) {
    const size_t total = soundSampleAt(std::max(0, frames), fps);
    std::vector<int16_t> out(total * 2, 0);
    for (const SoundClip& c : clips) {
        const size_t start = soundSampleAt(std::max(0, c.startFrame), fps);
        if (!c.pcm || start >= total) continue;
        const size_t n = std::min(c.samples(), total - start) * 2;
        const int volume = int(std::lround(std::clamp(c.volume, 0.f, kMaxSoundVolume) * 256.f));
        const int16_t* src = c.pcm->data();
        int16_t* dst = out.data() + start * 2;
        for (size_t i = 0; i < n; ++i) dst[i] = int16_t(std::clamp(dst[i] + ((src[i] * volume) >> 8), -32768, 32767));
    }
    return out;
}
} // namespace wp
