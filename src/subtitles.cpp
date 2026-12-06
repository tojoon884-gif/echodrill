#include "subtitles.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <regex>

#ifdef _WIN32
#define NOMINMAX  // keep windows.h from defining min/max macros (they break std::min/std::max)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <iconv.h>
#endif

namespace sub {

// ---------------------------------------------------------------- encoding

static bool isValidUtf8(const std::string& s) {
    size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c = s[i];
        int len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
        if (!len || i + len > n) return false;
        for (int k = 1; k < len; ++k)
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        i += len;
    }
    return true;
}

static void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out += char(cp);
    else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F));
    } else {
        out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 0x3F));
        out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F));
    }
}

static std::string fromUtf16(const std::string& b, bool bigEndian) {
    std::string out;
    for (size_t i = 0; i + 1 < b.size(); i += 2) {
        uint32_t u = bigEndian ? (uint8_t(b[i]) << 8 | uint8_t(b[i + 1])) : (uint8_t(b[i + 1]) << 8 | uint8_t(b[i]));
        if (u >= 0xD800 && u < 0xDC00 && i + 3 < b.size()) {
            uint32_t lo = bigEndian ? (uint8_t(b[i + 2]) << 8 | uint8_t(b[i + 3]))
                                    : (uint8_t(b[i + 3]) << 8 | uint8_t(b[i + 2]));
            u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
            i += 2;
        }
        appendUtf8(out, u);
    }
    return out;
}

static bool fromCp949(const std::string& in, std::string& out) {
#ifdef _WIN32
    int wlen = MultiByteToWideChar(949, MB_ERR_INVALID_CHARS, in.data(), int(in.size()), nullptr, 0);
    if (wlen <= 0) return false;
    std::wstring w(wlen, L'\0');
    MultiByteToWideChar(949, 0, in.data(), int(in.size()), &w[0], wlen);
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), wlen, nullptr, 0, nullptr, nullptr);
    out.assign(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), wlen, &out[0], len, nullptr, nullptr);
    return true;
#else
    iconv_t cd = iconv_open("UTF-8", "CP949");
    if (cd == (iconv_t)-1) cd = iconv_open("UTF-8", "EUC-KR");
    if (cd == (iconv_t)-1) return false;
    std::string buf(in.size() * 2 + 16, '\0');
    char* src = const_cast<char*>(in.data());
    size_t srcLeft = in.size();
    char* dst = &buf[0];
    size_t dstLeft = buf.size();
    size_t r = iconv(cd, &src, &srcLeft, &dst, &dstLeft);
    iconv_close(cd);
    if (r == (size_t)-1) return false;
    buf.resize(buf.size() - dstLeft);
    out.swap(buf);
    return true;
#endif
}

std::string toUtf8(const std::string& b) {
    if (b.size() >= 3 && (uint8_t)b[0] == 0xEF && (uint8_t)b[1] == 0xBB && (uint8_t)b[2] == 0xBF)
        return b.substr(3);
    if (b.size() >= 2 && (uint8_t)b[0] == 0xFF && (uint8_t)b[1] == 0xFE) return fromUtf16(b.substr(2), false);
    if (b.size() >= 2 && (uint8_t)b[0] == 0xFE && (uint8_t)b[1] == 0xFF) return fromUtf16(b.substr(2), true);
    if (isValidUtf8(b)) return b;
    std::string out;
    if (fromCp949(b, out)) return out;
    out.clear();  // last resort: Latin-1
    for (unsigned char c : b) appendUtf8(out, c);
    return out;
}

// ---------------------------------------------------------------- helpers

static std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool containsHangul(const std::string& s) {
    for (size_t i = 0; i + 2 < s.size(); ++i) {
        unsigned char c = s[i];
        if ((c >> 4) == 0xE) {
            uint32_t cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
            if ((cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0x1100 && cp <= 0x11FF) || (cp >= 0x3130 && cp <= 0x318F))
                return true;
        }
    }
    return false;
}

