// Look up words in an EchoDrill dictionary from the command line:
//   ./dictionary_check ~/.local/share/EchoDrill/EchoDrill/dict/echodrill-dict.tsv went Running I'm
#include <iostream>

#include "../src/dictionary.h"

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: dictionary_check DICT.tsv WORD...\n";
        return 2;
    }
    Dictionary d;
    if (!d.open(argv[1])) {
        std::cerr << "cannot open " << argv[1] << "\n";
        return 1;
    }
    std::cout << d.size() << " words\n";
    for (int i = 2; i < argc; ++i) {
        const auto e = d.lookup(argv[i]);
        std::cout << "\n" << argv[i] << (e.found ? "" : "  (not found)") << "\n";
        for (const auto& m : e.meanings) {
            std::cout << "  [" << m.word << "]\n";
            for (const auto& k : m.korean) std::cout << "    ko: " << k << "\n";
            for (const auto& en : m.english) std::cout << "    en: " << en << "\n";
        }
    }
    return 0;
}
