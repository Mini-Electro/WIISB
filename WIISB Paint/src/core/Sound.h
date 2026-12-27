// Sound in an animation: clips of decoded audio, each starting on a frame. No GUI or Windows dependencies.
#pragma once
#include <QString>
#include <QtGlobal>
#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace wp {
constexpr int kSoundRate = 48000;                                   // every clip is kept as 48 kHz stereo 16-bit
constexpr int kMaxSounds = 32;
constexpr size_t kMaxSoundSamples = size_t(kSoundRate) * 60 * 10;   // one clip: 10 minutes (left/right pairs)
constexpr size_t kMaxTotalSoundSamples = kMaxSoundSamples * 3;      // all clips together: 30 minutes
constexpr float kMaxSoundVolume = 2.f;

using SoundData = std::shared_ptr<const std::vector<int16_t>>;      // interleaved left/right; never changed once made

struct SoundClip {
    int id = 0;
    QString name;
    int startFrame = 0;
    float volume = 1.f;
    SoundData pcm;
    size_t samples() const { return pcm ? pcm->size() / 2 : 0; }
    double seconds() const { return double(samples()) / kSoundRate; }
    // How many animation frames it lasts, rounded up.
    int lengthInFrames(int fps) const { return int((qint64(samples()) * fps + kSoundRate - 1) / kSoundRate); }
    bool operator==(const SoundClip& o) const { return id == o.id && startFrame == o.startFrame && volume == o.volume && name == o.name && pcm == o.pcm; }
};

// The left/right pair at which animation frame `frame` begins.
inline size_t soundSampleAt(int frame, int fps) { return size_t(qint64(frame) * kSoundRate / std::max(1, fps)); }

// The sound of a whole animation: exactly frames / fps seconds, stereo 16-bit. Clips are added together and held
// inside the 16-bit range; whatever runs past the last frame is left out.
std::vector<int16_t> mixSounds(const std::vector<SoundClip>& clips, int frames, int fps);
} // namespace wp
