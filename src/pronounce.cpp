#include "pronounce.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace pron {
namespace {

const char* const kOnes[] = {"zero",    "one",     "two",       "three",    "four",    "five",    "six",
                             "seven",   "eight",   "nine",      "ten",      "eleven",  "twelve",  "thirteen",
                             "fourteen", "fifteen", "sixteen",  "seventeen", "eighteen", "nineteen"};
const char* const kTens[] = {"", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety"};

// 0..999 as words: 42 -> {"forty", "two"}
void spellNumber(int n, std::vector<std::string>& out) {
    if (n >= 100) {
        out.push_back(kOnes[n / 100]);
        out.push_back("hundred");
        n %= 100;
        if (n == 0) return;
    }
    if (n < 20) {
        out.push_back(kOnes[n]);
        return;
    }
    out.push_back(kTens[n / 10]);
    if (n % 10) out.push_back(kOnes[n % 10]);
}

int editDistance(const std::string& a, const std::string& b) {
    std::vector<int> prev(b.size() + 1), cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) prev[j] = int(j);
    for (size_t i = 1; i <= a.size(); ++i) {
        cur[0] = int(i);
        for (size_t j = 1; j <= b.size(); ++j)
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
        std::swap(prev, cur);
    }
    return prev[b.size()];
}

// Almost the same word: "walk"/"walked", "there"/"their". Short words must match exactly.
bool similar(const std::string& a, const std::string& b) {
    const size_t len = std::max(a.size(), b.size());
    if (len < 3) return false;
    return editDistance(a, b) <= std::max<int>(1, int(len) / 3);
}

}  // namespace

std::vector<std::string> normalize(const std::string& word) {
    std::vector<std::string> out;
    auto add = [&](const std::string& s) {
        if (s.empty()) return;
        const bool allDigits = std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); });
        if (allDigits && s.size() <= 3) spellNumber(std::stoi(s), out);
        else out.push_back(s);
    };
    std::string s;
    for (unsigned char c : word) {
        if (std::isalnum(c)) s += char(std::tolower(c));
        else if (c == '-') {  // "twenty-five" -> "twenty", "five"
            add(s);
            s.clear();
        }
        // apostrophes, quotes, punctuation and non-ASCII marks are dropped: "don't" -> "dont"
    }
    add(s);
    return out;
}

std::vector<std::string> splitWords(const std::string& sentence) {
    std::vector<std::string> out;
    std::string cur;
    auto flush = [&] {
        if (!cur.empty()) out.push_back(cur);
        cur.clear();
    };
    for (size_t i = 0; i < sentence.size(); ++i) {
        const char c = sentence[i];
        // "well-known" stays one word; "wait--what" and " - " split
        const bool dashBreak = c == '-' && (cur.empty() || i + 1 >= sentence.size() || sentence[i + 1] == '-' ||
                                            std::isspace(static_cast<unsigned char>(sentence[i + 1])));
        if (std::isspace(static_cast<unsigned char>(c)) || dashBreak) flush();
        else cur += c;
    }
    flush();
    return out;
}

std::vector<Heard> heardFromText(const std::string& transcript) {
    std::vector<Heard> out;
    for (const std::string& w : splitWords(transcript)) out.push_back({w, 1.f});
    return out;
}

