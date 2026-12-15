#include "mainwindow.h"
#include "micdialog.h"

#include <QAction>
#include <QAudio>
#include <QApplication>
#include <QAudioOutput>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCryptographicHash>
#include <QCursor>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHeaderView>
#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QMouseEvent>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QTableWidget>
#include <QTextStream>
#include <QSettings>
#include <QShortcut>
#include <QSlider>
#include <QProcess>
#include <QProxyStyle>
#include <QSpinBox>
#include <QStandardPaths>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <QVideoWidget>
#include <algorithm>
#include <functional>

#ifdef ECHODRILL_HAVE_QTTTS
#include <QTextToSpeech>
#endif

namespace {
// Lets a click anywhere on a slider jump straight there (instead of stepping a page).
class JumpClickStyle : public QProxyStyle {
public:
    int styleHint(StyleHint hint, const QStyleOption* opt = nullptr, const QWidget* w = nullptr,
                  QStyleHintReturn* ret = nullptr) const override {
        if (hint == QStyle::SH_Slider_AbsoluteSetButtons) return Qt::LeftButton;
        return QProxyStyle::styleHint(hint, opt, w, ret);
    }
};

constexpr qint64 kPreRollMs = 150;   // start the clip a little early
constexpr qint64 kPostRollMs = 350;  // and let it run a little past the line
const QStringList kSubtitleSuffixes = {"srt", "smi", "sami", "vtt"};
const QStringList kVideoFilter = {"*.mp4", "*.mkv", "*.avi", "*.mov", "*.webm", "*.m4v", "*.wmv", "*.mpg"};

QString q(const std::string& s) { return QString::fromUtf8(s.data(), int(s.size())); }
}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    player_ = new QMediaPlayer(this);
    audio_ = new QAudioOutput(this);
    player_->setAudioOutput(audio_);

    tick_ = new QTimer(this);
    tick_->setInterval(15);
    connect(tick_, &QTimer::timeout, this, &MainWindow::onTick);

    buildUi();
    buildMenus();
    buildShortcuts();
    setAcceptDrops(true);
    // Double-click on the video toggles full screen. The video is drawn in its own
    // native window inside QVideoWidget, so its clicks never reach the widget:
    // watch the whole application instead and check where the click landed.
    qApp->installEventFilter(this);

    connect(player_, &QMediaPlayer::playbackStateChanged, this, [this](QMediaPlayer::PlaybackState s) {
        if (s == QMediaPlayer::PlayingState) tick_->start(); else tick_->stop();
    });
    connect(player_, &QMediaPlayer::durationChanged, this, [this](qint64 d) { seek_->setRange(0, int(d)); });
    connect(player_, &QMediaPlayer::positionChanged, this, [this](qint64 p) {
        if (!seek_->isSliderDown()) seek_->setValue(int(p));
        time_->setText(fmt(p) + " / " + fmt(player_->duration()));
        if (mode_ == Mode::Free) updateFreeSubtitles(p);
    });
    connect(player_, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus s) {
        if ((s == QMediaPlayer::LoadedMedia || s == QMediaPlayer::BufferedMedia) && pendingSeek_ >= 0) {
            player_->setPosition(pendingSeek_);
            pendingSeek_ = -1;
        }
    });
    connect(player_, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString& msg) {
        statusBar()->showMessage("Video error: " + msg, 8000);
    });

    QSettings s;
    restoreGeometry(s.value("window/geometry").toByteArray());
    hideVideo_->setChecked(s.value("options/hideVideo", true).toBool());
    showEnglish_->setChecked(s.value("options/showEnglish", true).toBool());
    repeatClip_->setChecked(s.value("options/repeatClip", false).toBool());
    speed_->setCurrentIndex(s.value("options/speedIndex", 3).toInt());
    volume_->setValue(s.value("options/volume", 80).toInt());
    hideKorean_ = s.value("options/hideKorean", false).toBool();
    applyVolume(volume_->value());
    hardBtn_->setVisible(false);  // starts in Free play: loop buttons instead of ★
    setWindowTitle("EchoDrill");
    updateStatus();
}

// ---------------------------------------------------------------- UI

