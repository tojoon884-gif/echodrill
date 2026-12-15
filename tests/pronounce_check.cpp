// Checks the pronunciation scorer (src/pronounce.cpp) without the GUI.
//   ./pronounce_check                      run the built-in checks
//   ./pronounce_check "sentence" "heard"   score one pair and print the result
//   ./pronounce_check --wav file.wav       when auto-stop would end a recording of this file (16-bit mono WAV)
#include "../src/pronounce.h"
#include "../src/voicedetect.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

using namespace pron;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAILED line %d: %s\n", __LINE__, #cond);      \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static const char* kindName(Kind k) {
    switch (k) {
    case Kind::Good: return "good";
    case Kind::Close: return "close";
    case Kind::Wrong: return "wrong";
    default: return "missed";
    }
}

static void print(const Result& r) {
    std::printf("score %d%%  (good %d, close %d, wrong %d, missed %d, extra %zu)\n", r.percent, r.good, r.close,
                r.wrong, r.missed, r.extra.size());
    for (const auto& w : r.words)
        std::printf("  %-14s %-7s heard \"%s\" (%.2f)\n", w.target.c_str(), kindName(w.kind), w.heard.c_str(),
                    double(w.confidence));
    for (const auto& e : r.extra) std::printf("  extra: %s\n", e.c_str());
}


// ---- auto-stop (VoiceDetector) on made-up sound: 16 kHz, quiet room noise, "speech" = a buzzing tone

constexpr int kRate = 16000;

struct Sound {
    std::vector<float> s;
    std::mt19937 rng{7};
    void noise(double ms, float amp = 0.002f) {
        std::normal_distribution<float> n(0.f, amp);
        for (int i = 0; i < int(ms * kRate / 1000); ++i) s.push_back(n(rng));
    }
    void speech(double ms, float amp) {
        std::normal_distribution<float> n(0.f, 0.002f);
        for (int i = 0; i < int(ms * kRate / 1000); ++i) {
            const double t = double(i) / kRate;
            const double syllables = 0.6 + 0.4 * std::sin(2 * 3.14159 * 4 * t);  // 4 syllables a second
            s.push_back(float(amp * syllables * std::sin(2 * 3.14159 * 180 * t)) + n(rng));
        }
    }
    void click(float amp = 0.8f) {
        for (int i = 0; i < kRate / 50; ++i) s.push_back(i % 2 ? amp : -amp);  // 20 ms
    }
};

// Feeds the sound in 10 ms pieces, like the microphone. Returns when auto-stop would fire (ms), or -1.
static double stopTime(const std::vector<float>& s, int rate, double silenceMs = pron::VoiceDetector::kDefaultSilenceMs) {
    pron::VoiceDetector d(rate);
    const size_t step = size_t(rate / 100);
    for (size_t i = 0; i < s.size(); i += step) {
        d.feed(s.data() + i, std::min(step, s.size() - i));
        if (d.finished(silenceMs)) return d.elapsedMs();
    }
    return -1;
}

static void checkVoiceDetector() {
    {  // a sentence with a 1.2 s pause in the middle: no stop in the pause, stop ~2 s after the end
        Sound x;
        x.noise(500);
        x.speech(1500, 0.08f);
        x.noise(1200);
        x.speech(1500, 0.08f);
        x.noise(4000);
        const double t = stopTime(x.s, kRate);
        CHECK(t > 4700 + 1900 && t < 4700 + 2300);
    }
    {  // the Space key click at the start, then nothing: never counts as speech, never stops
        Sound x;
        x.click();
        x.noise(6000);
        CHECK(stopTime(x.s, kRate) < 0);
    }
    {  // a click, a long silence before speaking (2.5 s), then the sentence: does not stop before you speak
        Sound x;
        x.click();
        x.noise(2500);
        x.speech(2000, 0.08f);
        x.noise(3000);
        const double t = stopTime(x.s, kRate);
        CHECK(t > 4500 + 1900 && t < 4500 + 2300);
    }
    {  // a quiet voice on a quiet mic is still speech
        Sound x;
        x.noise(500, 0.0008f);
        x.speech(2000, 0.012f);
        x.noise(3000, 0.0008f);
        const double t = stopTime(x.s, kRate);
        if (!(t > 2500 + 1900 && t < 2500 + 2300)) std::printf("quiet: %.0f\n", t);
        CHECK(t > 2500 + 1900 && t < 2500 + 2300);
    }
    {  // a long sentence (8 s) doesn't raise the background until the voice counts as silence
        Sound x;
        x.noise(500);
        x.speech(8000, 0.05f);
        x.noise(3000);
        const double t = stopTime(x.s, kRate);
        if (!(t > 8500 + 1900 && t < 8500 + 2300)) std::printf("long: %.0f\n", t);
        CHECK(t > 8500 + 1900 && t < 8500 + 2300);
    }
    {  // a noisy room: hum at 0.01 all along, voice at 0.08
        Sound x;
        x.noise(1000, 0.01f);
        x.speech(2000, 0.08f);
        x.noise(3000, 0.01f);
        const double t = stopTime(x.s, kRate);
        if (!(t > 3000 + 1700 && t < 3000 + 2300)) std::printf("noisy: %.0f\n", t);
        CHECK(t > 3000 + 1700 && t < 3000 + 2300);
    }
}