static std::string decodeEntities(const std::string& s) {
    static const std::map<std::string, std::string> named = {
        {"nbsp", " "}, {"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}};
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            size_t semi = s.find(';', i);
            if (semi != std::string::npos && semi - i <= 8) {
                std::string ent = s.substr(i + 1, semi - i - 1);
                if (!ent.empty() && ent[0] == '#') {
                    try {
                        uint32_t cp = (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X'))
                                          ? std::stoul(ent.substr(2), nullptr, 16)
                                          : std::stoul(ent.substr(1));
                        appendUtf8(out, cp);
                        i = semi;
                        continue;
                    } catch (...) {}
                } else {
                    auto it = named.find(lower(ent));
                    if (it != named.end()) { out += it->second; i = semi; continue; }
                }
            }
        }
        out += s[i];
    }
    return out;
}

// Turns markup into plain text: <br> -> newline, other tags and {\..} codes removed.
static std::string stripMarkup(const std::string& in) {
    std::string s = std::regex_replace(in, std::regex("<br\\s*/?>", std::regex::icase), "\n");
    s = std::regex_replace(s, std::regex("<[^>]*>"), "");
    s = std::regex_replace(s, std::regex("\\{\\\\[^}]*\\}"), "");
    s = decodeEntities(s);
    // trim each line, drop empty ones
    std::string out, line;
    size_t start = 0;
    while (start <= s.size()) {
        size_t nl = s.find('\n', start);
        line = trim(s.substr(start, nl == std::string::npos ? std::string::npos : nl - start));
        if (!line.empty()) { if (!out.empty()) out += '\n'; out += line; }
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return out;
}

static Lang guessLang(const std::vector<Cue>& cues) {
    size_t ko = 0, n = 0;
    for (const auto& c : cues) { ++n; if (containsHangul(c.text)) ++ko; }
    if (!n) return Lang::Unknown;
    return ko * 3 >= n ? Lang::Korean : Lang::English;
}

static Lang langFromName(const std::string& fileName) {
    std::string n = lower(fileName);
    for (const char* t : {".ko.", ".kor.", ".kr.", ".korean.", "_ko.", "-ko."})
        if (n.find(t) != std::string::npos) return Lang::Korean;
    for (const char* t : {".en.", ".eng.", ".english.", "_en.", "-en."})
        if (n.find(t) != std::string::npos) return Lang::English;
    return Lang::Unknown;
}

// ---------------------------------------------------------------- SAMI

static std::vector<Track> parseSami(const std::string& text) {
    static const std::regex syncRe("<sync[^>]*start\\s*=\\s*\"?(-?\\d+)\"?[^>]*>", std::regex::icase);
    static const std::regex classRe("<p[^>]*class\\s*=\\s*\"?([A-Za-z0-9_\\-]+)", std::regex::icase);

    struct Ev { long t; std::string cls, txt; };
    std::vector<Ev> evs;
    std::vector<std::pair<size_t, long>> syncs;  // (position after tag, time)
    std::vector<size_t> tagStarts;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), syncRe); it != std::sregex_iterator(); ++it) {
        tagStarts.push_back(it->position());
        syncs.push_back({it->position() + it->length(), std::stol((*it)[1].str())});
    }
    std::string lowerText = lower(text);
    size_t bodyEnd = lowerText.find("</body");
    if (bodyEnd == std::string::npos) bodyEnd = text.size();

    for (size_t k = 0; k < syncs.size(); ++k) {
        size_t a = syncs[k].first;
        size_t b = k + 1 < syncs.size() ? tagStarts[k + 1] : bodyEnd;
        if (b < a) b = a;
        std::string body = text.substr(a, b - a);
        // A sync block may hold several <P> elements (one per language).
        bool any = false;
        std::vector<std::pair<size_t, std::string>> ps;
        for (auto it = std::sregex_iterator(body.begin(), body.end(), classRe); it != std::sregex_iterator(); ++it)
            ps.push_back({size_t(it->position()), (*it)[1].str()});
        for (size_t p = 0; p < ps.size(); ++p) {
            size_t from = ps[p].first;
            size_t to = p + 1 < ps.size() ? ps[p + 1].first : body.size();
            evs.push_back({syncs[k].second, ps[p].second, stripMarkup(body.substr(from, to - from))});
            any = true;
        }
        if (!any) evs.push_back({syncs[k].second, "", stripMarkup(body)});
    }

    std::map<std::string, Track> byClass;
    std::vector<std::string> order;
    for (size_t i = 0; i < evs.size(); ++i) {
        const Ev& e = evs[i];
        if (e.txt.empty()) continue;
        long end = e.t + 4000;
        for (size_t j = i + 1; j < evs.size(); ++j)
            if (evs[j].cls == e.cls) { end = evs[j].t; break; }
        if (!byClass.count(e.cls)) { order.push_back(e.cls); byClass[e.cls].label = e.cls.empty() ? "SAMI" : e.cls; }
        byClass[e.cls].cues.push_back({e.t, std::max(end, e.t + 200), e.txt});
    }

    std::vector<Track> out;
    for (const auto& cls : order) {
        Track t = byClass[cls];
        std::string c = lower(cls);
        if (c.find("kr") != std::string::npos || c.find("ko") != std::string::npos) t.lang = Lang::Korean;
        else if (c.find("en") != std::string::npos) t.lang = Lang::English;
        else t.lang = guessLang(t.cues);
        out.push_back(std::move(t));
    }
    return out;
}

// ---------------------------------------------------------------- SRT / VTT

static long parseTime(const std::string& s) {
    static const std::regex re("(?:(\\d+):)?(\\d+):(\\d+)[,.](\\d+)");
    std::smatch m;
    if (!std::regex_search(s, m, re)) return -1;
    long h = m[1].matched ? std::stol(m[1].str()) : 0;
    std::string ms = m[4].str();
    while (ms.size() < 3) ms += '0';
    return ((h * 60 + std::stol(m[2].str())) * 60 + std::stol(m[3].str())) * 1000 + std::stol(ms.substr(0, 3));
}

