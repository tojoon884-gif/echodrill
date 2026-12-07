#!/usr/bin/env python3
"""Build EchoDrill's offline English dictionary (run once).

Sources
  English definitions  Open English WordNet 2025 (CC BY 4.0)         ~11 MB download
  Korean meanings      English Wiktionary via kaikki.org (CC BY-SA)  ~2.9 GB download, streamed
  Word forms           Wiktionary inflections (went -> go, mice -> mouse)

Usage
  python3 tools/build_dict.py               full dictionary (English + Korean)
  python3 tools/build_dict.py --no-korean   WordNet only: quick, ~11 MB download, no Korean
  python3 tools/build_dict.py --wiktionary FILE.jsonl.gz --wordnet FILE.xml.gz   use files you already have

The result is written where EchoDrill looks for it:
  Linux    ~/.local/share/EchoDrill/EchoDrill/dict/echodrill-dict.tsv
  Windows  %LOCALAPPDATA%\\EchoDrill\\EchoDrill\\dict\\echodrill-dict.tsv
Downloads are cached (and resumed if interrupted) in a cache folder, which you can delete afterwards.

Output format: one line per word, tab separated, UTF-8
  word <TAB> korean ("명사: 개, 강아지 | 동사: ...") <TAB> english ("n. a domesticated canid | v. ...") <TAB> lemma
The lemma column says which dictionary word this one is a form of (went -> go).
"""
import argparse
import gzip
import json
import os
import sys
import time
import urllib.error
import urllib.request
import xml.etree.ElementTree as ET
from collections import OrderedDict

WORDNET_URLS = [   # same file: GitHub release asset first, the project website as a fallback
    "https://github.com/globalwordnet/english-wordnet/releases/download/2025-edition/english-wordnet-2025.xml.gz",
    "https://en-word.net/static/english-wordnet-2025.xml.gz",
]
WIKTIONARY_URL = "https://kaikki.org/dictionary/raw-wiktextract-data.jsonl.gz"

WN_POS = {"n": "n.", "v": "v.", "a": "adj.", "s": "adj.", "r": "adv."}
KO_POS = {"noun": "명사", "verb": "동사", "adj": "형용사", "adv": "부사", "pron": "대명사",
          "prep": "전치사", "conj": "접속사", "intj": "감탄사", "det": "한정사", "article": "관사",
          "num": "수사", "phrase": "구", "prep_phrase": "구", "particle": "불변화사", "contraction": "축약형"}
EN_POS = {"noun": "n.", "verb": "v.", "adj": "adj.", "adv": "adv.", "pron": "pron.", "prep": "prep.",
          "conj": "conj.", "intj": "interj.", "det": "det.", "article": "art.", "num": "num.",
          "phrase": "phr.", "contraction": "contr.", "particle": "part."}
INFLECTION_TAGS = {"plural", "past", "participle", "present", "third-person", "singular",
                   "comparative", "superlative", "gerund"}
SKIP_FORM_TAGS = {"table-tags", "inflection-template", "class", "romanization", "canonical", "obsolete",
                  "archaic", "dialectal", "nonstandard", "misspelling", "rare"}
SKIP_SENSE_TAGS = {"obsolete", "archaic", "rare", "misspelling"}

MAX_KO_PER_POS = 6
MAX_EN = 8
MAX_EN_PER_POS = 4


def default_dirs():
    home = os.path.expanduser("~")
    if sys.platform.startswith("win"):
        base = os.environ.get("LOCALAPPDATA", os.path.join(home, "AppData", "Local"))
        return os.path.join(base, "EchoDrill", "EchoDrill", "dict"), os.path.join(base, "echodrill-dict-cache")
    if sys.platform == "darwin":
        return (os.path.join(home, "Library", "Application Support", "EchoDrill", "EchoDrill", "dict"),
                os.path.join(home, "Library", "Caches", "echodrill-dict"))
    data = os.environ.get("XDG_DATA_HOME", os.path.join(home, ".local", "share"))
    cache = os.environ.get("XDG_CACHE_HOME", os.path.join(home, ".cache"))
    return os.path.join(data, "EchoDrill", "EchoDrill", "dict"), os.path.join(cache, "echodrill-dict")


def download(urls, dest, attempts=6):
    """Download with resume and retries (trying each mirror in turn); skip if already complete."""
    if isinstance(urls, str):
        urls = [urls]
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    if os.path.exists(dest):
        print(f"  using cached {dest}")
        return dest
    part = dest + ".part"
    for attempt in range(1, attempts + 1):
        url = urls[(attempt - 1) % len(urls)]
        try:
            print(f"  downloading {url}")
            _download_once(url, part)
            os.replace(part, dest)
            return dest
        except (OSError, urllib.error.URLError) as e:      # timeouts, resets, HTTP errors
            print(f"\n  download problem ({e}); attempt {attempt} of {attempts}")
            if attempt == attempts:
                break
            time.sleep(min(60, 5 * attempt))
    sys.exit(f"""
Could not download {urls[0]}
The server may be busy. You can try again later, or download the file yourself
(for example in a web browser, or with:  curl -L -C - -O {urls[0]} )
and then run this script with the file, for example:
  python3 tools/build_dict.py --wordnet english-wordnet-2025.xml.gz ...""")


