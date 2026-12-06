// Prints how a video's subtitles are paired: subtitle_check <subtitle files...>
#include "../src/subtitles.h"
#include <fstream>
#include <iostream>
#include <sstream>

int main(int argc, char** argv) {
    std::vector<sub::Cue> en, ko;
    for (int i = 1; i < argc; ++i) {
        std::ifstream f(argv[i], std::ios::binary);
        std::stringstream ss; ss << f.rdbuf();
        for (auto& t : sub::parse(ss.str(), argv[i])) {
            std::cout << argv[i] << " [" << t.label << "] "
                      << (t.lang == sub::Lang::Korean ? "Korean" : t.lang == sub::Lang::English ? "English" : "?")
                      << " cues=" << t.cues.size() << "\n";
            auto& dst = t.lang == sub::Lang::Korean ? ko : en;
            if (dst.empty()) dst = t.cues;
        }
    }
    auto items = sub::pair(en, ko);
    size_t missing = 0;
    for (auto& it : items) if (it.korean.empty()) ++missing;
    std::cout << "items=" << items.size() << " without Korean=" << missing << "\n";
    for (size_t i = 0; i < items.size(); i += items.size() / 8 + 1)
        std::cout << "#" << i << " " << items[i].startMs << "-" << items[i].endMs << "\n  KO: " << items[i].korean
                  << "\n  EN: " << items[i].english << "\n";
}