// A 16-bit PCM WAV file as mono floats (first channel). False if it can't be read.
static bool readWav(const char* path, std::vector<float>& out, int& rate) {
    std::ifstream f(path, std::ios::binary);
    std::vector<char> b((std::istreambuf_iterator<char>(f)), {});
    if (b.size() < 44 || std::memcmp(b.data(), "RIFF", 4) != 0) return false;
    int channels = 1, bits = 16;
    size_t pos = 12;
    while (pos + 8 <= b.size()) {
        uint32_t len;
        std::memcpy(&len, &b[pos + 4], 4);
        if (std::memcmp(&b[pos], "fmt ", 4) == 0) {
            uint16_t ch, bps;
            uint32_t sr;
            std::memcpy(&ch, &b[pos + 10], 2);
            std::memcpy(&sr, &b[pos + 12], 4);
            std::memcpy(&bps, &b[pos + 22], 2);
            channels = ch;
            rate = int(sr);
            bits = bps;
        } else if (std::memcmp(&b[pos], "data", 4) == 0) {
            if (bits != 16) return false;
            const size_t n = std::min<size_t>(len, b.size() - pos - 8) / 2;
            for (size_t i = 0; i < n; i += size_t(channels)) {
                int16_t v;
                std::memcpy(&v, &b[pos + 8 + i * 2], 2);
                out.push_back(float(v) / 32768.f);
            }
            return true;
        }
        pos += 8 + len + (len & 1);
    }
    return false;
}

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "--wav") == 0) {
        std::vector<float> s;
        int rate = 0;
        if (!readWav(argv[2], s, rate)) {
            std::printf("cannot read %s (16-bit PCM WAV)\n", argv[2]);
            return 1;
        }
        const double len = 1000.0 * double(s.size()) / rate;
        // the file, then 3 s of silence, as if you stopped talking at its end
        s.resize(s.size() + size_t(rate) * 3, 0.f);
        const double t = stopTime(s, rate);
        std::printf("%.1f s of sound; auto-stop %s\n", len / 1000,
                    t < 0 ? "never fires" : (t < len ? "fires TOO EARLY" : "fires after the end"));
        if (t >= 0) std::printf("  at %.2f s (%.2f s after the end of the file)\n", t / 1000, (t - len) / 1000);
        return t >= len ? 0 : 1;
    }
    if (argc == 3) {
        print(score(argv[1], heardFromText(argv[2])));
        return 0;
    }

    // Exactly right, whatever the case and punctuation.
    {
        const Result r = score("Ask not what your country can do for you.",
                               heardFromText("ask not what your country can do for you"));
        CHECK(r.percent == 100 && r.good == 9);
    }
    // Contractions and quotes: "Don't" matches "dont" / "don't".
    {
        const Result r = score("\"Don't worry, I'm fine!\"", heardFromText("Don't worry, I'm fine."));
        CHECK(r.percent == 100);
    }
    // Numbers: whisper writes digits, subtitles often spell them out.
    {
        const Result r = score("I have two cats and twenty five dogs.", heardFromText("I have 2 cats and 25 dogs."));
        CHECK(r.percent == 100);
        const Result s = score("It's 25 dollars.", heardFromText("It's twenty-five dollars."));
        CHECK(s.percent == 100);
    }
    // One word almost right: Close, half credit.
    {
        const Result r = score("I walked home", heardFromText("I walk home"));
        CHECK(r.words.size() == 3 && r.words[1].kind == Kind::Close && r.words[1].heard == "walk");
        CHECK(r.percent == 83);  // (2 + 0.5) / 3
    }
    // A wrong word, a missed word, an extra word.
    {
        const Result r = score("She sells sea shells", heardFromText("she tells shells today"));
        CHECK(r.words[1].kind == Kind::Close);   // tells ~ sells
        CHECK(r.words[2].kind == Kind::Missed);  // sea
        CHECK(r.words[3].kind == Kind::Good);
        CHECK(r.extra.size() == 1 && r.extra[0] == "today");
        // what a listener hears: she / tells (almost) / shells / today (extra)
        CHECK(r.heardKinds.size() == 4 && r.heardKinds[0] == Kind::Good && r.heardKinds[1] == Kind::Close &&
              r.heardKinds[2] == Kind::Good && r.heardKinds[3] == Kind::Wrong);
        const Result w = score("Pass the salt", heardFromText("pass the pepper"));
        CHECK(w.words[2].kind == Kind::Wrong && w.words[2].heard == "pepper");
    }
    // Heard right, but the recognizer was unsure: Close.
    {
        const Result r = score("Thank you", {{"Thank", 0.95f}, {"you", 0.3f}});
        CHECK(r.words[0].kind == Kind::Good && r.words[1].kind == Kind::Close);
        CHECK(r.heardKinds[1] == Kind::Close);
    }
    // Nothing heard.
    {
        const Result r = score("Hello there", {});
        CHECK(r.percent == 0 && r.missed == 2);
    }
    // Dialogue dashes and music marks are not words.
    {
        const Result r = score("- Hi. - Hello! \xE2\x99\xAA", heardFromText("Hi hello"));
        CHECK(r.words.size() == 2 && r.percent == 100);
        CHECK(splitWords("well-known wait--what").size() == 3);
    }

    checkVoiceDetector();

    if (failures) {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("pronounce checks passed\n");
    return 0;
}