void MainWindow::buildUi() {
    video_ = new QVideoWidget;
    player_->setVideoOutput(video_);

    cover_ = new QLabel("Think of the English sentence…\n\nSpace: play the clip");
    cover_->setAlignment(Qt::AlignCenter);
    cover_->setStyleSheet("background:#111; color:#888; font-size:16pt;");

    videoStack_ = new QStackedWidget;
    videoStack_->addWidget(video_);
    videoStack_->addWidget(cover_);
    videoStack_->setMinimumSize(480, 270);

    prompt_ = new QLabel;
    prompt_->setWordWrap(true);
    prompt_->setTextFormat(Qt::PlainText);
    prompt_->setAlignment(Qt::AlignCenter);
    prompt_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    prompt_->setStyleSheet("font-size:24pt; color:#f2f2f2; padding:8px;");
    prompt_->setMinimumHeight(90);
    prompt_->setText("Open a video: click 📂 Open video…, press Ctrl+O, or drop a file here.");

    answer_ = new QLabel;
    answer_->setWordWrap(true);
    answer_->setTextFormat(Qt::RichText);   // each word is a link: click it for the dictionary
    answer_->setAlignment(Qt::AlignCenter);
    answer_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    answer_->setOpenExternalLinks(false);
    answer_->setToolTip("Click a word to look it up");
    connect(answer_, &QLabel::linkActivated, this, [this](const QString& link) {
        if (link.startsWith("w:")) showWordPopup(QUrl::fromPercentEncoding(link.mid(2).toUtf8()));
    });
    answer_->setStyleSheet("font-size:20pt; color:#ffd479; padding:4px;");
    answer_->setMinimumHeight(70);

    // Korean on the left, English on the right, split by a thin line
    answer_->setMinimumHeight(90);
    auto* textPanel = new QWidget;
    textPanel->setStyleSheet("background:#1b1b1b;");
    auto* sep = new QWidget;
    sep->setFixedWidth(1);
    sep->setStyleSheet("background:#444;");
    auto* tl = new QHBoxLayout(textPanel);
    tl->addWidget(prompt_, 1);
    tl->addWidget(sep);
    tl->addWidget(answer_, 1);

    auto mkBtn = [](const QString& t) {
        auto* b = new QPushButton(t);
        b->setFocusPolicy(Qt::NoFocus);
        return b;
    };
    prevBtn_ = mkBtn("◀ Prev");
    revealBtn_ = mkBtn("Play / Pause (Space)");
    nextBtn_ = mkBtn("Next ▶");
    hardBtn_ = mkBtn("★ Hard (H)");
    auto* readBtn = mkBtn("🔊 Read (T)");
    readBtn->setToolTip("Speak the English sentence with a computer voice (T)");
    connect(readBtn, &QPushButton::clicked, this, &MainWindow::readEnglish);
    auto* micBtn = mkBtn("🎤 Mic");
    micBtn->setToolTip("Say the sentence into the microphone and see how well it came across");
    connect(micBtn, &QPushButton::clicked, this, &MainWindow::openMic);
    revealBtn_->setMinimumWidth(160);
    connect(prevBtn_, &QPushButton::clicked, this, [this] { step(-1); });
    connect(nextBtn_, &QPushButton::clicked, this, [this] { step(+1); });
    connect(hardBtn_, &QPushButton::clicked, this, &MainWindow::toggleHard);

    // A-B loop buttons, like EverPlayer (shown in Free play mode)
    setABtn_ = mkBtn("Set A [");
    setBBtn_ = mkBtn("Set B ]");
    clearBtn_ = mkBtn("Clear \\");
    continueBtn_ = mkBtn("Continue (L)");
    setABtn_->setToolTip("Set the loop start here ([)");
    setBBtn_->setToolTip("Set the loop end here and start looping (])");
    clearBtn_->setToolTip("Remove the loop (\\)");
    continueBtn_->setToolTip("Stop looping and play on, keeping A and B. Press again to loop A-B again (L)");
    continueBtn_->setCheckable(true);
    connect(setABtn_, &QPushButton::clicked, this, &MainWindow::setLoopA);
    connect(setBBtn_, &QPushButton::clicked, this, &MainWindow::setLoopB);
    connect(clearBtn_, &QPushButton::clicked, this, &MainWindow::clearLoop);
    connect(continueBtn_, &QPushButton::clicked, this, &MainWindow::toggleContinue);
    loopBox_ = new QWidget;
    auto* lb = new QHBoxLayout(loopBox_);
    lb->setContentsMargins(0, 0, 0, 0);
    for (auto* b : {setABtn_, setBBtn_, clearBtn_, continueBtn_}) lb->addWidget(b);
    connect(revealBtn_, &QPushButton::clicked, this, [this] {
        if (mode_ == Mode::Free) {
            player_->playbackState() == QMediaPlayer::PlayingState ? player_->pause() : player_->play();
        } else if (!revealed_) reveal(); else replay();
    });

    // Two mode buttons; the active one stays pressed. M switches between them.
    freeBtn_ = mkBtn("▶ Free play (M)");
    practiceBtn_ = mkBtn("🎯 Practice (M)");
    freeBtn_->setToolTip("Play the video normally, with subtitles");
    practiceBtn_->setToolTip("See the Korean line, say it in English, then hear the clip");
    for (auto* b : {freeBtn_, practiceBtn_}) {
        b->setCheckable(true);
        b->setMinimumWidth(150);
    }
    freeBtn_->setChecked(true);
    connect(freeBtn_, &QPushButton::clicked, this, [this] { setMode(Mode::Free); });
    connect(practiceBtn_, &QPushButton::clicked, this, [this] { setMode(Mode::Practice); });

    auto* openBtn = mkBtn("📂 Open video…");
    openBtn->setToolTip("Open a video (Ctrl+O)");
    connect(openBtn, &QPushButton::clicked, this, &MainWindow::chooseVideo);

    auto* btnRow = new QHBoxLayout;
    btnRow->addWidget(openBtn);
    btnRow->addSpacing(16);
    btnRow->addWidget(prevBtn_);
    btnRow->addWidget(revealBtn_);
    btnRow->addWidget(nextBtn_);
    btnRow->addSpacing(16);
    btnRow->addWidget(loopBox_);
    btnRow->addWidget(hardBtn_);
    btnRow->addWidget(readBtn);
    btnRow->addWidget(micBtn);
    btnRow->addStretch();
    btnRow->addWidget(freeBtn_);
    btnRow->addWidget(practiceBtn_);

    seek_ = new QSlider(Qt::Horizontal);
    seek_->setFocusPolicy(Qt::NoFocus);
    auto* seekStyle = new JumpClickStyle;  // click the bar to move the play point there
    seekStyle->setParent(seek_);
    seek_->setStyle(seekStyle);
    connect(seek_, &QSlider::sliderMoved, this, [this](int v) { player_->setPosition(v); });
    // a click (with no drag) only moves the handle: seek when the button is released
    connect(seek_, &QSlider::sliderReleased, this, [this] { jump(seek_->value()); });
    time_ = new QLabel("0:00 / 0:00");
    speed_ = new QComboBox;
    speed_->setFocusPolicy(Qt::NoFocus);
    for (double r : {0.5, 0.75, 0.9, 1.0, 1.2}) speed_->addItem(QString::number(r) + "x", r);
    connect(speed_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int) { player_->setPlaybackRate(speed_->currentData().toDouble()); });

    // volume: mute button + slider, like EverPlayer (↑ / ↓ keys)
    mute_ = new QToolButton;
    mute_->setFocusPolicy(Qt::NoFocus);
    mute_->setToolTip("Mute / unmute");
    mute_->setIcon(style()->standardIcon(QStyle::SP_MediaVolume));
    connect(mute_, &QToolButton::clicked, this, &MainWindow::toggleMute);
    volume_ = new QSlider(Qt::Horizontal);
    volume_->setRange(0, 100);
    volume_->setFixedWidth(110);
    volume_->setFocusPolicy(Qt::NoFocus);
    volume_->setToolTip("Volume (↑ / ↓)");
    connect(volume_, &QSlider::valueChanged, this, &MainWindow::applyVolume);

    auto* transport = new QHBoxLayout;
    transport->addWidget(seek_, 1);
    transport->addWidget(time_);
    transport->addSpacing(8);
    transport->addWidget(mute_);
    transport->addWidget(volume_);
    transport->addSpacing(8);
    transport->addWidget(new QLabel("Speed"));
    transport->addWidget(speed_);

    auto* left = new QWidget;
    auto* ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 0);
    ll->addWidget(videoStack_, 1);
    ll->addWidget(textPanel);
    ll->addLayout(btnRow);
    ll->addLayout(transport);

    // right side: options + sentence list
    hideVideo_ = new QCheckBox("Hide video until reveal (V)");
    showEnglish_ = new QCheckBox("Show English text on reveal (E)");
    repeatClip_ = new QCheckBox("Repeat clip until Next");
    hardOnly_ = new QCheckBox("Practice ★ lines only");
    for (auto* c : {hideVideo_, showEnglish_, repeatClip_, hardOnly_}) c->setFocusPolicy(Qt::NoFocus);

    connect(hideVideo_, &QCheckBox::toggled, this, [this] { updateCover(); });
    connect(showEnglish_, &QCheckBox::toggled, this, [this](bool on) {
        if (mode_ == Mode::Free) updateFreeSubtitles(player_->position());
        else if (revealed_ && cur_ >= 0) setAnswer(on ? rangeText(true) : QString());
    });
    connect(repeatClip_, &QCheckBox::toggled, this, [this](bool on) {
        if (mode_ == Mode::Practice && revealed_) loopRepeat_ = on;
    });
    connect(hardOnly_, &QCheckBox::toggled, this, [this](bool) {
        fillList();
        if (hardOnly_->isChecked() && !hard_.contains(cur_)) step(+1);
    });

    auto* opts = new QGroupBox("Practice options");
    auto* form = new QFormLayout(opts);
    form->addRow(hideVideo_);
    form->addRow(showEnglish_);
    form->addRow(repeatClip_);
    form->addRow(hardOnly_);

    list_ = new QListWidget;
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setWordWrap(true);
    // click: jump to a line; Shift+click / Ctrl+click: practice the selected lines as one chunk
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) {
        if (QApplication::keyboardModifiers() & (Qt::ShiftModifier | Qt::ControlModifier)) {
            const auto sel = list_->selectedItems();
            if (sel.size() >= 2) practiceSelection();
            else if (sel.size() == 1) {  // Ctrl+click took it back down to one line
                if (mode_ == Mode::Practice) showItem(sel.front()->data(Qt::UserRole).toInt());
            }
            return;
        }
        int idx = it->data(Qt::UserRole).toInt();
        if (mode_ == Mode::Free) {
            player_->setPosition(std::max<qint64>(0, items_[idx].startMs - kPreRollMs));
            player_->play();
            cur_ = idx;
            if (mic_ && mic_->isVisible()) mic_->setLine(idx, idx);
        } else {
            showItem(idx);
        }
    });

    auto* right = new QWidget;
    auto* rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->addWidget(opts);
    auto* listLabel = new QLabel("Sentences (click to jump, Shift+click to practice several as one chunk)");
    listLabel->setWordWrap(true);
    rl->addWidget(listLabel);
    rl->addWidget(list_, 1);

    auto* split = new QSplitter;
    split->addWidget(left);
    split->addWidget(right);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    setCentralWidget(split);
    resize(1280, 800);

    auto* perm = new QLabel;
    perm->setObjectName("statusInfo");
    statusBar()->addPermanentWidget(perm, 1);
}

