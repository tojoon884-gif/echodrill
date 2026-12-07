#pragma once
// Offline English dictionary built by tools/build_dict.py.
// Plain C++ (no Qt) so it can be tested on its own. Only an index of word ->
// file offset is kept in memory; each lookup reads one line from the file.

#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

class Dictionary {
public:
    struct Meaning {
        std::string word;                  // dictionary word (lemma) these meanings belong to
        std::vector<std::string> korean;   // "명사: 개, 강아지"
        std::vector<std::string> english;  // "n. a member of the genus Canis"
    };
    struct Entry {
        bool found = false;
        std::vector<Meaning> meanings;     // the word itself, then the word it is a form of
    };

    bool open(const std::string& path);
    bool isOpen() const { return !index_.empty(); }
    const std::string& path() const { return path_; }
    std::size_t size() const { return index_.size(); }

    // Looks up a word as written in a subtitle ("Running", "went", "I'm", "dogs").
    Entry lookup(const std::string& word);

    // Spellings to try for a written word, most likely first (exposed for testing).
    static std::vector<std::string> candidates(const std::string& word);

private:
    struct Line {
        bool ok = false;
        std::string korean, english, lemma;
    };
    Line read(const std::string& key);
    Meaning meaning(const std::string& word, const Line& line) const;

    std::ifstream file_;
    std::string path_;
    std::unordered_map<std::string, std::streamoff> index_;
};
