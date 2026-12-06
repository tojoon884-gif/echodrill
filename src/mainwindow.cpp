#include "mainwindow.h"

#include <QAction>
#include <QAudio>
#include <QApplication>
#include <QAudioOutput>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QSlider>
#include <QProcess>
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
#include <QVideoWidget>
#include <algorithm>

#ifdef ECHODRILL_HAVE_QTTTS
#include <QTextToSpeech>
#endif

namespace {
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
    answer_->setTextFormat(Qt::PlainText);
    answer_->setAlignment(Qt::AlignCenter);
    answer_->setTextInteractionFlags(Qt::TextSelectableByMouse);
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
    btnRow->addStretch();
    btnRow->addWidget(freeBtn_);
    btnRow->addWidget(practiceBtn_);

    seek_ = new QSlider(Qt::Horizontal);
    seek_->setFocusPolicy(Qt::NoFocus);
    connect(seek_, &QSlider::sliderMoved, this, [this](int v) { player_->setPosition(v); });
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
        else if (revealed_ && cur_ >= 0) answer_->setText(on ? rangeText(true) : QString());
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

    auto* voice = menuBar()->addMenu("&Voice");
    act(voice, "Choose &Piper voice…", [this] { choosePiperVoice(); });
    act(voice, "&Which voice is used?", [this] {
        const QString exe = piperExe(), model = piperModel();
        QString msg;
        if (!exe.isEmpty() && !model.isEmpty())
            msg = "Piper (human-like)\n\nProgram: " + exe + "\nVoice: " + model;
        else
            msg = QString("Computer voice (system speech).\n\nFor a human-like voice install Piper:\n"
#ifdef Q_OS_WIN
                          "  unzip Piper for Windows into a folder named piper next to echodrill.exe\n"
                          "  (or: pipx install piper-tts)\nand put a voice (.onnx + .onnx.json) in\n  ") +
                  QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + "/piper-voices") +
#else
                          "  pipx install piper-tts\nand put a voice (.onnx + .onnx.json) in\n  ") +
                  QDir::homePath() + "/.local/share/piper/voices" +
#endif
                  "\n\nPiper program: " + (exe.isEmpty() ? "not found" : QDir::toNativeSeparators(exe)) +
                  "\nVoice file: " + (model.isEmpty() ? "not found" : QDir::toNativeSeparators(model));
        QMessageBox::information(this, "Read voice", msg);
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
    const QString f = QFileDialog::getOpenFileName(this, "Open video", start,
                                                   "Videos (" + kVideoFilter.join(' ') + ");;All files (*)");
    if (!f.isEmpty()) openVideo(f);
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
}

void MainWindow::reveal() {
    if (mode_ != Mode::Practice || cur_ < 0) return;
    revealed_ = true;
    answer_->setText(showEnglish_->isChecked() ? rangeText(true) : QString());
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
    // one line of plain speech: drop dialogue dashes and music marks
    QStringList parts;
    const QString english = mode_ == Mode::Practice ? rangeText(true) : q(items_[cur_].english);
    for (QString line : english.split('\n')) {
        line.remove(QChar(0x266A));  // ♪
        line = line.trimmed();
        while (line.startsWith('-')) line = line.mid(1).trimmed();
        if (!line.isEmpty()) parts << line;
    }
    return parts.join(' ');
}