def _download_once(url, part):
    have = os.path.getsize(part) if os.path.exists(part) else 0
    req = urllib.request.Request(url, headers={"User-Agent": "EchoDrill-dictionary-builder"})
    if have:
        req.add_header("Range", f"bytes={have}-")
        print(f"  resuming at {have / 1e6:.0f} MB")
    with urllib.request.urlopen(req, timeout=180) as r:
        if have and r.status != 206:      # server ignored the range: start over
            have = 0
        total = int(r.headers.get("Content-Length", 0)) + have
        with open(part, "ab" if have else "wb") as f:
            done, last = have, 0.0
            while True:
                chunk = r.read(1 << 20)
                if not chunk:
                    break
                f.write(chunk)
                done += len(chunk)
                if time.time() - last > 2:
                    last = time.time()
                    pct = f"{100 * done / total:5.1f}%" if total else ""
                    print(f"\r  {done / 1e6:8.0f} MB {pct}", end="", flush=True)
        if total and done < total:
            raise OSError(f"connection closed at {done / 1e6:.0f} of {total / 1e6:.0f} MB")
    print()


def local(tag):
    return tag.rsplit("}", 1)[-1]


def read_wordnet(path):
    """Return {word: [(pos, definition), ...]} and {variant form: lemma}."""
    entries = []            # (key, pos, [synset ids])
    synset_def = {}
    forms = {}
    with gzip.open(path, "rb") if path.endswith(".gz") else open(path, "rb") as f:
        for _, el in ET.iterparse(f, events=("end",)):
            t = local(el.tag)
            if t == "LexicalEntry":
                lemma = next((c for c in el if local(c.tag) == "Lemma"), None)
                if lemma is not None:
                    word = lemma.get("writtenForm", "")
                    key = word.lower()
                    senses = [c.get("synset") for c in el if local(c.tag) == "Sense"]
                    entries.append((key, lemma.get("partOfSpeech", ""), senses))
                    for c in el:
                        if local(c.tag) == "Form" and c.get("writtenForm"):
                            forms.setdefault(c.get("writtenForm").lower(), key)
                el.clear()
            elif t == "Synset":
                d = next((c for c in el if local(c.tag) == "Definition"), None)
                if d is not None and d.text:
                    synset_def[el.get("id")] = d.text.strip()
                el.clear()
    wn = OrderedDict()
    for key, pos, senses in entries:
        defs = wn.setdefault(key, [])
        per_pos = 0
        for s in senses:
            d = synset_def.get(s)
            if d and per_pos < MAX_EN_PER_POS and len(defs) < MAX_EN:
                defs.append((WN_POS.get(pos, pos + "."), d))
                per_pos += 1
    return wn, forms


def has_hangul(s):
    return any("가" <= ch <= "힣" for ch in s)


def read_wiktionary(path, wn_keys):
    """Return {word: {pos: [korean, ...]}}, {word: [(pos, gloss)]} (only for words WordNet lacks),
    {inflected form: lemma}, {word: lemma it is also a form of}."""
    ko, glosses, forms, also_form_of = {}, {}, {}, {}
    n_lines = n_en = 0
    start = time.time()
    opener = gzip.open if path.endswith(".gz") else open
    with opener(path, "rb") as f:
        for line in f:
            n_lines += 1
            if n_lines % 500000 == 0:
                print(f"\r  {n_lines / 1e6:5.1f} M entries read, {n_en / 1e6:4.2f} M English, "
                      f"{len(ko):,} with Korean  ({time.time() - start:.0f} s)", end="", flush=True)
            if b'"lang_code": "en"' not in line and b'"lang_code":"en"' not in line:
                continue
            try:
                e = json.loads(line)
            except ValueError:
                continue
            if e.get("lang_code") != "en" or "word" not in e:
                continue
            n_en += 1
            word = e["word"]
            key = word.lower()
            pos = e.get("pos", "")
            senses = e.get("senses", [])

            # Korean translations (entry level and per sense)
            trans = list(e.get("translations", []))
            for s in senses:
                trans.extend(s.get("translations", []))
            for t in trans:
                code = t.get("lang_code") or t.get("code")
                w = (t.get("word") or "").strip()
                if (code == "ko" or t.get("lang") == "Korean") and w and has_hangul(w):
                    lst = ko.setdefault(key, OrderedDict()).setdefault(pos, [])
                    if w not in lst and len(lst) < MAX_KO_PER_POS:
                        lst.append(w)

            # inflected forms listed on the lemma's entry (go: went, gone, going)
            for fm in e.get("forms", []):
                form = (fm.get("form") or "").strip()
                tags = set(fm.get("tags", []))
                if not form or " " in form or tags & SKIP_FORM_TAGS or not tags & INFLECTION_TAGS:
                    continue
                if form.lower() != key:
                    forms.setdefault(form.lower(), key)

            # entries that are themselves forms of another word (went: past of go)
            real_senses = []
            for s in senses:
                fo = s.get("form_of") or s.get("alt_of")
                if fo and fo[0].get("word"):
                    also_form_of.setdefault(key, fo[0]["word"].lower())
                else:
                    real_senses.append(s)

            # English glosses, kept only for words WordNet does not have (the, I, gonna, ...)
            if key not in wn_keys and " " not in key:
                g = glosses.setdefault(key, [])
                for s in real_senses:
                    if len(g) >= 4:
                        break
                    if set(s.get("tags", [])) & SKIP_SENSE_TAGS:
                        continue
                    gl = s.get("glosses") or []
                    if gl:
                        g.append((EN_POS.get(pos, pos + "."), gl[-1][:200]))
                if not g:
                    del glosses[key]
    print()
    return ko, glosses, forms, also_form_of


