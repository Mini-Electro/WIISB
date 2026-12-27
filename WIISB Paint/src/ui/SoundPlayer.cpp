#include "ui/SoundPlayer.h"
#include "core/Sound.h"
#include <windows.h>
#include <mmsystem.h>

namespace wp {
struct SoundPlayer::Device {
    HWAVEOUT out = nullptr;
    std::vector<int16_t> pcm;
    WAVEHDR head[2]{};
    int heads = 0;
};

SoundPlayer::SoundPlayer() : m_d(std::make_unique<Device>()) {}
SoundPlayer::~SoundPlayer() { stop(); }
bool SoundPlayer::active() const { return m_d->out != nullptr; }

bool SoundPlayer::start(std::vector<int16_t> stereo, size_t from, bool loop) {
    stop();
    const size_t pairs = stereo.size() / 2;
    if (pairs == 0 || (from >= pairs && !loop)) return false;
    if (from >= pairs) from = 0;
    WAVEFORMATEX f{};
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = 2;
    f.nSamplesPerSec = kSoundRate;
    f.wBitsPerSample = 16;
    f.nBlockAlign = 4;
    f.nAvgBytesPerSec = kSoundRate * 4;
    if (waveOutOpen(&m_d->out, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) { m_d->out = nullptr; return false; }
    m_d->pcm = std::move(stereo);
    auto queue = [&](size_t first, bool repeat) {
        WAVEHDR& h = m_d->head[m_d->heads];
        h = {};
        h.lpData = reinterpret_cast<LPSTR>(m_d->pcm.data() + first * 2);
        h.dwBufferLength = DWORD((pairs - first) * 4);
        if (waveOutPrepareHeader(m_d->out, &h, sizeof h) != MMSYSERR_NOERROR) return false;
        ++m_d->heads;
        if (repeat) {
            h.dwFlags |= WHDR_BEGINLOOP | WHDR_ENDLOOP;
            h.dwLoops = 0xFFFFFFFFu;
        }
        return waveOutWrite(m_d->out, &h, sizeof h) == MMSYSERR_NOERROR;
    };
    bool ok = true;
    if (!loop) ok = queue(from, false);
    else {
        if (from) ok = queue(from, false);   // the rest of this time round, then all of it for ever
        ok = ok && queue(0, true);
    }
    if (!ok) stop();
    return ok;
}

void SoundPlayer::stop() {
    if (!m_d->out) return;
    waveOutReset(m_d->out);
    for (int i = 0; i < m_d->heads; ++i) waveOutUnprepareHeader(m_d->out, &m_d->head[i], sizeof(WAVEHDR));
    waveOutClose(m_d->out);
    m_d->out = nullptr;
    m_d->heads = 0;
    m_d->pcm.clear();
    m_d->pcm.shrink_to_fit();
}

double SoundPlayer::seconds() const {
    if (!m_d->out) return 0;
    MMTIME t{};
    t.wType = TIME_SAMPLES;
    if (waveOutGetPosition(m_d->out, &t, sizeof t) != MMSYSERR_NOERROR) return 0;
    if (t.wType == TIME_SAMPLES) return double(t.u.sample) / kSoundRate;
    if (t.wType == TIME_BYTES) return double(t.u.cb) / (kSoundRate * 4.0);
    return 0;
}
} // namespace wp