static std::vector<Track> parseSrt(const std::string& text) {
    std::string s = std::regex_replace(text, std::regex("\r\n?"), "\n");
    Track t;
    size_t pos = 0;
    while (pos < s.size()) {
        size_t arrow = s.find("-->", pos);
        if (arrow == std::string::npos) break;
        size_t lineStart = s.rfind('\n', arrow);
        lineStart = lineStart == std::string::npos ? 0 : lineStart + 1;
        size_t lineEnd = s.find('\n', arrow);
        if (lineEnd == std::string::npos) lineEnd = s.size();
        long a = parseTime(s.substr(lineStart, arrow - lineStart));
        long b = parseTime(s.substr(arrow + 3, lineEnd - arrow - 3));
        size_t textEnd = s.find("\n\n", lineEnd);
        if (textEnd == std::string::npos) textEnd = s.size();
        std::string body = stripMarkup(s.substr(lineEnd, textEnd - lineEnd));
        if (a >= 0 && b >= 0 && !body.empty()) t.cues.push_back({a, std::max(b, a + 200), body});
        pos = textEnd;
    }
    std::sort(t.cues.begin(), t.cues.end(), [](const Cue& x, const Cue& y) { return x.startMs < y.startMs; });
    t.lang = guessLang(t.cues);
    t.label = "SRT";
    return {t};
}

std::vector<Track> parse(const std::string& bytes, const std::string& nameHint) {
    std::string text = toUtf8(bytes);
    std::vector<Track> tracks = lower(text.substr(0, 4096)).find("<sami") != std::string::npos ? parseSami(text)
                                                                                                : parseSrt(text);
    Lang fromName = langFromName(nameHint);
    if (fromName != Lang::Unknown && tracks.size() == 1) tracks[0].lang = fromName;
    for (auto& t : tracks)
        if (t.lang == Lang::English)
            for (auto& c : t.cues) c.text = cleanEnglish(c.text);
    return tracks;
}

// ---------------------------------------------------------------- pairing

std::vector<Item> pair(const std::vector<Cue>& en, const std::vector<Cue>& ko) {
    std::vector<Item> items;
    items.reserve(en.size());
    for (const auto& c : en) items.push_back({c.startMs, c.endMs, c.text, ""});
    // Each Korean cue goes to the English cue it overlaps the most.
    size_t first = 0;
    for (const auto& k : ko) {
        while (first < en.size() && en[first].endMs <= k.startMs) ++first;
        long best = 0;
        size_t bestIdx = SIZE_MAX;
        for (size_t i = first; i < en.size() && en[i].startMs < k.endMs; ++i) {
            long ov = std::min(en[i].endMs, k.endMs) - std::max(en[i].startMs, k.startMs);
            if (ov > best) { best = ov; bestIdx = i; }
        }
        if (bestIdx == SIZE_MAX) continue;
        std::string& dst = items[bestIdx].korean;
        if (!dst.empty()) dst += '\n';
        dst += k.text;
    }
    // An English cue that got nothing borrows the Korean cue it overlaps most
    // (one Korean line often covers two short English lines).
    // The window is widened because Korean lines often appear ~1 s earlier.
    const long kBefore = 1500, kAfter = 500;
    size_t kFirst = 0;
    for (auto& it : items) {
        long s = it.startMs - kBefore, e = it.endMs + kAfter;
        while (kFirst < ko.size() && ko[kFirst].endMs <= s) ++kFirst;
        if (!it.korean.empty()) continue;
        long best = 0;
        for (size_t j = kFirst; j < ko.size() && ko[j].startMs < e; ++j) {
            long ov = std::min(ko[j].endMs, e) - std::max(ko[j].startMs, s);
            if (ov > best) { best = ov; it.korean = ko[j].text; }
        }
    }
    return items;
}

// ---------------------------------------------------------------- cleanup

std::string cleanEnglish(const std::string& in) {
    static const std::vector<std::pair<std::regex, std::string>> rules = {
        {std::regex("(\\w)\\s?'\\s(m|re|s|ll|ve|d|t)\\b"), "$1'$2"},  // "you' re" -> "you're"
        {std::regex("(\\w) '(m|re|s|ll|ve|d|t)\\b"), "$1'$2"},       // "Can 't" -> "Can't"
        {std::regex("\\bl'(m|ll|d|ve)\\b"), "I'$1"},                 // "l'm" -> "I'm"
        {std::regex("(^|[\\s\\-\"])l(?=[\\s.,?!]|$)"), "$1I"},        // lone "l" -> "I"
        {std::regex("\\bln([a-z])"), "In$1"},                       // "lnstead" -> "Instead"
        {std::regex("\\bT ([a-z])"), "T$1"},                        // "T o" -> "To"
        {std::regex("(^|[\\s\\-])[lI]([A-Z][a-z])"), "$1$2"},        // "IKnow" -> "Know"
        {std::regex("\\b(\\d) (\\d)\\b"), "$1$2"},                  // "1 2" -> "12"
    };
    std::string s = in;
    for (const auto& r : rules) s = std::regex_replace(s, r.first, r.second);
    return s;
}

}  // namespace sub