def main():
    out_dir, cache_dir = default_dirs()
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--no-korean", action="store_true", help="WordNet only (no 2.9 GB download)")
    ap.add_argument("--wordnet", help="use this Open English WordNet LMF file (.xml or .xml.gz)")
    ap.add_argument("--wiktionary", help="use this kaikki raw-wiktextract-data.jsonl(.gz) file")
    ap.add_argument("--out", default=out_dir, help=f"output folder (default {out_dir})")
    ap.add_argument("--cache", default=cache_dir, help=f"download cache (default {cache_dir})")
    a = ap.parse_args()

    print("1/3 Open English WordNet")
    wn_path = a.wordnet or download(WORDNET_URLS, os.path.join(a.cache, os.path.basename(WORDNET_URLS[0])))
    wn, wn_forms = read_wordnet(wn_path)
    print(f"  {len(wn):,} words with definitions")

    ko, gl, forms, also = {}, {}, {}, {}
    if not a.no_korean:
        print("2/3 English Wiktionary (Korean meanings, word forms); this takes a while")
        wk_path = a.wiktionary or download(WIKTIONARY_URL, os.path.join(a.cache, os.path.basename(WIKTIONARY_URL)))
        ko, gl, forms, also = read_wiktionary(wk_path, set(wn))
        print(f"  {len(ko):,} words with Korean meanings, {len(forms):,} word forms")
    else:
        print("2/3 skipped (no Korean)")

    print("3/3 writing the dictionary")
    for k, v in wn_forms.items():
        forms.setdefault(k, v)
    has_content = set(wn) | set(ko) | set(gl)
    os.makedirs(a.out, exist_ok=True)
    path = os.path.join(a.out, "echodrill-dict.tsv")
    n = 0
    with open(path + ".tmp", "w", encoding="utf-8", newline="\n") as f:
        f.write("# EchoDrill dictionary\tWordNet: Open English WordNet 2025 (CC BY 4.0)\t"
                "Korean: English Wiktionary via kaikki.org (CC BY-SA)\n")
        for key in sorted(has_content | set(forms) | set(also)):
            if "\t" in key or "\n" in key or not key:
                continue
            k_str = " | ".join(f"{KO_POS[p] + ': ' if p in KO_POS else ''}{', '.join(ws)}"
                               for p, ws in ko.get(key, {}).items())
            defs = wn.get(key) or gl.get(key) or []
            e_str = " | ".join(f"{p} {d}".replace("\t", " ").replace("\n", " ") for p, d in defs)
            lemma = also.get(key) or forms.get(key) or ""
            if lemma == key or lemma not in has_content:
                lemma = ""
            if not k_str and not e_str and not lemma:
                continue
            f.write(f"{key}\t{k_str}\t{e_str}\t{lemma}\n")
            n += 1
    os.replace(path + ".tmp", path)
    with open(os.path.join(a.out, "ATTRIBUTION.txt"), "w", encoding="utf-8") as f:
        f.write("English definitions: Open English WordNet 2025, https://en-word.net/ (CC BY 4.0)\n"
                "Korean meanings and word forms: English Wiktionary, https://en.wiktionary.org/, "
                "extracted by kaikki.org / wiktextract (CC BY-SA 4.0)\n")
    print(f"  {n:,} words -> {path} ({os.path.getsize(path) / 1e6:.1f} MB)")
    print("Done. Restart EchoDrill and click an English word.")


if __name__ == "__main__":
    main()
