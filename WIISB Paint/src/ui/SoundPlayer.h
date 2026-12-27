// Plays the mixed sound of an animation through the default speakers (Windows waveOut).
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace wp {
class SoundPlayer {
public:
    SoundPlayer();
    ~SoundPlayer();
    // Plays `stereo` (48 kHz, left/right interleaved) from pair `from`; with `loop` it then repeats from the beginning.
    // False when there is nothing to play or no sound device; the animation then simply plays silently.
    bool start(std::vector<int16_t> stereo, size_t from, bool loop);
    void stop();
    bool active() const;
    double seconds() const;   // how much has been heard since start()
private:
    struct Device;
    std::unique_ptr<Device> m_d;
};
} // namespace wp
