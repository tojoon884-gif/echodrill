#include "voicedetect.h"

#include <algorithm>
#include <cmath>

namespace pron {

VoiceDetector::VoiceDetector(int sampleRate)
    : rate_(std::max(1, sampleRate)),
      frameLen_(std::max<std::size_t>(1, std::size_t(rate_) / 50)),  // 20 ms
      frameMs_(1000.0 * double(frameLen_) / double(rate_)) {}

void VoiceDetector::feed(const float* samples, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
        sum_ += double(samples[i]) * samples[i];
        if (++filled_ == frameLen_) {
            frame(float(std::sqrt(sum_ / double(frameLen_))));
            sum_ = 0;
            filled_ = 0;
        }
    }
}

void VoiceDetector::frame(float rms) {
    level_ = rms;
    elapsedMs_ += frameMs_;
    if (floor_ < 0.f) floor_ = rms;
    // Speech: about 12 dB over the background, and above a level any real voice reaches even on a quiet mic.
    const bool voiced = rms > std::max(0.0025f, floor_ * 4.f);
    if (voiced) {
        voicedMs_ += frameMs_;
        msSinceVoice_ = 0;
    } else {
        msSinceVoice_ += frameMs_;
    }
    // Background: follows quieter sound down quickly, and rises (about 1 s to catch up with a louder room) only
    // after half a second with no speech. Within a sentence the quiet moments between syllables are short, so
    // they never raise the bar for your own voice.
    if (rms < floor_) floor_ = 0.8f * floor_ + 0.2f * rms;
    else if (!voiced && msSinceVoice_ > 500) floor_ += (rms - floor_) * 0.05f;
    floor_ = std::max(floor_, 1e-5f);
}

}  // namespace pron
