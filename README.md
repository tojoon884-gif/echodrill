# EchoDrill

A video player for translation practice. It opens in **Free play** mode, where it works like a normal video player with English and Korean subtitles. Click **🎯 Practice** (or press M) to start practicing: EchoDrill shows a Korean line, waits while you say it in English, and then plays that line's clip from the video so you can check yourself. It also has A-B looping with `[` and `]`, like EverPlayer.

## Download

Ready-made builds are on the [latest release](https://github.com/tojoon884-gif/echodrill/releases/latest):

- **Windows 10/11 (recommended):** download `EchoDrill-Setup-<version>.exe` and run it. It installs EchoDrill together with the English–Korean dictionary and the Piper voice, so click-a-word and **🔊 Read** work right away, offline. You can leave out the dictionary or Piper during setup, and tick the optional Lessac voice, which setup downloads. The installer isn't signed, so if Windows says "Windows protected your PC", click **More info → Run anyway**.
- **Windows 10/11, without installing:** download `EchoDrill-windows-x64.zip`, unzip it, and run `EchoDrill\echodrill.exe`. This is EchoDrill only. Add the dictionary and Piper yourself (see [Dictionary](#dictionary-click-a-word) and [Piper without the installer](#piper-without-the-installer)).
- **Linux Mint 22 / Ubuntu 24.04:** download `echodrill_<version>_amd64.deb`, then run `sudo apt install ./echodrill_*.deb`. EchoDrill appears in the menu.

To make English subtitles from a video, use [SubMaker](https://github.com/tojoon884-gif/submaker).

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

### Install

Run `EchoDrill-Setup-<version>.exe` from the [latest release](https://github.com/tojoon884-gif/echodrill/releases/latest). Setup asks for administrator rights, then installs to `C:\Program Files\EchoDrill`:

| Part | Where | Component in setup |
|---|---|---|
| EchoDrill, Qt and video playback | `echodrill.exe` and DLLs | always |
| English–Korean dictionary | `dict\echodrill-dict.tsv` | **English-Korean dictionary** (ticked) |
| Piper voice engine | `piper\piper.exe` | **Piper human-like voice** (ticked) |
| LJSpeech voice (US English, female) | `piper-voices\en_US-ljspeech-medium.onnx` | included with Piper |
| Lessac voice (US English, female) | `piper-voices\en_US-lessac-medium.onnx` | optional, downloaded during setup (63 MB); research-only license, so for personal use |

EchoDrill finds all of these next to `echodrill.exe` by itself, so there's nothing to set up afterwards. Open EchoDrill from the Start menu.

- **The SmartScreen warning:** the installer isn't signed, so Windows may say "Windows protected your PC". Click **More info → Run anyway**.
- **More voices:** download other voices from the [Piper voice samples page](https://rhasspy.github.io/piper-samples/) and put each `.onnx` file with its `.onnx.json` file in `C:\Program Files\EchoDrill\piper-voices` (this needs administrator rights). Then pick the voice in **Voice → Choose Piper voice…**.
- **Your own dictionary:** if you build a dictionary with `tools/build_dict.py`, EchoDrill uses it instead of the bundled one. It's saved in `%LOCALAPPDATA%\EchoDrill\EchoDrill\dict`.
- **Changing or removing it:** run setup again to add or remove parts, or uninstall EchoDrill in **Settings → Apps**. Uninstalling keeps your word list, ★ marks and settings.

### Build from source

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

### Build the installer

`installer\make-installer.ps1` builds `EchoDrill-Setup-<version>.exe` with [Inno Setup](https://jrsoftware.org/isinfo.php) (`winget install JRSoftware.InnoSetup`). It collects:
- the release zip
- the dictionary you built with `tools/build_dict.py`
- Piper for Windows
- the LJSpeech voice
- the license texts

It then compiles `installer\EchoDrill.iss`. The script's header lists what to download first. For example:

```powershell
.\installer\make-installer.ps1 -EchoDrillDir <unzipped release>\EchoDrill -PiperDir <unzipped Piper>\piper `
    -VoiceDir <ljspeech voice folder> -PiperLicenseDir <license folder> -Version 0.3
```

The result is `installer\Output\EchoDrill-Setup-<version>.exe`. Upload it to the release with `gh release upload v<version> installer\Output\EchoDrill-Setup-<version>.exe`.

### Piper without the installer

If you use the zip or your own build, Read uses the voices that come with Windows until you add Piper. For a human-like voice, download Piper for Windows (`piper_windows_amd64.zip` from the [Piper releases page](https://github.com/rhasspy/piper/releases/tag/2023.11.14-2)). Unzip it so that `piper\piper.exe` sits next to `echodrill.exe`, and put voice files (`.onnx` + `.onnx.json`) in a `piper-voices` folder next to `echodrill.exe`. **Voice → Which voice is used?** shows what EchoDrill found.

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

### Human-like voice with Piper (recommended)

Piper is a free, offline neural voice engine. If it's installed, EchoDrill uses it before any other voice.

```bash
sudo apt install pipx && pipx install piper-tts
mkdir -p ~/.local/share/piper/voices && cd ~/.local/share/piper/voices
wget https://huggingface.co/rhasspy/piper-voices/resolve/v1.0.0/en/en_US/lessac/medium/en_US-lessac-medium.onnx
wget https://huggingface.co/rhasspy/piper-voices/resolve/v1.0.0/en/en_US/lessac/medium/en_US-lessac-medium.onnx.json
```

To use a different voice, put another `.onnx` file and its `.onnx.json` file in the same folder and pick it in **Voice → Choose Piper voice…**. **Voice → Which voice is used?** shows what EchoDrill found. Each spoken sentence is cached, so pressing Read again on the same line plays instantly.