void MainWindow::readEnglish() {
    const QString text = currentEnglish();
    if (text.isEmpty()) {
        statusBar()->showMessage("No English sentence here to read.", 4000);
        return;
    }
    // pause the movie so the two voices don't overlap
    if (player_->playbackState() == QMediaPlayer::PlayingState) player_->pause();
    const double speed = speed_->currentData().toDouble();  // follow the speed setting
    statusBar()->showMessage("🔊 " + text, 6000);

    if (speakWithPiper(text, speed)) return;  // human-like voice if Piper is installed

#ifdef ECHODRILL_HAVE_QTTTS
    if (!tts_ && !QTextToSpeech::availableEngines().isEmpty()) {
        tts_ = new QTextToSpeech(this);
        tts_->setLocale(QLocale(QLocale::English, QLocale::UnitedStates));
        tts_->setVolume(volume_->value() / 100.0);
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
    const int vol = muted_ ? 0 : volume_->value();
    prog = "powershell";
    args << "-NoProfile" << "-NonInteractive" << "-Command"
         << QString("Add-Type -AssemblyName System.Speech; "
                    "$s = New-Object System.Speech.Synthesis.SpeechSynthesizer; "
                    "$s.Rate = %1; $s.Volume = %2; $s.Speak([Console]::In.ReadToEnd())").arg(rate).arg(vol);
    input = text.toUtf8();
#else
    if (const QString esp = QStandardPaths::findExecutable("espeak-ng"); !esp.isEmpty()) {
        prog = esp;
        args << "-v" << "en-us" << "-s" << QString::number(int(160 * speed)) << text;
    } else if (const QString spd = QStandardPaths::findExecutable("spd-say"); !spd.isEmpty()) {
        QProcess::execute(spd, {"-C"});  // cancel anything still speaking
        prog = spd;
        args << "-l" << "en" << "-r" << QString::number(int(std::clamp((speed - 1.0) * 100, -100.0, 100.0)))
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

// Piper: https://github.com/OHF-Voice/piper1-gpl  (pipx install piper-tts)
// Another program called "piper" (a gaming-mouse settings app) is often installed
// system-wide, so each candidate is checked to be the Piper voice program.
static bool isPiperTts(const QString& exe) {
    static QHash<QString, bool> known;  // check each path only once
    if (auto it = known.constFind(exe); it != known.constEnd()) return *it;
    QProcess p;
    p.start(exe, {"--help"});
    bool ok = p.waitForFinished(8000);
    const QString help = QString::fromLocal8Bit(p.readAllStandardOutput() + p.readAllStandardError());
    ok = ok && help.contains("model", Qt::CaseInsensitive) &&
         (help.contains("output", Qt::CaseInsensitive) || help.contains("wav", Qt::CaseInsensitive));
    if (p.state() != QProcess::NotRunning) { p.kill(); p.waitForFinished(1000); }
    known.insert(exe, ok);
    return ok;
}

QString MainWindow::piperExe() const {
    const QString home = QDir::homePath();
    const QString app = QCoreApplication::applicationDirPath();
#ifdef Q_OS_WIN
    const QString exe = "piper.exe";
    QStringList candidates = {QSettings().value("tts/piperExe").toString(),
                              app + "/piper/piper.exe",  // Piper for Windows unzipped next to EchoDrill
                              app + "/piper.exe",
                              home + "/.local/bin/piper.exe",  // pipx install piper-tts
                              home + "/pipx/venvs/piper-tts/Scripts/piper.exe"};
#else
    const QString exe = "piper";
    QStringList candidates = {QSettings().value("tts/piperExe").toString(),
                              app + "/piper/piper",
                              home + "/.local/bin/piper",
                              home + "/.local/share/pipx/venvs/piper-tts/bin/piper",
                              home + "/.local/pipx/venvs/piper-tts/bin/piper"};
#endif
    // then every piper on the PATH, in order
    for (const QString& dir : qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts))
        candidates << dir + "/" + exe;
    for (const QString& c : candidates) {
        if (c.isEmpty() || !QFileInfo(c).isFile() || !QFileInfo(c).isExecutable()) continue;
        if (isPiperTts(c)) return QFileInfo(c).absoluteFilePath();
    }
    return {};
}

QString MainWindow::piperModel() const {
    const QString saved = QSettings().value("tts/piperModel").toString();
    if (!saved.isEmpty() && QFileInfo::exists(saved)) return saved;
    const QString home = QDir::homePath();
    const QString app = QCoreApplication::applicationDirPath();
    for (const QString& d : {app + "/piper-voices", app + "/piper/voices",
                             home + "/.local/share/piper/voices", home + "/.local/share/piper",
                             home + "/piper-voices", home + "/project/english_practice/piper-voices"}) {
        const QFileInfoList models = QDir(d).entryInfoList({"en_*.onnx"}, QDir::Files, QDir::Name);
        if (!models.isEmpty()) return models.first().absoluteFilePath();
    }
    return {};
}

void MainWindow::choosePiperVoice() {
    QString start = piperModel();
    if (start.isEmpty()) {
        start = QCoreApplication::applicationDirPath() + "/piper-voices";
        if (!QFileInfo::exists(start)) start = QDir::homePath() + "/.local/share/piper/voices";
    }
    const QString f = QFileDialog::getOpenFileName(this, "Choose a Piper voice", start, "Piper voices (*.onnx)");
    if (f.isEmpty()) return;
    QSettings().setValue("tts/piperModel", f);
    statusBar()->showMessage("Voice: " + QFileInfo(f).completeBaseName(), 6000);
}

// Returns false if Piper isn't available, so the caller can fall back to another voice.
bool MainWindow::speakWithPiper(const QString& text, double speed) {
    const QString exe = piperExe();
    const QString model = piperModel();
    if (exe.isEmpty() || model.isEmpty()) return false;

    // Each sentence is synthesized once and cached, so repeats are instant.
    QDir cache(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/tts");
    cache.mkpath(".");
    const QString key = QString(QCryptographicHash::hash((QFileInfo(model).fileName() + "|" + text).toUtf8(),
                                                         QCryptographicHash::Sha1).toHex());
    const QString wav = cache.filePath(key + ".wav");
    if (QFileInfo(wav).size() > 1000) {
        playTtsFile(wav, speed);
        return true;
    }

    if (piperProc_) {
        piperProc_->disconnect(this);
        piperProc_->kill();
        piperProc_->deleteLater();
        piperProc_ = nullptr;
    }
    statusBar()->showMessage("🔊 Preparing voice… " + text, 15000);
    const QString part = cache.filePath(key + ".part.wav");
    piperProc_ = new QProcess(this);
    connect(piperProc_, &QProcess::finished, this, [this, wav, part, speed](int code, QProcess::ExitStatus st) {
        const QString err = QString::fromLocal8Bit(piperProc_->readAllStandardError()).trimmed();
        piperProc_->deleteLater();
        piperProc_ = nullptr;
        if (st == QProcess::NormalExit && code == 0 && QFileInfo(part).size() > 1000) {
            QFile::remove(wav);
            QFile::rename(part, wav);
            playTtsFile(wav, speed);
        } else {
            QFile::remove(part);
            statusBar()->showMessage("Piper failed: " + err.right(300), 10000);
        }
    });
    connect(piperProc_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart || !piperProc_) return;
        piperProc_->deleteLater();
        piperProc_ = nullptr;
        statusBar()->showMessage("Could not start Piper.", 8000);
    });
    piperProc_->start(exe, {"-m", model, "-f", part});  // short flags work in all Piper versions
    piperProc_->write(text.toUtf8() + "\n");  // Piper reads the text from stdin
    piperProc_->closeWriteChannel();
    return true;
}

void MainWindow::playTtsFile(const QString& wav, double speed) {
    if (!ttsPlayer_) {
        ttsPlayer_ = new QMediaPlayer(this);
        ttsAudio_ = new QAudioOutput(this);
        ttsPlayer_->setAudioOutput(ttsAudio_);
        ttsAudio_->setVolume(audio_->volume());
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
    if (ttsAudio_) ttsAudio_->setVolume(lin);  // the Read voice follows the slider too
#ifdef ECHODRILL_HAVE_QTTTS
    if (tts_) tts_->setVolume(v / 100.0);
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
            prompt_->setText(q(it->korean));
            answer_->setText(showEnglish_->isChecked() ? q(it->english) : QString());
            return;
        }
    }
    prompt_->clear();
    answer_->clear();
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
