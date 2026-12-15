#pragma once

// Pronunciation scoring: compares the sentence you were meant to say with what the speech recognizer
// (whisper.cpp) heard, word by word. No Qt here, so it can be checked on its own (tests/pronounce_check.cpp).
//
// How a word is judged:
//   Good   - heard as written, and the recognizer was sure of it
//   Close  - heard almost right ("walk" for "walked"), or heard right but the recognizer was unsure
//            (a mumbled or accented word it had to guess)
//   Wrong  - something else was heard in its place
//   Missed - nothing was heard for it
// Words heard that are not in the sentence count as extra.
//
// Score = 100 x (Good + Close/2) / (words in the sentence + extra words/2), rounded.

#include <string>
#include <vector>

namespace pron {

// One word as the recognizer heard it, with its confidence 0..1 (1 when unknown).
struct Heard {
    std::string text;
    float confidence = 1.f;
};

enum class Kind { Good, Close, Wrong, Missed };

struct WordResult {
    std::string target;     // the word as written in the sentence (punctuation kept, for display)
    std::string heard;      // what was heard in its place ("" when missed)
    Kind kind = Kind::Missed;
    float confidence = 0.f; // of the heard word
};

struct Result {
    std::vector<WordResult> words;   // one per word of the sentence, in order
    std::vector<std::string> extra;  // heard words that match nothing in the sentence
    // One per heard word, in order, for showing "what a listener hears": Good (as meant), Close (almost, or the
    // recognizer was unsure), Wrong (a different word, or an extra one).
    std::vector<Kind> heardKinds;
    int percent = 0;
    int good = 0, close = 0, wrong = 0, missed = 0;
};

// Below this confidence a correctly heard word only counts as Close.
constexpr float kSureConfidence = 0.5f;

// Lower case, letters and digits only ("Don't!" -> "dont"), numbers up to 999 spelled out ("2" -> "two",
// so "2 cats" matches "two cats"). May turn one token into several words.
std::vector<std::string> normalize(const std::string& word);

// Splits a sentence on spaces (and dashes between words), keeping each word as written.
std::vector<std::string> splitWords(const std::string& sentence);

Result score(const std::string& sentence, const std::vector<Heard>& heard);

// The heard words of a plain transcript, all with confidence 1.
std::vector<Heard> heardFromText(const std::string& transcript);

}  // namespace pron
