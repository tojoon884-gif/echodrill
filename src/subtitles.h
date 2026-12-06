// Subtitle loading and English/Korean pairing.
// Plain C++17 (no Qt) so it can be tested on its own.
#pragma once
#include <string>
#include <vector>

namespace sub {

enum class Lang { Unknown, English, Korean };

struct Cue {
    long startMs = 0;
    long endMs = 0;
    std::string text;  // UTF-8, lines separated by '\n'
};

struct Track {
    Lang lang = Lang::Unknown;
    std::string label;  // e.g. "ENCC" for SAMI classes, or the file name
    std::vector<Cue> cues;
};

// One practice sentence: an English cue plus the Korean text that overlaps it.
struct Item {
    long startMs = 0;
    long endMs = 0;
    std::string english;
    std::string korean;
};

// Converts raw file bytes to UTF-8 (handles BOMs, UTF-16, UTF-8, CP949/EUC-KR).
std::string toUtf8(const std::string& bytes);

// Parses a subtitle file's bytes. SAMI files can produce several tracks
// (one per language class); SRT/VTT produce one. nameHint is the file name,
// used to guess the language ("movie.ko.srt").
std::vector<Track> parse(const std::string& bytes, const std::string& nameHint);

// Pairs every English cue with the Korean cues that overlap it most.
std::vector<Item> pair(const std::vector<Cue>& english, const std::vector<Cue>& korean);

// Fixes common OCR mistakes in English subtitles ("l' m" -> "I'm", "T o" -> "To").
std::string cleanEnglish(const std::string& s);

bool containsHangul(const std::string& utf8);

}  // namespace sub
