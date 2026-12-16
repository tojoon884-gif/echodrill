# EchoDrill

A video player for translation practice. It opens in **Free play** mode, where it works like a normal video player with English and Korean subtitles. Click **🎯 Practice** (or press M) to start practicing: EchoDrill shows a Korean line, waits while you say it in English, and then plays that line's clip from the video so you can check yourself. It also has A-B looping with `[` and `]`, like EverPlayer.

## Download

Ready-made builds are on the [latest release](https://github.com/tojoon884-gif/echodrill/releases/latest):

- **Linux Mint 22 / Ubuntu 24.04:** this version has no ready-made package yet, so [build it from source](#build-ubuntu--debian). The older [v0.2 package](https://github.com/tojoon884-gif/echodrill/releases/tag/v0.2) (`echodrill_0.2_amd64.deb`, without Chatterbox or the Mic window) installs with `sudo apt install ./echodrill_0.2_amd64.deb`.
- **Windows 10/11:** download `EchoDrill-Setup-<version>.exe` and run it, or download `EchoDrill-windows-x64.zip`, unzip it, and run `EchoDrill\echodrill.exe`. The installer isn't signed, so if Windows says "Windows protected your PC", click **More info → Run anyway**.

## Build (Ubuntu / Debian)

```bash
sudo apt install build-essential cmake qt6-base-dev qt6-multimedia-dev \
                 gstreamer1.0-plugins-good gstreamer1.0-plugins-bad gstreamer1.0-libav
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/echodrill ../videos/Friends.1x01.The.One.Where.Monica.Gets.A.New.Roommate-JOG.avi
```

The GStreamer packages let Qt play `.avi`. If you use Qt 6.5 or later with the FFmpeg backend, you don't need them.

**Video backend:** EchoDrill uses Qt's FFmpeg backend automatically when its plugin (`qt6/plugins/multimedia/*ffmpegmediaplugin*`) is installed, because it seeks more precisely than GStreamer and doesn't print GLib warnings. Otherwise Qt's default backend is used. **Help → About** shows which backend is active. To choose a backend yourself, set it when you start the app, for example `QT_MEDIA_BACKEND=gstreamer ./build/echodrill`.

**Terminal messages:** FFmpeg's file details (`Input #0, avi …`) and Qt Multimedia's notes are hidden. Real errors still appear. To see everything, run `ECHODRILL_VERBOSE=1 ./build/echodrill`.

**Decoding:** video is decoded on the CPU by default, because GPU (VAAPI) decoding can crash on older formats such as MPEG-4/Xvid `.avi` files. To try GPU decoding, start the app with `QT_FFMPEG_DECODING_HW_DEVICE_TYPES=vaapi ./build/echodrill`.

## Windows

EchoDrill also builds on Windows 10/11. You can get a Windows build in either of two ways:

**A. Automatically on GitHub (no Windows PC needed).** Put the project in a GitHub repository. Then open **Actions → Windows build → Run workflow**. A few minutes later, download `EchoDrill-windows-x64.zip` from the finished run. Pushing a tag such as `v0.1` also attaches the zip to a release.

**B. On a Windows PC.**
1. Install Visual Studio 2022 Community with **Desktop development with C++**.
2. Install CMake (it comes with Visual Studio).
3. Use the Qt Online Installer to install **Qt 6.8 → MSVC 2022 64-bit** with the **Qt Multimedia** and **Qt Speech** modules.
4. In the project folder, run:

```bat
set QTDIR=C:\Qt\6.8.3\msvc2022_64
build-windows.bat
```

The result is `dist\EchoDrill\bin\echodrill.exe` with all the Qt files it needs. Copy the whole `dist\EchoDrill` folder to use it on another PC. Video plays through Qt's built-in FFmpeg, so `.avi` files need no extra codecs.

**Read on Windows:** Start your local Chatterbox TTS Server first. EchoDrill connects to `http://127.0.0.1:8004` by default; use **Voice → Chatterbox settings…** to change the URL or voice filename.

## Mic: check your pronunciation

Click **🎤 Mic** (next to 🔊 Read, or **Mic → Practice with the microphone…**) to open the Mic window for the sentence on screen. Press **🎤 Record** (or Space) and say the sentence. Recording stops by itself 2 seconds after you stop talking, or press Space again. Short pauses in the middle of a sentence, and the click of the key or button that starts it, don't stop it. Untick **Stop by itself when I stop talking** to always stop it yourself.

EchoDrill then shows:

- **A score out of 100**, with a short verdict.
- **What a listener hears:** the words the speech recognizer caught. It isn't told the sentence, so this is roughly what someone who doesn't know the line would understand. Words it heard differently are red; words it was unsure of are orange.
- **Your sentence, word by word:** green = clear, orange = almost right or unclear, red = heard as a different word, grey and struck through = not heard. Below that, a short list of the words to work on ("*sells* sounded like *tells*").

**▶ My voice** (P) plays your recording back. **🎬 Clip** (C) plays the line from the video and **🔊 Read** (T) speaks it, so you can compare. ◀ / ▶ (← / →) move to the previous or next line; in Practice mode the main window follows. Tick **Hide the English until I've spoken** to say the line from the Korean first.

The score is word-based: a word counts fully when it is heard as written and the recognizer is sure of it, and half when it is almost right or unclear. Extra words lower the score a little. Numbers match either way ("2" = "two"), and case, punctuation and apostrophes are ignored.

**Setup:** the Mic window uses [whisper.cpp](https://github.com/ggml-org/whisper.cpp) to recognize speech, offline. It needs `whisper-cli` and a model file:

```bash
git clone https://github.com/ggml-org/whisper.cpp && cd whisper.cpp
cmake -B build && cmake --build build -j --config Release
./models/download-ggml-model.sh small.en     # Windows: models\download-ggml-model.cmd small.en
```

EchoDrill looks for `whisper-cli` next to `echodrill`, in a `whisper.cpp` folder next to it or in any folder above it (EchoDrill and whisper.cpp side by side works), in your home folder, and on the PATH. It uses `ggml-small.en.bin` if it finds it; `base.en` is faster and `medium.en` is more exact (and about three times slower). To pick them yourself, use **Mic → whisper settings…**; leaving a field as it was found keeps EchoDrill choosing by itself.

**Speed.** Only the length of your recording is processed (whisper's `-ac` option, never less than a 10-second window), which makes a check 2–3 times faster than whisper's usual 30-second window. A graphics card helps much more: build whisper.cpp with CUDA (NVIDIA) or Vulkan in a `build-cuda` or `build-vulkan` folder and EchoDrill uses it automatically. The line at the bottom of the Mic window says whether whisper runs on the graphics card or the processor, and each result says how long the check took. If the graphics-card build fails, EchoDrill checks with the next whisper-cli it finds instead.

```bat
rem Windows, NVIDIA card: from a "x64 Native Tools Command Prompt for VS 2022", in the whisper.cpp folder.
rem CMAKE_CUDA_ARCHITECTURES is your card's compute capability without the dot (GTX 970: 52, RTX 3060: 86).
cmake -B build-cuda -G Ninja -DCMAKE_BUILD_TYPE=Release -DGGML_CUDA=ON -DCMAKE_CUDA_ARCHITECTURES=52
cmake --build build-cuda --target whisper-cli
```

**Checking the scoring from a terminal:** `./build/pronounce_check` runs the built-in checks, `./build/pronounce_check "the sentence" "what was heard"` scores one pair, and `./build/pronounce_check --wav recording.wav` shows when auto-stop would end a recording of that file (16-bit WAV).

## Dictionary: click a word

Click any word in the English line. The video pauses, and a pop-up shows the word's Korean meanings and English definitions. Word forms are handled for you: "running" shows **run**, "went" shows **go**, and "saw" shows both the tool and **see**. The pop-up has three buttons:

- **🔊 Speak:** says the word with the Read voice.
- **★ Save:** adds the word to your list, together with the sentence it came from. Open the list with **Words → Word list…**.
- **Naver ↗:** opens the word in the Naver English dictionary in your browser.

Close the pop-up (click outside it or press Esc) and the video carries on.

The dictionary works offline. Build it once:

```bash
python3 tools/build_dict.py              # English definitions + Korean meanings
python3 tools/build_dict.py --no-korean  # English definitions only, much faster
```

- **English definitions** come from Open English WordNet 2025 (CC BY 4.0), an 11 MB download.
- **Korean meanings and word forms** come from English Wiktionary via kaikki.org (CC BY-SA). This download is 2.9 GB. The script processes it as it downloads and keeps only what EchoDrill needs, which takes a while, but only once. Downloads resume if interrupted.
- **Where it's saved:** `~/.local/share/EchoDrill/EchoDrill/dict/echodrill-dict.tsv`. **Words → Dictionary…** shows what was loaded.
- **Checking it from a terminal:** `./build/dictionary_check <dictionary file> went running`.

## Subtitles

When you open `Movie.avi`, EchoDrill loads every subtitle file named `Movie.*.srt|smi|sami|vtt` from the same folder:

- **SAMI (.smi)** files with several languages, such as `KRCC` and `ENCC`, provide both tracks from one file.
- **`Movie.ko.srt`** (or `.kor.`/`.kr.`) is treated as Korean. Other files are detected from their text.
- CP949/EUC-KR, UTF-8 and UTF-16 encodings are all read correctly.
- Common OCR errors in English subtitles are fixed on load (`l' m` becomes `I'm`, `T o` becomes `To`).

Each English line becomes one practice item. The Korean line that overlaps it most in time is paired with it, so the Korean and English timings don't need to match exactly.

You can also load a subtitle file from **File → Load English/Korean subtitle…** or by dropping it onto the window.

## Keys

| Key | Practice mode | Free play mode |
|---|---|---|
| Space | Reveal / replay the clip | Play / pause |
| Enter, → | Next sentence | Forward 5 s (→ only) |
| ← | Previous sentence | Back 5 s |
| ◀ Prev / Next ▶ buttons | Previous / next sentence | Jump to previous / next sentence and keep playing |
| R | Replay clip | |
| H | Mark / unmark as hard (★) | Mark / unmark as hard (★) |
| T / 🔊 Read | Speak the English sentence with a computer voice | Speak the English sentence with a computer voice |
| 🎤 Mic | Open the Mic window: say the sentence and see your score | Open the Mic window: say the sentence and see your score |
| E | Show / hide English text | Show / hide English text |
| V | Hide / show video before reveal | |
| `[` `]` `\` | Loop start / loop end / clear loop | **Set A** / **Set B** / **Clear** buttons |
| L | | **Continue**: play on past B while keeping A and B; press again to loop A-B again |
| ↑ / ↓ | Volume up / down | Volume up / down |
| M | Switch to Free play | Switch to Practice |
| `-` `=` | Slower / faster | Slower / faster |
| F11, double-click video / Esc | Full screen / leave full screen | Full screen / leave full screen |
| Double-click Korean subtitle (left) | — | Hide / show the Korean subtitle |

In Free play the button row works like EverPlayer: **Set A [**, **Set B ]**, **Clear \\** and **Continue (L)**. After you set them, the A and B buttons show their times. In Practice mode those buttons are replaced by **★ Hard**.

**Volume:** the speaker button (mute) and slider sit next to the time, or use ↑ / ↓. The Read voice follows the same volume, and the volume is remembered.

**Practicing several lines as one chunk:** in the sentence list, click the first line, then Shift+click the last one (Ctrl+click adds or removes single lines). As soon as two or more lines are selected, EchoDrill starts practicing them as one chunk (switching to Practice if needed). You see all their Korean lines together, and Reveal plays the whole stretch as one clip, from the first selected line to the last. ★ (H) marks every line in the chunk, Read speaks the whole chunk, and Next continues with the line after the chunk.

Options in the side panel:

- Hide the video until you reveal the clip.
- Repeat the clip until you press Next.
- Practice only the ★ lines.

Your current line and ★ marks are saved separately for each video.

## App icon and menu entry

The icon is built into the program (`icons/`). To add EchoDrill to the Linux Mint menu with its icon:

```bash
sudo cmake --install build            # installs to /usr/local: program, menu entry, icons
```

## Checking subtitle pairing without the GUI

```bash
./build/subtitle_check Movie.smi           # or: Movie.srt Movie.ko.srt
```

## Read button (text-to-speech)

**🔊 Read** (or T) pauses the movie and speaks the current English sentence with a computer voice. Its speed follows the speed box.

- If Qt's TextToSpeech module is installed, EchoDrill uses it: `aqt install-qt linux desktop <version> linux_gcc_64 -m qtmultimedia qtspeech -O ~/Qt`, then reconfigure with CMake. On Linux it speaks through speech-dispatcher (`sudo apt install speech-dispatcher`).
- Otherwise it runs `espeak-ng` (`sudo apt install espeak-ng`) or `spd-say`.

### Natural voice with Chatterbox TTS Server (recommended)

EchoDrill connects to the local Chatterbox TTS Server through its OpenAI-compatible API. Start the server first (the Windows installation in `C:\Chatterbox-TTS-Server-2.0.0` can be launched with its `start.bat` or the server's normal launcher). The default server address used by EchoDrill is `http://127.0.0.1:8004`.

In EchoDrill, open **Voice → Chatterbox settings…** to change the server URL or select a voice filename. Leave the voice field blank to use the server's configured default voice. **Voice → Which voice is used?** displays the current connection settings. Audio is cached locally, so repeating a sentence is immediate. The Read speed setting is applied during playback.

The API endpoint is `POST /v1/audio/speech` and EchoDrill requests WAV output. If Chatterbox is not running, start it and check the server URL in the Voice menu.