void MainWindow::buildMenus() {
    // Actions are created explicitly: QMenu::addAction overloads differ across Qt 6 versions.
    auto act = [this](QMenu* menu, const QString& text, auto fn, const QKeySequence& key = {}) {
        auto* a = new QAction(text, this);
        if (!key.isEmpty()) a->setShortcut(key);
        connect(a, &QAction::triggered, this, fn);
        menu->addAction(a);
    };
    auto* file = menuBar()->addMenu("&File");
    act(file, "&Open video…", [this] { chooseVideo(); }, QKeySequence::Open);
    auto loadSub = [this](sub::Lang lang, const QString& title) {
        QString f = QFileDialog::getOpenFileName(this, title, QFileInfo(videoPath_).path(),
                                                 "Subtitles (*.srt *.smi *.sami *.vtt);;All files (*)");
        if (f.isEmpty()) return;
        loadSubtitleFile(f, lang);
        rebuildItems();
    };
    act(file, "Load &English subtitle…", [loadSub] { loadSub(sub::Lang::English, "English subtitle"); });
    act(file, "Load &Korean subtitle…", [loadSub] { loadSub(sub::Lang::Korean, "Korean subtitle"); });
    file->addSeparator();
    act(file, "&Quit", [this] { close(); }, QKeySequence::Quit);

    auto* words = menuBar()->addMenu("&Words");
    act(words, "&Word list…", [this] { showWordList(); });
    act(words, "&Dictionary…", [this] { showDictionaryInfo(); });

    auto* voice = menuBar()->addMenu("&Voice");
    act(voice, "Chatterbox &settings…", [this] { configureChatterbox(); });

    // Read volume: a slider right inside the menu, relative to the video's volume
    {
        voiceVolume_ = std::clamp(QSettings().value("options/voiceVolume", 60).toInt(), 0, 100);
        auto* box = new QWidget;
        auto* row = new QHBoxLayout(box);
        row->setContentsMargins(28, 4, 12, 4);
        auto* name = new QLabel("Read volume");
        auto* slider = new QSlider(Qt::Horizontal);
        auto* value = new QLabel(QString("%1%").arg(voiceVolume_));
        slider->setRange(0, 100);
        slider->setValue(voiceVolume_);
        slider->setFixedWidth(140);
        slider->setToolTip("Loudness of the Read voice compared with the video");
        value->setMinimumWidth(36);
        row->addWidget(name);
        row->addWidget(slider);
        row->addWidget(value);
        connect(slider, &QSlider::valueChanged, this, [this, value](int v) {
            voiceVolume_ = v;
            value->setText(QString("%1%").arg(v));
            if (ttsAudio_) ttsAudio_->setVolume(readLinear());
#ifdef ECHODRILL_HAVE_QTTTS
            if (tts_) tts_->setVolume(readLevel());
#endif
        });
        auto* wa = new QWidgetAction(this);
        wa->setDefaultWidget(box);
        voice->addAction(wa);
        voice->addSeparator();
    }
    act(voice, "&Which voice is used?", [this] {
        const QString url = QSettings().value("tts/chatterboxUrl", "http://127.0.0.1:8004").toString();
        const QString voiceName = QSettings().value("tts/chatterboxVoice").toString();
        QMessageBox::information(this, "Read voice",
            "Chatterbox TTS Server\n\nAPI: " + url + "/v1/audio/speech\nVoice: " +
            (voiceName.isEmpty() ? "Server default" : voiceName) +
            "\n\nStart Chatterbox-TTS-Server before using Read.");
    });

    auto* micMenu = menuBar()->addMenu("&Mic");
    act(micMenu, "🎤 &Practice with the microphone…", [this] { openMic(); });
    act(micMenu, "&whisper settings…", [this] {
        openMic();
        mic_->chooseWhisper();
    });

    auto* help = menuBar()->addMenu("&Help");
    act(help, "&Keyboard shortcuts", [this] {
        QMessageBox::information(this, "Keyboard shortcuts",
            "Practice mode\n"
            "  Space\tReveal / replay the clip\n"
            "  Enter, →\tNext sentence\n"
            "  ←\tPrevious sentence\n"
            "  R\tReplay clip\n"
            "  H\tMark / unmark as hard (★)\n"
            "  E\tShow / hide English text\n"
            "  V\tHide / show video before reveal\n"
            "  Shift+click list\tPractice several lines as one chunk\n"
            "\t(click the first line, Shift+click the last; Ctrl+click adds one)\n\n"
            "Free play mode (default)\n"
            "  Space\tPlay / pause\n"
            "  ← / →\tBack / forward 5 s\n"
            "  ◀ Prev / Next ▶\tJump to previous / next sentence\n"
            "  [  ]\tSet A / Set B (A-B loop)\n"
            "  \\\tClear the loop\n"
            "  L\tContinue: play on past B, keeping A and B\n\n"
            "Both modes\n"
            "  Click a word\tLook it up (English line)\n"
            "  ↑ / ↓\tVolume up / down\n"
            "  M\tSwitch Practice / Free play\n"
            "  - / =\tSlower / faster\n"
            "  F11, double-click video\tFull screen (Esc to leave)");
    });
    act(help, "&About", [this] {
        QMessageBox::about(this, "About EchoDrill",
                           "EchoDrill 0.1\n\nSee a Korean line, say it in English, then hear the original.\n"
                           "A-B looping like EverPlayer.\n\nVideo backend: " +
                               qApp->property("mediaBackend").toString());
    });
}

void MainWindow::buildShortcuts() {
    auto sc = [this](const QKeySequence& k, auto fn) {
        auto* s = new QShortcut(k, this);
        s->setContext(Qt::WindowShortcut);
        connect(s, &QShortcut::activated, this, fn);
    };
    sc(Qt::Key_Space, [this] { revealBtn_->click(); });
    sc(Qt::Key_Return, [this] { if (mode_ == Mode::Practice) step(+1); });
    sc(Qt::Key_Enter, [this] { if (mode_ == Mode::Practice) step(+1); });
    sc(Qt::Key_Right, [this] {
        if (mode_ == Mode::Practice) step(+1);
        else player_->setPosition(std::min(player_->duration(), player_->position() + 5000));
    });
    sc(Qt::Key_Left, [this] {
        if (mode_ == Mode::Practice) step(-1);
        else player_->setPosition(std::max<qint64>(0, player_->position() - 5000));
    });
    sc(Qt::Key_R, [this] { if (mode_ == Mode::Practice) replay(); });
    sc(Qt::Key_H, [this] { toggleHard(); });
    sc(Qt::Key_T, [this] { readEnglish(); });
    sc(Qt::Key_E, [this] { showEnglish_->toggle(); });
    sc(Qt::Key_V, [this] { hideVideo_->toggle(); });
    sc(Qt::Key_M, [this] { setMode(mode_ == Mode::Free ? Mode::Practice : Mode::Free); });
    sc(Qt::Key_BracketLeft, [this] { setLoopA(); });
    sc(Qt::Key_BracketRight, [this] { setLoopB(); });
    sc(Qt::Key_Backslash, [this] { clearLoop(); });
    sc(Qt::Key_L, [this] { toggleContinue(); });
    sc(Qt::Key_Up, [this] { volume_->setValue(volume_->value() + 5); });
    sc(Qt::Key_Down, [this] { volume_->setValue(volume_->value() - 5); });
    sc(Qt::Key_Minus, [this] { speed_->setCurrentIndex(std::max(0, speed_->currentIndex() - 1)); });
    sc(Qt::Key_Equal, [this] { speed_->setCurrentIndex(std::min(speed_->count() - 1, speed_->currentIndex() + 1)); });
    sc(Qt::Key_F11, [this] { toggleFullscreen(); });
    sc(Qt::Key_Escape, [this] { if (isFullScreen()) toggleFullscreen(); });
}

void MainWindow::toggleFullscreen() {
    const bool fs = !isFullScreen();
    if (fs) showFullScreen(); else showNormal();
    // like EverPlayer: no menu or status bar in full screen
    menuBar()->setVisible(!fs);
    statusBar()->setVisible(!fs);
}

bool MainWindow::eventFilter(QObject* obj, QEvent* e) {
    if (e->type() == QEvent::MouseButtonDblClick && isActiveWindow()) {
        auto* me = static_cast<QMouseEvent*>(e);
        // Free play: double-click the Korean pane to hide/show the Korean subtitle
        if (obj == prompt_ && me->button() == Qt::LeftButton && mode_ == Mode::Free) {
            toggleKorean();
            return true;
        }
        const QPoint p = videoStack_->mapFromGlobal(me->globalPosition().toPoint());
        if (me->button() == Qt::LeftButton && videoStack_->isVisible() && videoStack_->rect().contains(p)) {
            if (!fullscreenClock_.isValid() || fullscreenClock_.elapsed() > 400) {
                fullscreenClock_.restart();
                toggleFullscreen();
            }
            return true;
        }
    }
    return QMainWindow::eventFilter(obj, e);
}

// ---------------------------------------------------------------- files

void MainWindow::chooseVideo() {
    // Start where the current (or last) video is, with that file preselected.
    QString start = videoPath_;
    if (start.isEmpty()) start = QSettings().value("lastVideo").toString();
    if (start.isEmpty() || !QFileInfo::exists(start))
        start = QDir::homePath() + "/project/english_practice/videos";
    if (!QFileInfo::exists(start)) start = QDir::homePath();
    //const QString f = QFileDialog::getOpenFileName(this, "Open video", start,
    //                                               "Videos (" + kVideoFilter.join(' ') + ");;All files (*)");
    //if (!f.isEmpty()) openVideo(f);

    QFileDialog dialog(this, "Open video", start);

    dialog.setOption(QFileDialog::DontUseNativeDialog, true);
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setAcceptMode(QFileDialog::AcceptOpen);

    dialog.setNameFilter(
       "Videos (" + kVideoFilter.join(' ') + ");;All files (*)"
    );

    dialog.setMinimumSize(850, 550);

    if (auto* edit = dialog.findChild<QLineEdit*>("fileNameEdit")) {
        edit->setTextMargins(8, 2, 8, 2);
        edit->setMinimumHeight(30);
    }

    if (dialog.exec() == QDialog::Accepted) {
        const QStringList files = dialog.selectedFiles();
        if (!files.isEmpty())
           openVideo(files.first());
    }
}

void MainWindow::openVideo(const QString& path) {
    if (!QFileInfo::exists(path)) {
        QMessageBox::warning(this, "EchoDrill", "File not found:\n" + path);
        return;
    }
    saveProgress();
    videoPath_ = QFileInfo(path).absoluteFilePath();
    english_.clear();
    korean_.clear();
    englishSrc_.clear();
    koreanSrc_.clear();
    hard_.clear();
    cur_ = -1;
    chunkEnd_ = -1;
    loopA_ = loopB_ = -1;
    continue_ = false;
    pendingSeek_ = -1;
    player_->setSource(QUrl::fromLocalFile(videoPath_));
    player_->setPlaybackRate(speed_->currentData().toDouble());
    setWindowTitle(QFileInfo(videoPath_).fileName() + " — EchoDrill");
    autoLoadSubtitles();
    rebuildItems();
    updateStatus();
    if (mode_ == Mode::Free) player_->play();
}

