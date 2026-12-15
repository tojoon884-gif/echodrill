#pragma once

// Decides when you have finished speaking, for the Mic window's auto-stop. No Qt, so it can be tested on real
// recordings (tests/pronounce_check.cpp).
//
// The sound is cut into 20 ms frames. A frame is speech when it is clearly louder than the room's background
// noise (about 12 dB above it). The background level is tracked all the time: it follows quiet stretches down
// quickly and rises only in frames that aren't speech, so talking and the odd click don't raise it.
// Speech only counts as begun after 300 ms of it, so a key press, a click or a cough doesn't start the
// countdown; and the recording ends only after a long pause (2 s by default) once speech has begun.

#include <cstddef>

namespace pron {

class VoiceDetector {
public:
    explicit VoiceDetector(int sampleRate);

    // Mono samples in -1..1, any number at a time.
    void feed(const float* samples, std::size_t count);

    bool speechStarted() const { return voicedMs_ >= kMinSpeechMs; }
    // Speech has begun and then `silenceMs` passed with none.
    bool finished(double silenceMs = kDefaultSilenceMs) const {
        return speechStarted() && msSinceVoice_ >= silenceMs;
    }
    double elapsedMs() const { return elapsedMs_; }
    double voicedMs() const { return voicedMs_; }
    double msSinceVoice() const { return msSinceVoice_; }
    float level() const { return level_; }       // the last frame's loudness (RMS, 0..1)
    float noiseFloor() const { return floor_; }

    static constexpr double kMinSpeechMs = 300;
    static constexpr double kDefaultSilenceMs = 2000;

private:
    void frame(float rms);

    int rate_;
    std::size_t frameLen_;
    double frameMs_;
    double sum_ = 0;          // sum of squares of the frame being filled
    std::size_t filled_ = 0;
    float floor_ = -1.f;      // background noise level; < 0 until the first frame
    float level_ = 0.f;
    double elapsedMs_ = 0, voicedMs_ = 0, msSinceVoice_ = 0;
};

}  // namespace pron
