#pragma once

// The Mic window: say the sentence into the microphone and see how well it came across.
//
//   1. 🎤 Record (Space) records you. It stops by itself 2 s after you stop talking (voicedetect.h), or when
//      you press Space again; untick "Stop by itself" to always stop it yourself.
//   2. whisper.cpp (offline speech recognition) writes down what it heard. That is shown as
//      "What a listener hears": the words as someone who doesn't know the sentence would catch them.
//   3. That is compared with the sentence word by word (pronounce.h): green = clear, orange = almost or
//      unclear, red = heard as something else, grey = not heard. Plus a score out of 100.
//
// ▶ My voice plays your recording back; 🎬 Clip plays the line from the video and 🔊 Read speaks it, so you
// can compare. ◀ / ▶ move to the previous / next line.
//
// whisper.cpp is found from Settings: Settings (Mic → whisper settings…), next to echodrill(.exe), or in the
// usual build folders. It needs whisper-cli and a model file such as ggml-small.en.bin.

#include <QAudioFormat>
#include <QByteArray>
#include <QDialog>
#include <QElapsedTimer>
#include <QString>
#include <functional>
#include <memory>
#include <vector>

#include "pronounce.h"
#include "voicedetect.h"

class QAudioOutput;
class QAudioSource;
class QCheckBox;
class QIODevice;
class QLabel;
class QMediaPlayer;
class QProcess;
class QProgressBar;
class QPushButton;
class QTemporaryDir;
class QTimer;

class MicDialog : public QDialog {
    Q_OBJECT
public:
    // What the Mic window needs from the main window.
    struct Hooks {
        std::function<int()> lineCount;
        std::function<QString(int first, int last)> english;  // one line of plain speech
        std::function<QString(int first, int last)> korean;
        std::function<void(int first, int last)> goTo;         // the main window follows the Mic window
        std::function<void(int first, int last)> playClip;     // the line's clip from the video
        std::function<void(const QString&)> speak;             // the Read voice
        std::function<void()> pauseVideo;
    };

    MicDialog(Hooks hooks, QWidget* parent = nullptr);
    ~MicDialog() override;

    // Show this line (or chunk of lines). Called by the main window when it moves to another sentence.
    void setLine(int first, int last);

    // whisper.cpp
    // whisper-cli to use: the one picked in whisper settings, else the first found (a graphics-card build in
    // whisper.cpp/build-cuda first). `skip`: look past this one (it just failed). `useSaved` false: ignore the
    // setting (what would be found by itself).
    static QString findWhisperCli(const QString& skip = {}, bool useSaved = true);
    static QString findModel(const QString& whisperCli, bool useSaved = true);
    static bool isGpuBuild(const QString& whisperCli);  // built with CUDA or Vulkan (its ggml DLL next to it)
    void chooseWhisper();  // settings dialog: whisper-cli and model

protected:
    void closeEvent(QCloseEvent* e) override;

private:
    void buildUi();
    void showSentence();
    void step(int dir);
    void toggleRecord();
    void startRecording();
    void stopRecording(bool recognize);
    void onAudio();
    // The recording as 16 kHz mono 16-bit, what whisper wants. *seconds = its length.
    bool writeWav(const QString& path, double* seconds) const;
    void recognize();
    void runWhisper(const QString& cli);
    void onRecognized();
    void showResult(const pron::Result& r, const std::vector<pron::Heard>& heard);
    void playMine();
    void setBusy(const QString& message);
    void updateWhisperInfo();

    Hooks hooks_;
    int first_ = -1, last_ = -1;

    QLabel* where_ = nullptr;      // "Line 12 of 340"
    QLabel* korean_ = nullptr;
    QLabel* english_ = nullptr;
    QCheckBox* hideEnglish_ = nullptr;
    QCheckBox* autoStop_ = nullptr;
    QPushButton* prevBtn_ = nullptr;
    QPushButton* nextBtn_ = nullptr;
    QPushButton* clipBtn_ = nullptr;
    QPushButton* readBtn_ = nullptr;
    QPushButton* recordBtn_ = nullptr;
    QPushButton* mineBtn_ = nullptr;
    QProgressBar* level_ = nullptr;
    QLabel* state_ = nullptr;      // "Listening…", "Checking…"
    QLabel* score_ = nullptr;
    QLabel* heardLine_ = nullptr;  // what a listener hears
    QLabel* words_ = nullptr;      // the sentence, word by word, colored
    QLabel* tips_ = nullptr;
    QLabel* whisperInfo_ = nullptr;

    // recording
    QAudioSource* source_ = nullptr;
    QIODevice* input_ = nullptr;
    QAudioFormat format_;
    QByteArray pcm_;
    QElapsedTimer recClock_;
    std::unique_ptr<pron::VoiceDetector> vad_;  // when you have finished speaking
    QTimer* recTimer_ = nullptr;   // auto-stop checks

    // recognition
    QTemporaryDir* tmp_ = nullptr;
    QProcess* whisper_ = nullptr;
    QString sentence_;             // what was being scored
    QString model_, wav_;          // of the check under way
    double recSeconds_ = 0;        // length of the recording being checked
    QString cli_;                  // the whisper-cli running now
    bool retried_ = false;         // already fell back to another whisper-cli once
    QElapsedTimer checkClock_;

    // playback of my recording
    QMediaPlayer* player_ = nullptr;
    QAudioOutput* audioOut_ = nullptr;
};