void MainWindow::autoLoadSubtitles() {
    QFileInfo fi(videoPath_);
    const QString base = fi.completeBaseName();
    QStringList names = fi.dir().entryList(QDir::Files, QDir::Name);
    for (const QString& n : names) {
        if (!n.startsWith(base + ".", Qt::CaseInsensitive)) continue;
        if (!kSubtitleSuffixes.contains(QFileInfo(n).suffix().toLower())) continue;
        loadSubtitleFile(fi.dir().filePath(n), sub::Lang::Unknown);
    }
}

// forced == Unknown: automatic (fill whichever language is still empty).
// forced == English/Korean: replace that language with this file.
void MainWindow::loadSubtitleFile(const QString& path, sub::Lang forced) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        statusBar()->showMessage("Cannot read " + path, 6000);
        return;
    }
    const QByteArray bytes = f.readAll();
    const QString name = QFileInfo(path).fileName();
    auto tracks = sub::parse(std::string(bytes.constData(), size_t(bytes.size())), name.toStdString());
    if (tracks.empty()) {
        statusBar()->showMessage("No subtitles found in " + name, 6000);
        return;
    }
    if (forced != sub::Lang::Unknown) {
        auto it = std::find_if(tracks.begin(), tracks.end(), [&](const sub::Track& t) { return t.lang == forced; });
        const sub::Track& t = it != tracks.end() ? *it : tracks.front();
        auto cues = t.cues;
        if (forced == sub::Lang::English && t.lang != sub::Lang::English)
            for (auto& c : cues) c.text = sub::cleanEnglish(c.text);
        (forced == sub::Lang::English ? english_ : korean_) = cues;
        (forced == sub::Lang::English ? englishSrc_ : koreanSrc_) = name;
        return;
    }
    for (const auto& t : tracks) {
        if (t.lang == sub::Lang::English && english_.empty()) { english_ = t.cues; englishSrc_ = name; }
        else if (t.lang == sub::Lang::Korean && korean_.empty()) { korean_ = t.cues; koreanSrc_ = name; }
    }
}

void MainWindow::rebuildItems() {
    if (!english_.empty()) {
        items_ = sub::pair(english_, korean_);
    } else {
        items_.clear();
        for (const auto& c : korean_) items_.push_back({c.startMs, c.endMs, "", c.text});
    }
    loadProgress();
    fillList();
    if (items_.empty()) {
        prompt_->setText(videoPath_.isEmpty() ? "Open a video (Ctrl+O) or drop one here."
                                              : "No subtitles found next to this video.\nUse File → Load subtitle.");
        answer_->clear();
        updateCover();
        updateStatus();
        return;
    }
    if (mode_ == Mode::Practice) showItem(std::clamp(cur_, 0, int(items_.size()) - 1));
    else updateFreeSubtitles(player_->position());
    if (korean_.empty())
        statusBar()->showMessage("No Korean subtitle found — prompts will be empty. Use File → Load Korean subtitle.", 10000);
}

void MainWindow::fillList() {
    list_->clear();
    for (int i = 0; i < int(items_.size()); ++i) {
        auto* li = new QListWidgetItem(listText(i));
        li->setData(Qt::UserRole, i);
        li->setToolTip(q(items_[i].english));
        list_->addItem(li);
        li->setHidden(hardOnly_->isChecked() && !hard_.contains(i));
    }
    if (cur_ >= 0 && cur_ < list_->count()) list_->setCurrentRow(cur_);
}

// ---------------------------------------------------------------- practice

QString MainWindow::listText(int i) const {
    const auto& it = items_[i];
    const QString text = q(it.korean.empty() ? it.english : it.korean).replace('\n', ' ');
    return QString("%1  %2%3").arg(i + 1).arg(QString(hard_.contains(i) ? "★ " : ""), text);
}

QString MainWindow::rangeText(bool english) const {
    if (cur_ < 0 || cur_ >= int(items_.size())) return {};
    QStringList lines;
    for (int i = cur_; i <= lastLine() && i < int(items_.size()); ++i) {
        const QString t = q(english ? items_[i].english : items_[i].korean).trimmed();
        if (!t.isEmpty()) lines << t;
    }
    return lines.join('\n');
}

void MainWindow::showItem(int index) { showRange(index, index); }

void MainWindow::showRange(int first, int last) {
    if (items_.empty()) return;
    const int n = int(items_.size());
    cur_ = std::clamp(std::min(first, last), 0, n - 1);
    const int end = std::clamp(std::max(first, last), 0, n - 1);
    chunkEnd_ = end > cur_ ? end : -1;
    revealed_ = false;

    loopA_ = std::max<qint64>(0, items_[cur_].startMs - kPreRollMs);
    loopB_ = items_[end].endMs + kPostRollMs;
    loopRepeat_ = false;

    player_->pause();
    if (player_->mediaStatus() == QMediaPlayer::LoadedMedia || player_->mediaStatus() == QMediaPlayer::BufferedMedia ||
        player_->mediaStatus() == QMediaPlayer::EndOfMedia)
        player_->setPosition(loopA_);
    else
        pendingSeek_ = loopA_;

    const QString korean = rangeText(false);
    prompt_->setText(korean.isEmpty() ? "(no Korean line here — just listen and repeat)" : korean);
    // smaller text for a long chunk so it fits
    const int lines = end - cur_ + 1;
    prompt_->setStyleSheet(QString("font-size:%1pt; color:#f2f2f2; padding:8px;").arg(lines > 2 ? 18 : 24));
    answer_->setStyleSheet(QString("font-size:%1pt; color:#ffd479; padding:4px;").arg(lines > 2 ? 16 : 20));
    answer_->clear();
    revealBtn_->setText("Reveal (Space)");
    list_->setCurrentRow(cur_);  // selects just this line...
    for (int i = cur_ + 1; i <= end; ++i)  // ...and the rest of the chunk
        if (auto* li = list_->item(i)) li->setSelected(true);
    list_->scrollToItem(list_->currentItem(), QAbstractItemView::PositionAtCenter);
    if (lines > 1) statusBar()->showMessage(QString("Chunk: lines %1–%2 (%3 sentences)").arg(cur_ + 1).arg(end + 1).arg(lines), 5000);
    updateCover();
    saveProgress();
    updateStatus();
    if (mic_ && mic_->isVisible()) mic_->setLine(cur_, end);
}

void MainWindow::reveal() {
    if (mode_ != Mode::Practice || cur_ < 0) return;
    revealed_ = true;
    setAnswer(showEnglish_->isChecked() ? rangeText(true) : QString());
    revealBtn_->setText("Replay (Space)");
    updateCover();
    loopRepeat_ = repeatClip_->isChecked();
    jump(loopA_);
    player_->play();
    updateStatus();
}

void MainWindow::replay() {
    if (cur_ < 0) return;
    if (!revealed_) { reveal(); return; }
    jump(loopA_);
    player_->play();
}

void MainWindow::step(int dir) {
    if (items_.empty()) return;
    if (mode_ == Mode::Free) {
        // jump to the previous/next sentence and keep playing
        const qint64 pos = player_->position();
        int i = 0;
        while (i < int(items_.size()) && items_[i].startMs <= pos + 50) ++i;  // i = first line after pos
        int target = dir > 0 ? i : i - 2;  // i-1 is the line now playing
        if (dir < 0 && i - 1 >= 0 && pos - items_[i - 1].startMs > 1500) target = i - 1;  // restart current line
        target = std::clamp(target, 0, int(items_.size()) - 1);
        player_->setPosition(std::max<qint64>(0, items_[target].startMs - kPreRollMs));
        cur_ = target;
        chunkEnd_ = -1;
        list_->setCurrentRow(target);
        return;
    }
    const bool onlyHard = hardOnly_->isChecked();
    if (onlyHard && hard_.isEmpty()) {
        statusBar()->showMessage("No ★ lines yet — press H on a sentence to mark it.", 5000);
        return;
    }
    int i = dir > 0 ? lastLine() : cur_;  // after a chunk, Next goes on from its last line
    for (int n = 0; n < int(items_.size()); ++n) {
        i += dir;
        if (i < 0 || i >= int(items_.size())) {
            if (!onlyHard) return;  // stop at the ends
            i = (i + int(items_.size())) % int(items_.size());  // wrap through ★ lines
        }
        if (!onlyHard || hard_.contains(i)) { showItem(i); return; }
    }
}

void MainWindow::toggleHard() {
    if (cur_ < 0 || cur_ >= int(items_.size())) return;
    const int last = mode_ == Mode::Practice ? lastLine() : cur_;
    // a chunk is marked as a whole: if any line isn't ★ yet, mark them all; else unmark all
    bool allHard = true;
    for (int i = cur_; i <= last; ++i) allHard = allHard && hard_.contains(i);
    for (int i = cur_; i <= last; ++i) {
        if (allHard) hard_.remove(i); else hard_.insert(i);
        if (auto* li = list_->item(i)) li->setText(listText(i));
    }
    saveProgress();
    updateStatus();
}