Result score(const std::string& sentence, const std::vector<Heard>& heard) {
    Result r;

    // The sentence as normalized tokens, each pointing back to the written word it came from.
    struct Tok {
        std::string text;
        int owner;        // index into r.words (target) or into `heard` (heard side)
        float confidence;
    };
    std::vector<Tok> want, got;
    for (const std::string& w : splitWords(sentence)) {
        const auto parts = normalize(w);
        if (parts.empty()) continue;  // "-", "...", "♪": nothing to say
        WordResult wr;
        wr.target = w;
        r.words.push_back(wr);
        for (const auto& p : parts) want.push_back({p, int(r.words.size()) - 1, 1.f});
    }
    for (int i = 0; i < int(heard.size()); ++i)
        for (const auto& p : normalize(heard[size_t(i)].text)) got.push_back({p, i, heard[size_t(i)].confidence});

    // Align the two token lists (edit distance; an almost-right word is a cheap substitution). A missed or extra
    // word costs a little less than a wrong one, so that on a tie the alignment keeps the exact matches
    // ("sea shells" heard as "shells": "sea" missed, "shells" right; not "sea"->"shells" wrong).
    constexpr float kSkip = 0.9f;
    const size_t n = want.size(), m = got.size();
    std::vector<std::vector<float>> cost(n + 1, std::vector<float>(m + 1, 0.f));
    auto subCost = [&](size_t i, size_t j) {
        if (want[i].text == got[j].text) return 0.f;
        return similar(want[i].text, got[j].text) ? 0.4f : 1.f;
    };
    for (size_t i = 0; i <= n; ++i) cost[i][0] = kSkip * float(i);
    for (size_t j = 0; j <= m; ++j) cost[0][j] = kSkip * float(j);
    for (size_t i = 1; i <= n; ++i)
        for (size_t j = 1; j <= m; ++j)
            cost[i][j] = std::min({cost[i - 1][j] + kSkip, cost[i][j - 1] + kSkip, cost[i - 1][j - 1] + subCost(i - 1, j - 1)});
    auto same = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };

    // Walk back: what each sentence token was matched with.
    std::vector<Kind> tokKind(n, Kind::Missed);
    std::vector<int> tokHeard(n, -1);
    std::vector<bool> gotUsed(m, false);
    size_t i = n, j = m;
    while (i > 0 || j > 0) {
        if (i > 0 && j > 0 && same(cost[i][j], cost[i - 1][j - 1] + subCost(i - 1, j - 1))) {
            const float c = subCost(i - 1, j - 1);
            tokKind[i - 1] = c == 0.f ? Kind::Good : (c < 1.f ? Kind::Close : Kind::Wrong);
            if (tokKind[i - 1] == Kind::Good && got[j - 1].confidence < kSureConfidence) tokKind[i - 1] = Kind::Close;
            tokHeard[i - 1] = int(j - 1);
            gotUsed[j - 1] = true;
            --i, --j;
        } else if (i > 0 && same(cost[i][j], cost[i - 1][j] + kSkip)) {
            --i;  // missed
        } else {
            --j;  // extra
        }
    }

    // Back to written words: a word is as good as its worst token ("25" = "twenty five").
    for (size_t t = 0; t < n; ++t) {
        WordResult& w = r.words[size_t(want[t].owner)];
        const bool first = t == 0 || want[t - 1].owner != want[t].owner;
        if (first) w.kind = tokKind[t];
        else if (int(tokKind[t]) > int(w.kind)) w.kind = tokKind[t];
        if (tokHeard[t] >= 0) {
            const Tok& g = got[size_t(tokHeard[t])];
            const std::string& src = heard[size_t(g.owner)].text;
            if (w.heard.empty()) w.heard = src;
            else if (w.heard.size() < src.size() || w.heard.compare(w.heard.size() - src.size(), src.size(), src) != 0)
                w.heard += " " + src;
            w.confidence = first || w.confidence == 0.f ? g.confidence : std::min(w.confidence, g.confidence);
        }
    }
    // A word with some tokens heard and some missed is wrong, not missed.
    for (auto& w : r.words)
        if (w.kind == Kind::Missed && !w.heard.empty()) w.kind = Kind::Wrong;

    // Each heard word: the worst of its tokens' matches; unmatched tokens are extra, so Wrong.
    r.heardKinds.assign(heard.size(), Kind::Good);
    std::vector<bool> heardSeen(heard.size(), false);
    for (size_t t = 0; t < n; ++t)
        if (tokHeard[t] >= 0) {
            const int h = got[size_t(tokHeard[t])].owner;
            Kind k = tokKind[t];
            if (heardSeen[size_t(h)] && int(r.heardKinds[size_t(h)]) > int(k)) k = r.heardKinds[size_t(h)];
            r.heardKinds[size_t(h)] = k;
            heardSeen[size_t(h)] = true;
        }
    for (size_t k = 0; k < m; ++k)
        if (!gotUsed[k]) r.heardKinds[size_t(got[k].owner)] = Kind::Wrong;
    for (size_t h = 0; h < heard.size(); ++h)  // punctuation-only "words" stay Good (nothing to judge)
        if (!heardSeen[h] && r.heardKinds[h] != Kind::Wrong) r.heardKinds[h] = Kind::Good;

    for (size_t k = 0; k < m; ++k)
        if (!gotUsed[k]) {
            const std::string& src = heard[size_t(got[k].owner)].text;
            if (r.extra.empty() || r.extra.back() != src) r.extra.push_back(src);
        }

    for (const auto& w : r.words) {
        switch (w.kind) {
        case Kind::Good: ++r.good; break;
        case Kind::Close: ++r.close; break;
        case Kind::Wrong: ++r.wrong; break;
        case Kind::Missed: ++r.missed; break;
        }
    }
    const double denom = double(r.words.size()) + 0.5 * double(r.extra.size());
    r.percent = denom > 0 ? int(std::lround(100.0 * (r.good + 0.5 * r.close) / denom)) : 0;
    return r;
}

}  // namespace pron
