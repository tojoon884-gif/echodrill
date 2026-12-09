#pragma once

#include <QElapsedTimer>
#include <QMainWindow>
#include <QMediaPlayer>
#include <QSet>
#include <QString>
#include <vector>

#include "dictionary.h"
#include "subtitles.h"

class QAudioOutput;
class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QTimer;
class QProcess;
class QTextToSpeech;
class QToolButton;
class QVideoWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    void openVideo(const QString& path);
    void chooseVideo();  // shows the Open dialog

protected:
    void closeEvent(QCloseEvent* e) override;
    bool eventFilter(QObject* obj, QEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    enum class Mode { Practice, Free };

    void buildUi();
    void buildMenus();
    void buildShortcuts();
    void toggleFullscreen();

    // subtitles
    void autoLoadSubtitles();
    void loadSubtitleFile(const QString& path, sub::Lang forced);
    void rebuildItems();
    void fillList();

    // practice
    void showItem(int index);               // one sentence
    void showRange(int first, int last);    // several sentences practiced as one chunk
    void practiceSelection();               // chunk = the lines selected in the list
    int lastLine() const { return chunkEnd_ > cur_ ? chunkEnd_ : cur_; }
    QString rangeText(bool english) const;  // Korean or English of cur_..lastLine()
    QString listText(int i) const;
    void reveal();
    void replay();
    void step(int dir);
    void toggleHard();
    void readEnglish();  // text-to-speech of the current English line
    void speakText(const QString& text);

    // dictionary: click a word in the English line
    void setAnswer(const QString& english);          // shows the English line with clickable words
    QString linkify(const QString& english) const;
    void showWordPopup(const QString& word);
    bool ensureDictionary();
    void showDictionaryInfo();
    QString wordListPath() const;
    void saveWord(const QString& word, const QString& meaning);
    void showWordList();
    bool speakWithPiper(const QString& text, double speed);
    void playTtsFile(const QString& wav, double speed);
    void choosePiperVoice();
    QString piperExe() const;
    QString piperModel() const;
    QString currentEnglish() const;
    void setMode(Mode m);

    // A-B loop
    void setLoopA();
    void setLoopB();
    void clearLoop();
    void toggleContinue();  // Free play: stop/resume looping without clearing A and B
    void updateLoopButtons();

    // volume
    void applyVolume(int v);
    void toggleMute();

    void onTick();
    void jump(qint64 pos);  // seek, and ignore loop checks briefly while the backend catches up
    void updateFreeSubtitles(qint64 pos);
    void toggleKorean();  // Free play: show/hide the Korean subtitle
    void updateStatus();
    void updateCover();
    void saveProgress();
    void loadProgress();
    QString progressKey() const;
    static QString fmt(qint64 ms);

    // media
    QMediaPlayer* player_ = nullptr;
    QAudioOutput* audio_ = nullptr;
    QVideoWidget* video_ = nullptr;
    QStackedWidget* videoStack_ = nullptr;
    QLabel* cover_ = nullptr;

    // practice panel
    QLabel* prompt_ = nullptr;
    QLabel* answer_ = nullptr;
    Dictionary dict_;
    QListWidget* list_ = nullptr;
    QPushButton* freeBtn_ = nullptr;
    QPushButton* practiceBtn_ = nullptr;
    QPushButton* revealBtn_ = nullptr;
    QCheckBox* hideVideo_ = nullptr;
    QCheckBox* showEnglish_ = nullptr;
    QCheckBox* repeatClip_ = nullptr;
    QCheckBox* hardOnly_ = nullptr;
    QPushButton* prevBtn_ = nullptr;
    QPushButton* nextBtn_ = nullptr;
    QPushButton* hardBtn_ = nullptr;
    QWidget* loopBox_ = nullptr;        // Set A / Set B / Clear / Continue (Free play only)
    QPushButton* setABtn_ = nullptr;
    QPushButton* setBBtn_ = nullptr;
    QPushButton* clearBtn_ = nullptr;
    QPushButton* continueBtn_ = nullptr;

    // transport
    QSlider* seek_ = nullptr;
    QLabel* time_ = nullptr;
    QComboBox* speed_ = nullptr;
    QToolButton* mute_ = nullptr;
    QSlider* volume_ = nullptr;

    QTimer* tick_ = nullptr;

    // state
    QString videoPath_;
    std::vector<sub::Cue> english_, korean_;
    QString englishSrc_, koreanSrc_;
    std::vector<sub::Item> items_;
    QSet<int> hard_;
    int cur_ = -1;
    int chunkEnd_ = -1;  // > cur_ while practicing cur_..chunkEnd_ as one chunk
    bool revealed_ = false;
    Mode mode_ = Mode::Free;  // start as a normal video player
    qint64 pendingSeek_ = -1;
    QElapsedTimer seekClock_;
    QElapsedTimer fullscreenClock_;  // one double-click can reach us twice (window + widget)

    // text-to-speech: Qt TextToSpeech when built with it, else spd-say / espeak-ng
    QTextToSpeech* tts_ = nullptr;
    QProcess* ttsProc_ = nullptr;
    QProcess* piperProc_ = nullptr;     // Piper neural voice (human-like), preferred when installed
    QMediaPlayer* ttsPlayer_ = nullptr; // plays Piper's WAV output
    QAudioOutput* ttsAudio_ = nullptr;

    qint64 loopA_ = -1, loopB_ = -1;
    bool loopRepeat_ = false;  // true: jump back to A at B; false: pause at B
    bool continue_ = false;    // Free play: A and B kept, but playback goes on past B
    bool muted_ = false;
    bool hideKorean_ = false;  // Free play: Korean subtitle hidden (double-click the left pane)
    int voiceVolume_ = 60;   // Read voice loudness relative to the video, in %
    double readLevel() const;   // 0..1 for speech engines (main volume x Read volume)
    float readLinear() const;   // the same as a linear factor for QAudioOutput
};