void MainWindow::practiceSelection() {
    QList<int> rows;
    for (auto* li : list_->selectedItems()) rows << li->data(Qt::UserRole).toInt();
    if (rows.size() < 2) return;
    // the chunk runs from the first to the last selected line, as one continuous clip
    const auto [lo, hi] = std::minmax_element(rows.begin(), rows.end());
    const int first = *lo, last = *hi;
    if (mode_ != Mode::Practice) {
        mode_ = Mode::Practice;  // switch without setMode(), which would pick a single line
        freeBtn_->setChecked(false);
        practiceBtn_->setChecked(true);
        continue_ = false;
        loopBox_->setVisible(false);
        hardBtn_->setVisible(true);
    }
    showRange(first, last);
}

// ---------------------------------------------------------------- text-to-speech

QString MainWindow::currentEnglish() const {
    if (cur_ < 0 || cur_ >= int(items_.size())) return {};
    return speechText(mode_ == Mode::Practice ? rangeText(true) : q(items_[cur_].english));
}

QString MainWindow::speechText(const QString& english) {
    // one line of plain speech: drop dialogue dashes and music marks
    QStringList parts;
    for (QString line : english.split('\n')) {
        line.remove(QChar(0x266A));  // ♪
        line = line.trimmed();
        while (line.startsWith('-')) line = line.mid(1).trimmed();
        if (!line.isEmpty()) parts << line;
    }
    return parts.join(' ');
}

/*
void MainWindow::readEnglish() {
    const QString text = currentEnglish();
    if (text.isEmpty()) {
        statusBar()->showMessage("No English sentence here to read.", 4000);
        return;
    }
    speakText(text);
}*/
/*
void MainWindow::readEnglish() {
    QMessageBox::information(
        this,
        "Read Test",
        "The Read button is responding."
    );

    speakText("Hello. Welcome to EchoDrill. "
              "Let's practice English together.");
}
*/
void MainWindow::readEnglish() {
    const QString text = currentEnglish();

    if (text.isEmpty()) {
        QMessageBox::information(
            this,
            "Read",
            "No English sentence is available to read."
        );
        return;
    }

    speakText(text);
}

void MainWindow::speakText(const QString& text) {
    // pause the movie so the two voices don't overlap
    if (player_->playbackState() == QMediaPlayer::PlayingState) player_->pause();
    const double speed = speed_->currentData().toDouble();  // follow the speed setting
    statusBar()->showMessage("🔊 " + text, 6000);

    if (speakWithChatterbox(text, speed)) return;  // Chatterbox neural voice via local API

#ifdef ECHODRILL_HAVE_QTTTS
    if (!tts_ && !QTextToSpeech::availableEngines().isEmpty()) {
        tts_ = new QTextToSpeech(this);
        tts_->setLocale(QLocale(QLocale::English, QLocale::UnitedStates));
        tts_->setVolume(readLevel());
    }
    if (tts_ && tts_->state() != QTextToSpeech::Error) {
        tts_->stop();
        tts_->setRate(std::clamp(speed - 1.0, -1.0, 1.0));
        tts_->say(text);
        return;
    }
#endif

    // Fallback: command-line speech tools (sudo apt install espeak-ng)
    if (ttsProc_) {
        ttsProc_->disconnect(this);
        ttsProc_->kill();
        ttsProc_->deleteLater();
        ttsProc_ = nullptr;
    }
    QString prog;
    QStringList args;
    QByteArray input;  // text sent on stdin
#ifdef Q_OS_WIN
    // Windows' built-in voices through PowerShell (System.Speech); the text goes in on stdin,
    // so quotes in the sentence can't break the command.
    const int rate = int(std::clamp((speed - 1.0) * 10, -10.0, 10.0));
    const int vol = int(100 * readLevel());
    prog = "powershell";
    args << "-NoProfile" << "-NonInteractive" << "-Command"
         << QString("Add-Type -AssemblyName System.Speech; "
                    "$s = New-Object System.Speech.Synthesis.SpeechSynthesizer; "
                    "$s.Rate = %1; $s.Volume = %2; $s.Speak([Console]::In.ReadToEnd())").arg(rate).arg(vol);
    input = text.toUtf8();
#else
    if (const QString esp = QStandardPaths::findExecutable("espeak-ng"); !esp.isEmpty()) {
        prog = esp;
        args << "-v" << "en-us" << "-s" << QString::number(int(160 * speed))
             << "-a" << QString::number(int(100 * readLevel())) << text;   // amplitude, 100 = normal
    } else if (const QString spd = QStandardPaths::findExecutable("spd-say"); !spd.isEmpty()) {
        QProcess::execute(spd, {"-C"});  // cancel anything still speaking
        prog = spd;
        args << "-l" << "en" << "-r" << QString::number(int(std::clamp((speed - 1.0) * 100, -100.0, 100.0)))
             << "-i" << QString::number(int(readLevel() * 200 - 100))   // -100..100
             << text;
    } else {
        QMessageBox::information(this, "Read",
                                 "No speech engine found.\n\nInstall one with:\n  sudo apt install espeak-ng");
        return;
    }
#endif
    ttsProc_ = new QProcess(this);
    connect(ttsProc_, &QProcess::finished, this, [this] {
        if (ttsProc_) { ttsProc_->deleteLater(); ttsProc_ = nullptr; }
    });
    ttsProc_->start(prog, args);
    if (!input.isEmpty()) {
        ttsProc_->write(input);
        ttsProc_->closeWriteChannel();
    }
}

// Chatterbox TTS Server v2 exposes an OpenAI-compatible binary WAV endpoint.
void MainWindow::configureChatterbox() {
    QSettings settings;
    const QString oldUrl = settings.value("tts/chatterboxUrl", "http://127.0.0.1:8004").toString();
    bool ok = false;
    QString url = QInputDialog::getText(this, "Chatterbox settings", "Server URL:",
                                        QLineEdit::Normal, oldUrl, &ok);
    if (!ok) return;
    url = url.trimmed();
    while (url.endsWith('/')) url.chop(1);
    if (url.isEmpty()) url = "http://127.0.0.1:8004";
    if (!QUrl(url).isValid() || ( !url.startsWith("http://") && !url.startsWith("https://"))) {
        QMessageBox::warning(this, "Chatterbox settings", "Enter a valid http:// or https:// server URL.");
        return;
    }
    QString voice = QInputDialog::getText(this, "Chatterbox settings",
        "Voice filename (leave blank to use the server default):", QLineEdit::Normal,
        settings.value("tts/chatterboxVoice").toString(), &ok);
    if (!ok) return;
    settings.setValue("tts/chatterboxUrl", url);
    settings.setValue("tts/chatterboxVoice", voice.trimmed());
    statusBar()->showMessage("Chatterbox settings saved.", 5000);
}

