#include "dictionary.h"

#include <algorithm>
#include <cctype>

namespace {

std::vector<std::string> split(const std::string& s, const std::string& sep) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (true) {
        const std::size_t p = s.find(sep, start);
        const std::string part = s.substr(start, p == std::string::npos ? std::string::npos : p - start);
        if (!part.empty()) out.push_back(part);
        if (p == std::string::npos) break;
        start = p + sep.size();
    }
    return out;
}

bool endsWith(const std::string& s, const std::string& end) {
    return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
}

bool isVowel(char c) { return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u'; }

std::string normalize(std::string w) {
    // curly apostrophe (U+2019, UTF-8 E2 80 99) -> '
    for (std::size_t p; (p = w.find("\xE2\x80\x99")) != std::string::npos;) w.replace(p, 3, "'");
    auto keep = [](unsigned char c) { return std::isalnum(c) || c == '\'' || c >= 0x80; };
    while (!w.empty() && !keep(static_cast<unsigned char>(w.front()))) w.erase(w.begin());
    while (!w.empty() && !keep(static_cast<unsigned char>(w.back()))) w.pop_back();
    while (!w.empty() && w.back() == '\'') w.pop_back();   // "dogs'" -> "dogs"
    while (!w.empty() && w.front() == '\'') w.erase(w.begin());
    for (char& c : w) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return w;
}

}  // namespace

bool Dictionary::open(const std::string& path) {
    index_.clear();
    file_.close();
    file_.clear();
    file_.open(path, std::ios::binary);
    if (!file_) return false;
    path_ = path;
    std::string line;
    std::streamoff offset = 0;
    while (std::getline(file_, line)) {
        const std::streamoff here = offset;
        offset += static_cast<std::streamoff>(line.size()) + 1;
        if (line.empty() || line[0] == '#') continue;
        const std::size_t tab = line.find('\t');
        if (tab == std::string::npos || tab == 0) continue;
        index_.emplace(line.substr(0, tab), here);   // first occurrence wins
    }
    file_.clear();
    return !index_.empty();
}

Dictionary::Line Dictionary::read(const std::string& key) {
    Line l;
    const auto it = index_.find(key);
    if (it == index_.end()) return l;
    file_.clear();
    file_.seekg(it->second);
    std::string line;
    if (!std::getline(file_, line)) return l;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    // word \t korean \t english \t lemma  (empty fields allowed)
    std::vector<std::string> f;
    std::size_t start = 0;
    while (true) {
        const std::size_t p = line.find('\t', start);
        f.push_back(line.substr(start, p == std::string::npos ? std::string::npos : p - start));
        if (p == std::string::npos) break;
        start = p + 1;
    }
    f.resize(4);
    l.ok = true;
    l.korean = f[1];
    l.english = f[2];
    l.lemma = f[3];
    return l;
}

Dictionary::Meaning Dictionary::meaning(const std::string& word, const Line& line) const {
    return {word, split(line.korean, " | "), split(line.english, " | ")};
}

Dictionary::Entry Dictionary::lookup(const std::string& word) {
    Entry e;
    for (const std::string& c : candidates(word)) {
        Line l = read(c);
        if (!l.ok) continue;
        const bool content = !l.korean.empty() || !l.english.empty();
        if (content) e.meanings.push_back(meaning(c, l));
        // also show the word this one is a form of (went -> go, saw -> see)
        if (!l.lemma.empty() && l.lemma != c) {
            const Line base = read(l.lemma);
            if (base.ok && (!base.korean.empty() || !base.english.empty()))
                e.meanings.push_back(meaning(l.lemma, base));
        }
        if (!e.meanings.empty()) {
            e.found = true;
            return e;
        }
    }
    return e;
}

std::vector<std::string> Dictionary::candidates(const std::string& written) {
    std::vector<std::string> out;
    auto add = [&out](const std::string& s) {
        if (s.size() >= 1 && std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s);
    };
    const std::string w = normalize(written);
    if (w.empty()) return out;
    add(w);

    // contractions: don't -> do, can't -> can, won't -> will, I'm -> i, she's -> she
    const std::size_t apos = w.find('\'');
    if (endsWith(w, "n't")) {
        if (w == "won't") add("will");
        else if (w == "can't") add("can");
        else if (w == "shan't") add("shall");
        else if (w == "ain't") add("be");
        else add(w.substr(0, w.size() - 3));
    }
    if (apos != std::string::npos) {
        add(w.substr(0, apos));
        return out;   // no suffix rules on contractions
    }

    const std::size_t n = w.size();
    auto stem = [&](std::size_t cut) { return w.substr(0, n - cut); };
    auto doubled = [&](std::size_t cut) {   // stopped -> stop, running -> run, bigger -> big
        const std::string s = stem(cut);
        return s.size() >= 3 && s[s.size() - 1] == s[s.size() - 2] && !isVowel(s.back())
                   ? s.substr(0, s.size() - 1) : std::string();
    };

    if (n > 4 && endsWith(w, "ies")) add(stem(3) + "y");          // cities -> city
    if (n > 4 && endsWith(w, "ied")) add(stem(3) + "y");          // carried -> carry
    if (n > 5 && endsWith(w, "iest")) add(stem(4) + "y");         // happiest -> happy
    if (n > 4 && endsWith(w, "ier")) add(stem(3) + "y");          // happier -> happy
    if (n > 4 && endsWith(w, "ily")) add(stem(3) + "y");          // happily -> happy
    if (n > 4 && endsWith(w, "ing")) {                            // running, making, going
        add(doubled(3));
        add(stem(3));
        add(stem(3) + "e");
    }
    if (n > 3 && endsWith(w, "ed")) {                             // stopped, loved, walked
        add(doubled(2));
        add(stem(2));
        add(stem(1));
    }
    if (n > 3 && endsWith(w, "es")) add(stem(2));                 // boxes -> box
    if (n > 2 && endsWith(w, "s") && !endsWith(w, "ss")) add(stem(1));   // dogs -> dog
    if (n > 4 && endsWith(w, "est")) {                            // biggest, largest, fastest
        add(doubled(3));
        add(stem(3));
        add(stem(2));
    }
    if (n > 3 && endsWith(w, "er")) {                             // bigger, larger, faster
        add(doubled(2));
        add(stem(2));
        add(stem(1));
    }
    if (n > 4 && endsWith(w, "ly")) add(stem(2));                 // quickly -> quick
    out.erase(std::remove(out.begin(), out.end(), std::string()), out.end());
    return out;
}