bool MainWindow::speakWithChatterbox(const QString& text, double speed) {
    const QString baseUrl = QSettings().value("tts/chatterboxUrl", "http://127.0.0.1:8004").toString();
    if (baseUrl.trimmed().isEmpty()) return false;
    const QString voice = QSettings().value("tts/chatterboxVoice").toString().trimmed();

    QDir cache(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/tts-chatterbox");
    cache.mkpath(".");
    const QString keyInput = baseUrl + "|" + voice + "|" + text;
    const QString key = QString(QCryptographicHash::hash(keyInput.toUtf8(), QCryptographicHash::Sha1).toHex());
    const QString wav = cache.filePath(key + ".wav");
    if (QFileInfo(wav).size() > 1000) {
        playTtsFile(wav, speed);
        return true;
    }

    if (chatterboxReply_) {
        disconnect(chatterboxReply_, nullptr, this, nullptr);
        chatterboxReply_->abort();
        chatterboxReply_->deleteLater();
        chatterboxReply_ = nullptr;
    }
    if (!chatterboxNetwork_) chatterboxNetwork_ = new QNetworkAccessManager(this);

    QJsonObject body;
    body.insert("model", "chatterbox");
    body.insert("input", text);
    body.insert("response_format", "wav");
    if (!voice.isEmpty()) body.insert("voice", voice);

    QNetworkRequest request(QUrl(baseUrl + "/v1/audio/speech"));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("Accept", "audio/wav");
    request.setTransferTimeout(180000);
    chatterboxReply_ = chatterboxNetwork_->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    QNetworkReply* reply = chatterboxReply_;
    statusBar()->showMessage("🔊 Chatterbox is generating speech…", 30000);
    connect(reply, &QNetworkReply::finished, this, [this, reply, wav, speed] {
        if (chatterboxReply_ != reply) { reply->deleteLater(); return; }
        chatterboxReply_ = nullptr;
        const QByteArray audio = reply->readAll();
        const auto error = reply->error();
        const QString errorText = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toString()
            + " " + reply->errorString();
        reply->deleteLater();
        if (error != QNetworkReply::NoError || audio.size() < 1000 ||
            !audio.startsWith("RIFF")) {
            statusBar()->showMessage("Chatterbox request failed: " + errorText +
                ". Check that the server is running and its URL is correct.", 12000);
            return;
        }
        QFile out(wav);
        if (!out.open(QIODevice::WriteOnly) || out.write(audio) != audio.size()) {
            statusBar()->showMessage("Could not save Chatterbox audio cache.", 8000);
            return;
        }
        out.close();
        playTtsFile(wav, speed);
    });
    return true;
}

void MainWindow::playTtsFile(const QString& wav, double speed) {
    if (!ttsPlayer_) {
        ttsPlayer_ = new QMediaPlayer(this);
        ttsAudio_ = new QAudioOutput(this);
        ttsPlayer_->setAudioOutput(ttsAudio_);
        ttsAudio_->setVolume(readLinear());
        ttsAudio_->setMuted(muted_);
    }
    ttsPlayer_->stop();
    ttsPlayer_->setSource(QUrl::fromLocalFile(wav));
    ttsPlayer_->setPlaybackRate(speed);
    ttsPlayer_->play();
}

void MainWindow::setMode(Mode m) {
    mode_ = m;
    freeBtn_->setChecked(m == Mode::Free);
    practiceBtn_->setChecked(m == Mode::Practice);
    continue_ = false;
    // Free play shows EverPlayer-style loop buttons; Practice shows the ★ button
    loopBox_->setVisible(m == Mode::Free);
    hardBtn_->setVisible(m == Mode::Practice);
    if (m == Mode::Free) {
        revealBtn_->setText("Play / Pause (Space)");
        chunkEnd_ = -1;
        prompt_->setStyleSheet("font-size:24pt; color:#f2f2f2; padding:8px;");
        answer_->setStyleSheet("font-size:20pt; color:#ffd479; padding:4px;");
        loopA_ = loopB_ = -1;
        loopRepeat_ = false;
        revealed_ = false;
        updateFreeSubtitles(player_->position());
        if (!videoPath_.isEmpty()) player_->play();  // carry on like a normal player
    } else {
        // continue from the sentence nearest to where playback is now
        const qint64 pos = player_->position();
        int idx = cur_ < 0 ? 0 : cur_;
        for (int i = 0; i < int(items_.size()); ++i)
            if (items_[i].endMs >= pos) { idx = i; break; }
        showItem(idx);
    }
    updateCover();
    updateStatus();
}

// ---------------------------------------------------------------- A-B loop

void MainWindow::setLoopA() {
    loopA_ = player_->position();
    if (loopB_ <= loopA_) loopB_ = -1;
    loopRepeat_ = true;
    continue_ = false;
    statusBar()->showMessage("A: " + fmt(loopA_), 3000);
    updateStatus();
}

void MainWindow::setLoopB() {
    const qint64 pos = player_->position();
    if (loopA_ < 0) loopA_ = 0;
    if (pos <= loopA_) {
        statusBar()->showMessage("B must be after A", 3000);
        return;
    }
    loopB_ = pos;
    loopRepeat_ = true;
    continue_ = false;
    jump(loopA_);
    player_->play();
    updateStatus();
}

void MainWindow::clearLoop() {
    continue_ = false;
    if (mode_ == Mode::Practice && cur_ >= 0) {
        // back to the sentence's own clip range
        loopA_ = std::max<qint64>(0, items_[cur_].startMs - kPreRollMs);
        loopB_ = items_[lastLine()].endMs + kPostRollMs;
        loopRepeat_ = revealed_ && repeatClip_->isChecked();
    } else {
        loopA_ = loopB_ = -1;
        loopRepeat_ = false;
    }
    updateStatus();
}

void MainWindow::toggleContinue() {
    if (mode_ != Mode::Free) return;
    if (loopB_ < 0) {
        statusBar()->showMessage("No loop yet — use Set A [ and Set B ] first.", 4000);
        continue_ = false;
        updateStatus();
        return;
    }
    continue_ = !continue_;
    if (continue_) player_->play();  // keep going past B
    statusBar()->showMessage(continue_ ? "Continue: playing on past B (press L again to loop A-B)"
                                       : "Looping A-B again", 4000);
    updateStatus();
}

void MainWindow::updateLoopButtons() {
    if (!continueBtn_) return;
    const bool hasLoop = loopB_ >= 0;
    setABtn_->setText(loopA_ >= 0 && mode_ == Mode::Free ? "A " + fmt(loopA_) : QString("Set A ["));
    setBBtn_->setText(hasLoop && mode_ == Mode::Free ? "B " + fmt(loopB_) : QString("Set B ]"));
    clearBtn_->setEnabled(loopA_ >= 0 || hasLoop);
    continueBtn_->setEnabled(hasLoop);
    continueBtn_->setChecked(continue_);
}

// ---------------------------------------------------------------- volume

void MainWindow::applyVolume(int v) {
    v = std::clamp(v, 0, 100);
    // the slider is in perceived loudness; the audio output wants a linear factor
    const float lin = QAudio::convertVolume(v / 100.0f, QAudio::LogarithmicVolumeScale, QAudio::LinearVolumeScale);
    audio_->setVolume(lin);
    if (ttsAudio_) ttsAudio_->setVolume(readLinear());  // the Read voice follows the slider too
#ifdef ECHODRILL_HAVE_QTTTS
    if (tts_) tts_->setVolume(readLevel());
#endif
    if (muted_ && v > 0 && volume_->isSliderDown()) toggleMute();  // dragging the slider unmutes
    const bool silent = muted_ || v == 0;
    mute_->setIcon(style()->standardIcon(silent ? QStyle::SP_MediaVolumeMuted : QStyle::SP_MediaVolume));
    if (isVisible()) statusBar()->showMessage(QString("Volume %1%").arg(v), 1500);
}

void MainWindow::toggleMute() {
    muted_ = !muted_;
    audio_->setMuted(muted_);
    if (ttsAudio_) ttsAudio_->setMuted(muted_);
    const bool silent = muted_ || volume_->value() == 0;
    mute_->setIcon(style()->standardIcon(silent ? QStyle::SP_MediaVolumeMuted : QStyle::SP_MediaVolume));
    statusBar()->showMessage(muted_ ? "Muted" : QString("Volume %1%").arg(volume_->value()), 1500);
}

void MainWindow::jump(qint64 pos) {
    player_->setPosition(pos);
    seekClock_.restart();
}

void MainWindow::onTick() {
    if (clipStopMs_ >= 0 && !(seekClock_.isValid() && seekClock_.elapsed() < 250) &&
        player_->position() >= clipStopMs_) {  // a Mic clip has played to its end
        clipStopMs_ = -1;
        player_->pause();
        return;
    }
    if (loopB_ < 0) return;
    if (mode_ == Mode::Free && continue_) return;  // Continue: play on past B
    if (seekClock_.isValid() && seekClock_.elapsed() < 250) return;
    const qint64 pos = player_->position();
    if (pos >= loopB_) {
        if (loopRepeat_) jump(loopA_);
        else player_->pause();
    }
}

void MainWindow::updateFreeSubtitles(qint64 pos) {
    auto it = std::upper_bound(items_.begin(), items_.end(), pos,
                               [](qint64 p, const sub::Item& x) { return p < x.startMs; });
    if (it != items_.begin()) {
        --it;
        if (pos < it->endMs) {
            cur_ = int(it - items_.begin());  // so H marks the line on screen
            prompt_->setText(hideKorean_ ? QString() : q(it->korean));
            // the sentence list on the right follows the video
            if (list_->currentRow() != cur_ && cur_ < list_->count()) {
                list_->setCurrentRow(cur_);
                list_->scrollToItem(list_->currentItem(), QAbstractItemView::PositionAtCenter);
            }
            setAnswer(showEnglish_->isChecked() ? q(it->english) : QString());
            return;
        }
    }
    prompt_->clear();
    answer_->clear();
}

void MainWindow::toggleKorean() {
    hideKorean_ = !hideKorean_;
    QSettings().setValue("options/hideKorean", hideKorean_);
    updateFreeSubtitles(player_->position());
    statusBar()->showMessage(hideKorean_ ? "Korean subtitle hidden — double-click the left pane to show it again"
                                         : "Korean subtitle shown", 4000);
}

// ---------------------------------------------------------------- status / persistence

void MainWindow::updateCover() {
    const bool cover = mode_ == Mode::Practice && hideVideo_->isChecked() && !revealed_ && !items_.empty();
    videoStack_->setCurrentWidget(cover ? static_cast<QWidget*>(cover_) : video_);
}

void MainWindow::updateStatus() {
    updateLoopButtons();
    auto* info = statusBar()->findChild<QLabel*>("statusInfo");
    if (!info) return;
    QStringList parts;
    parts << (mode_ == Mode::Practice ? "Practice" : "Free play");
    if (!items_.empty() && cur_ >= 0) {
        if (mode_ == Mode::Practice && chunkEnd_ > cur_)
            parts << QString("Lines %1–%2 / %3 (chunk)").arg(cur_ + 1).arg(chunkEnd_ + 1).arg(items_.size());
        else
            parts << QString("Line %1 / %2").arg(cur_ + 1).arg(items_.size());
    }
    parts << QString("★ %1").arg(hard_.size());
    if (loopB_ >= 0 && (mode_ == Mode::Free || loopRepeat_))
        parts << QString("Loop %1 – %2%3").arg(fmt(loopA_), fmt(loopB_),
                                              QString(continue_ ? " (continuing)" : ""));
    else if (mode_ == Mode::Free && loopA_ >= 0)
        parts << "A " + fmt(loopA_);
    if (!videoPath_.isEmpty())
        parts << "EN: " + (englishSrc_.isEmpty() ? "none" : englishSrc_) + "   KO: " +
                     (koreanSrc_.isEmpty() ? "none" : koreanSrc_);
    info->setText(parts.join("   ·   "));
}

QString MainWindow::progressKey() const {
    return "progress/" +
           QString(QCryptographicHash::hash(videoPath_.toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
}

void MainWindow::saveProgress() {
    if (videoPath_.isEmpty() || items_.empty()) return;
    QSettings s;
    s.setValue(progressKey() + "/file", videoPath_);
    s.setValue(progressKey() + "/index", cur_);
    QStringList h;
    for (int i : hard_) h << QString::number(i);
    std::sort(h.begin(), h.end(), [](const QString& a, const QString& b) { return a.toInt() < b.toInt(); });
    s.setValue(progressKey() + "/hard", h);
}

void MainWindow::loadProgress() {
    if (videoPath_.isEmpty()) return;
    QSettings s;
    cur_ = s.value(progressKey() + "/index", 0).toInt();
    hard_.clear();
    for (const QString& v : s.value(progressKey() + "/hard").toStringList()) {
        int i = v.toInt();
        if (i >= 0 && i < int(items_.size())) hard_.insert(i);
    }
    if (cur_ < 0 || cur_ >= int(items_.size())) cur_ = 0;
}

void MainWindow::closeEvent(QCloseEvent* e) {
    saveProgress();
    QSettings s;
    s.setValue("window/geometry", saveGeometry());
    s.setValue("options/hideVideo", hideVideo_->isChecked());
    s.setValue("options/showEnglish", showEnglish_->isChecked());
    s.setValue("options/repeatClip", repeatClip_->isChecked());
    s.setValue("options/speedIndex", speed_->currentIndex());
    s.setValue("options/volume", volume_->value());
    s.setValue("options/voiceVolume", voiceVolume_);
    s.setValue("lastVideo", videoPath_);
    e->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* e) {
    QString video;
    QStringList subs;
    for (const QUrl& u : e->mimeData()->urls()) {
        const QString p = u.toLocalFile();
        if (kSubtitleSuffixes.contains(QFileInfo(p).suffix().toLower())) subs << p;
        else if (video.isEmpty()) video = p;
    }
    if (!video.isEmpty()) openVideo(video);
    if (!subs.isEmpty()) {
        for (const QString& p : subs) {
            // a dropped subtitle replaces the language it contains
            QFile f(p);
            if (!f.open(QIODevice::ReadOnly)) continue;
            QByteArray b = f.readAll();
            auto tracks = sub::parse(std::string(b.constData(), size_t(b.size())), QFileInfo(p).fileName().toStdString());
            for (const auto& t : tracks)
                if (t.lang != sub::Lang::Unknown) loadSubtitleFile(p, t.lang);
        }
        rebuildItems();
    }
}

QString MainWindow::fmt(qint64 ms) {
    if (ms < 0) ms = 0;
    const qint64 s = ms / 1000;
    return QString("%1:%2.%3").arg(s / 60).arg(s % 60, 2, 10, QChar('0')).arg((ms % 1000) / 100);
}

// ---------------------------------------------------------------- dictionary

static QString fromStd(const std::string& s) { return QString::fromUtf8(s.data(), int(s.size())); }

// The English line as rich text where every word is a link "w:<word>".
QString MainWindow::linkify(const QString& english) const {
    static const QRegularExpression word("[A-Za-z]+(?:['’][A-Za-z]+)*");
    auto plain = [](const QString& t) { return t.toHtmlEscaped().replace('\n', "<br>"); };
    QString out;
    int last = 0;
    for (auto it = word.globalMatch(english); it.hasNext();) {
        const auto m = it.next();
        out += plain(english.mid(last, m.capturedStart() - last));
        const QString w = m.captured();
        out += "<a href=\"w:" + QString::fromUtf8(QUrl::toPercentEncoding(w)) +
               "\" style=\"color:#ffd479; text-decoration:none;\">" + w.toHtmlEscaped() + "</a>";
        last = m.capturedEnd();
    }
    return out + plain(english.mid(last));
}

void MainWindow::setAnswer(const QString& english) {
    answer_->setText(english.isEmpty() ? QString() : linkify(english));
}

// The dictionary file made by tools/build_dict.py, opened the first time a word is clicked.
bool MainWindow::ensureDictionary() {
    if (dict_.isOpen()) return true;
    const QString name = "dict/echodrill-dict.tsv";
    QStringList paths = {QSettings().value("dict/path").toString(),
                         QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/" + name,
                         QCoreApplication::applicationDirPath() + "/" + name,
                         QCoreApplication::applicationDirPath() + "/../" + name};
    for (const QString& p : paths) {
        if (p.isEmpty() || !QFileInfo::exists(p)) continue;
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        const bool ok = dict_.open(QFile::encodeName(p).toStdString());
        QGuiApplication::restoreOverrideCursor();
        if (ok) {
            statusBar()->showMessage(QString("Dictionary: %1 words").arg(dict_.size()), 4000);
            return true;
        }
    }
    return false;
}

void MainWindow::showDictionaryInfo() {
    const QString where = QDir::toNativeSeparators(
        QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/dict/echodrill-dict.tsv");
    if (ensureDictionary()) {
        QMessageBox::information(this, "Dictionary",
            QString("Loaded %1 words from\n%2\n\nEnglish definitions: Open English WordNet (CC BY 4.0)\n"
                    "Korean meanings: English Wiktionary via kaikki.org (CC BY-SA)")
                .arg(dict_.size()).arg(QDir::toNativeSeparators(fromStd(dict_.path()))));
        return;
    }
    QMessageBox::information(this, "Dictionary",
        "No dictionary installed yet.\n\nBuild it once (needs internet; the Korean data is a 2.9 GB "
        "download that is processed as it arrives):\n\n"
        "    python3 tools/build_dict.py\n\n"
        "For English definitions only (11 MB download):\n\n"
        "    python3 tools/build_dict.py --no-korean\n\n"
        "The dictionary is saved to:\n" + where);
}

void MainWindow::showWordPopup(const QString& word) {
    const bool wasPlaying = player_->playbackState() == QMediaPlayer::PlayingState;
    if (wasPlaying) player_->pause();

    auto* pop = new QFrame(this, Qt::Popup);
    pop->setAttribute(Qt::WA_DeleteOnClose);
    pop->setObjectName("wordPopup");
    pop->setStyleSheet("#wordPopup { background:#262626; border:1px solid #5a5a5a; border-radius:6px; }"
                       "QLabel { color:#e8e8e8; }"
                       "QPushButton { padding:4px 10px; }");
    auto* lay = new QVBoxLayout(pop);
    lay->setContentsMargins(14, 10, 14, 10);
    lay->setSpacing(6);

    auto addLabel = [&](const QString& html) {
        auto* l = new QLabel(html);
        l->setTextFormat(Qt::RichText);
        l->setWordWrap(true);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        l->setMaximumWidth(460);
        lay->addWidget(l);
        return l;
    };

    Dictionary::Entry entry;
    const bool haveDict = ensureDictionary();
    if (haveDict) entry = dict_.lookup(word.toStdString());

    QString lemma = word;               // word to speak / save: the dictionary form
    QString shortMeaning;               // first meaning, for the word list
    if (!haveDict) {
        addLabel("<span style='font-size:15pt; color:#ffd479;'><b>" + word.toHtmlEscaped() + "</b></span>");
        addLabel("<span style='color:#aaa;'>No dictionary installed yet.<br>See <b>Words → Dictionary…</b> "
                 "for how to build it.</span>");
    } else if (!entry.found) {
        addLabel("<span style='font-size:15pt; color:#ffd479;'><b>" + word.toHtmlEscaped() + "</b></span>");
        addLabel("<span style='color:#aaa;'>Not in the dictionary.</span>");
    } else {
        lemma = fromStd(entry.meanings.front().word);
        for (std::size_t i = 0; i < entry.meanings.size(); ++i) {
            const auto& m = entry.meanings[i];
            QString head = "<span style='font-size:15pt; color:#ffd479;'><b>" + fromStd(m.word).toHtmlEscaped() +
                           "</b></span>";
            if (i == 0 && fromStd(m.word) != word.toLower())
                head += "  <span style='color:#999;'>(" + word.toHtmlEscaped() + ")</span>";
            if (i > 0) head = "<span style='color:#999;'>a form of</span>  " + head;
            addLabel(head);
            if (!m.korean.empty()) {
                QStringList ko;
                for (const auto& k : m.korean) ko << fromStd(k).toHtmlEscaped();
                addLabel("<span style='color:#9fe1cb; font-size:12pt;'>" + ko.join("<br>") + "</span>");
                if (shortMeaning.isEmpty()) shortMeaning = fromStd(m.korean.front());
            }
            if (!m.english.empty()) {
                QString en;
                int n = 0;
                for (const auto& d : m.english) {
                    if (++n > 6) break;
                    const QString t = fromStd(d);
                    const int sp = t.indexOf(' ');     // "n. definition" -> italic part of speech
                    en += QString("%1. <i style='color:#999;'>%2</i> %3<br>")
                              .arg(n).arg(t.left(sp).toHtmlEscaped(), t.mid(sp + 1).toHtmlEscaped());
                }
                addLabel("<span style='font-size:10.5pt;'>" + en + "</span>");
                if (shortMeaning.isEmpty()) shortMeaning = fromStd(m.english.front());
            }
        }
    }

    auto* row = new QHBoxLayout;
    auto* speak = new QPushButton("🔊 Speak");
    auto* save = new QPushButton("★ Save");
    auto* naver = new QPushButton("Naver ↗");
    speak->setToolTip("Hear the word");
    save->setToolTip("Add to your word list (Words → Word list…)");
    naver->setToolTip("Open the Naver English dictionary in your browser");
    for (auto* b : {speak, save, naver}) {
        b->setFocusPolicy(Qt::NoFocus);
        row->addWidget(b);
    }
    row->addStretch();
    lay->addLayout(row);

    connect(speak, &QPushButton::clicked, this, [this, lemma] { speakText(lemma); });
    connect(save, &QPushButton::clicked, this, [this, save, lemma, shortMeaning] {
        saveWord(lemma, shortMeaning);
        save->setText("★ Saved");
        save->setEnabled(false);
    });
    connect(naver, &QPushButton::clicked, this, [word] {
        QDesktopServices::openUrl(QUrl("https://en.dict.naver.com/#/search?query=" +
                                       QString::fromUtf8(QUrl::toPercentEncoding(word))));
    });
    // carry on playing when the pop-up closes (click outside or Esc)
    connect(pop, &QObject::destroyed, player_, [player = player_, wasPlaying] {
        if (wasPlaying) player->play();
    });

    // place it just above the mouse, kept on screen
    pop->adjustSize();
    const QPoint mouse = QCursor::pos();
    QRect screen = QGuiApplication::primaryScreen()->availableGeometry();
    if (QScreen* s = QGuiApplication::screenAt(mouse)) screen = s->availableGeometry();
    QPoint p(mouse.x() - pop->width() / 2, mouse.y() - pop->height() - 14);
    if (p.y() < screen.top()) p.setY(mouse.y() + 20);
    p.setX(std::clamp(p.x(), screen.left() + 4, std::max(screen.left() + 4, screen.right() - pop->width() - 4)));
    p.setY(std::clamp(p.y(), screen.top() + 4, std::max(screen.top() + 4, screen.bottom() - pop->height() - 4)));
    pop->move(p);
    pop->show();
}

// ---------------------------------------------------------------- word list

QString MainWindow::wordListPath() const {
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/wordlist.tsv";
}

// word \t meaning \t sentence \t video \t date
void MainWindow::saveWord(const QString& word, const QString& meaning) {
    QDir().mkpath(QFileInfo(wordListPath()).path());
    QFile f(wordListPath());
    if (!f.open(QIODevice::Append | QIODevice::Text)) {
        statusBar()->showMessage("Cannot write " + wordListPath(), 6000);
        return;
    }
    auto clean = [](QString t) { return t.replace('\t', ' ').replace('\n', ' ').trimmed(); };
    QTextStream out(&f);
    out.setEncoding(QStringConverter::Utf8);
    out << clean(word) << '\t' << clean(meaning) << '\t' << clean(currentEnglish()) << '\t'
        << QFileInfo(videoPath_).fileName() << '\t' << QDate::currentDate().toString(Qt::ISODate) << '\n';
    statusBar()->showMessage("★ Saved \"" + word + "\" to your word list", 4000);
}

void MainWindow::showWordList() {
    QList<QStringList> rows;
    QFile f(wordListPath());
    if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream in(&f);
        in.setEncoding(QStringConverter::Utf8);
        while (!in.atEnd()) {
            QStringList cols = in.readLine().split('\t');
            if (cols.size() < 2 || cols[0].isEmpty()) continue;
            while (cols.size() < 5) cols << QString();
            rows << cols;
        }
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QString("Word list (%1)").arg(rows.size()));
    dlg.resize(900, 520);
    auto* lay = new QVBoxLayout(&dlg);
    auto* table = new QTableWidget(int(rows.size()), 4);
    table->setHorizontalHeaderLabels({"Word", "Meaning", "Sentence", "Video"});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    table->verticalHeader()->setVisible(false);
    for (int r = 0; r < int(rows.size()); ++r)
        for (int c = 0; c < 4; ++c) table->setItem(r, c, new QTableWidgetItem(rows[r][c]));
    table->resizeColumnsToContents();
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    lay->addWidget(new QLabel("Double-click a word to hear it. Saved in " +
                              QDir::toNativeSeparators(wordListPath())));
    lay->addWidget(table);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto* remove = buttons->addButton("Remove selected", QDialogButtonBox::ActionRole);
    lay->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    connect(table, &QTableWidget::cellDoubleClicked, this, [this, table](int r, int) {
        speakText(table->item(r, 0)->text());
    });
    connect(remove, &QPushButton::clicked, &dlg, [&] {
        QList<int> sel;
        for (const auto& idx : table->selectionModel()->selectedRows()) sel << idx.row();
        std::sort(sel.begin(), sel.end(), std::greater<int>());
        for (int r : sel) {
            table->removeRow(r);
            rows.removeAt(r);
        }
        QFile out(wordListPath());
        if (out.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
            QTextStream ts(&out);
            ts.setEncoding(QStringConverter::Utf8);
            for (const auto& cols : rows) ts << cols.join('\t') << '\n';
        }
        dlg.setWindowTitle(QString("Word list (%1)").arg(rows.size()));
    });
    dlg.exec();
}

// ---------------------------------------------------------------- Read voice volume

// main volume x Read volume, 0..1 (speech engines that take a plain level)
double MainWindow::readLevel() const {
    if (muted_) return 0.0;
    return (volume_->value() / 100.0) * (voiceVolume_ / 100.0);
}

// the same for QAudioOutput, which wants a linear factor (both sliders are perceived loudness)
float MainWindow::readLinear() const {
    auto lin = [](float v) {
        return QAudio::convertVolume(v, QAudio::LogarithmicVolumeScale, QAudio::LinearVolumeScale);
    };
    return lin(volume_->value() / 100.0f) * lin(voiceVolume_ / 100.0f);
}

// ---------------------------------------------------------------- Mic

void MainWindow::openMic() {
    if (!mic_) {
        MicDialog::Hooks h;
        h.lineCount = [this] { return int(items_.size()); };
        auto range = [this](int first, int last, bool english) {
            QStringList lines;
            for (int i = std::max(0, first); i <= last && i < int(items_.size()); ++i) {
                const QString t = q(english ? items_[i].english : items_[i].korean).trimmed();
                if (!t.isEmpty()) lines << t;
            }
            return lines.join('\n');
        };
        h.english = [range](int first, int last) { return speechText(range(first, last, true)); };
        h.korean = [range](int first, int last) { return range(first, last, false); };
        h.goTo = [this](int first, int last) {
            if (mode_ == Mode::Practice) {
                showRange(first, last);
            } else {
                player_->pause();
                clipStopMs_ = -1;
                cur_ = first;
                if (first < list_->count()) {
                    list_->setCurrentRow(first);
                    list_->scrollToItem(list_->currentItem(), QAbstractItemView::PositionAtCenter);
                }
            }
        };
        h.playClip = [this](int first, int last) { playClip(first, last); };
        h.speak = [this](const QString& text) { speakText(text); };
        h.pauseVideo = [this] {
            clipStopMs_ = -1;
            if (player_->playbackState() == QMediaPlayer::PlayingState) player_->pause();
        };
        mic_ = new MicDialog(h, this);
    }
    // start on the sentence on screen (a chunk in Practice)
    int first = cur_ < 0 ? 0 : cur_;
    int last = mode_ == Mode::Practice ? lastLine() : first;
    if (items_.empty()) first = last = -1;
    mic_->setLine(first, last);
    if (mode_ == Mode::Free && player_->playbackState() == QMediaPlayer::PlayingState) player_->pause();
    mic_->show();
    mic_->raise();
    mic_->activateWindow();
}

void MainWindow::playClip(int first, int last) {
    if (items_.empty() || first < 0 || first >= int(items_.size())) return;
    last = std::clamp(last, first, int(items_.size()) - 1);
    if (mode_ == Mode::Practice) {
        if (first != cur_ || last != lastLine()) showRange(first, last);
        reveal();  // plays the clip once (or loops, with "Repeat the clip" on)
        return;
    }
    player_->pause();
    clipStopMs_ = items_[last].endMs + kPostRollMs;
    jump(std::max<qint64>(0, items_[first].startMs - kPreRollMs));
    player_->play();
}
