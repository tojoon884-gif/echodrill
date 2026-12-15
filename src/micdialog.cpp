#include "micdialog.h"

#include <QAudioOutput>
#include <QAudioSource>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMediaDevices>
#include <QMediaPlayer>
#include <QMessageBox>
#include <QProcess>
#include <QProcessEnvironment>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace {

constexpr int kWhisperRate = 16000;      // whisper wants 16 kHz mono
constexpr qint64 kNoVoiceHintMs = 8000;   // nothing heard this long: say so (but keep recording)
constexpr qint64 kMaxRecordMs = 60000;    // a safety limit

// Colors for a light background (the Mic window is light so every control, checkboxes included, reads well).
const char* const kGood = "#1e8e3e";
const char* const kClose = "#c26a00";
const char* const kWrong = "#d93025";
const char* const kMissed = "#9aa0a6";
const char* const kText = "#202124";
const char* const kSubtle = "#5f6368";

QString esc(const QString& s) { return s.toHtmlEscaped(); }
QString esc(const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); }
QString q(const std::string& s) { return QString::fromStdString(s); }

QString exeName(const QString& base) {
#ifdef Q_OS_WIN
    return base + ".exe";
#else
    return base;
#endif
}

bool isExe(const QString& path) {
    const QFileInfo fi(path);
    return !path.isEmpty() && fi.isFile() && fi.isExecutable();
}

// whisper.cpp folders worth looking in: next to EchoDrill, in the folders above it (EchoDrill and whisper.cpp
// side by side in one project folder), and in the home folder.
QStringList whisperRoots() {
    QStringList roots;
    const QString app = QCoreApplication::applicationDirPath();
    roots << app + "/whisper" << app + "/whisper.cpp";
    QDir up(app);
    for (int i = 0; i < 5 && up.cdUp(); ++i) roots << up.filePath("whisper.cpp");
    const QString home = QDir::homePath();
    roots << home + "/whisper.cpp" << home + "/project/english_practice/whisper.cpp"
          << home + "/.local/share/whisper.cpp";
    return roots;
}

float sampleAt(const char* p, QAudioFormat::SampleFormat f) {
    switch (f) {
    case QAudioFormat::UInt8: return (float(*reinterpret_cast<const quint8*>(p)) - 128.f) / 128.f;
    case QAudioFormat::Int16: {
        qint16 v;
        std::memcpy(&v, p, 2);
        return float(v) / 32768.f;
    }
    case QAudioFormat::Int32: {
        qint32 v;
        std::memcpy(&v, p, 4);
        return float(double(v) / 2147483648.0);
    }
    case QAudioFormat::Float: {
        float v;
        std::memcpy(&v, p, 4);
        return v;
    }
    default: return 0.f;
    }
}

// Raw PCM in `format` -> mono floats.
std::vector<float> toMono(const QByteArray& pcm, const QAudioFormat& format) {
    std::vector<float> out;
    const int ch = std::max(1, format.channelCount());
    const int bytes = format.bytesPerSample();
    if (bytes <= 0) return out;
    const qsizetype frames = pcm.size() / (bytes * ch);
    out.reserve(size_t(frames));
    const char* d = pcm.constData();
    for (qsizetype i = 0; i < frames; ++i) {
        float sum = 0.f;
        for (int c = 0; c < ch; ++c) sum += sampleAt(d + (i * ch + c) * bytes, format.sampleFormat());
        out.push_back(sum / float(ch));
    }
    return out;
}

void putLE(QByteArray& b, quint32 v, int n) {
    for (int i = 0; i < n; ++i) b.append(char((v >> (8 * i)) & 0xff));
}

// The heard words from whisper's full JSON (-ojf): tokens starting with a space begin a new word; the word's
// confidence is its least sure token. Special tokens ([_BEG_], <|endoftext|>) are skipped.
std::vector<pron::Heard> heardFromJson(const QJsonDocument& doc) {
    std::vector<pron::Heard> out;
    for (const QJsonValue& seg : doc.object().value("transcription").toArray()) {
        for (const QJsonValue& tv : seg.toObject().value("tokens").toArray()) {
            const QJsonObject t = tv.toObject();
            const QString text = t.value("text").toString();
            if (text.isEmpty() || text.startsWith("[_") || text.startsWith("<|")) continue;
            const float p = float(t.value("p").toDouble(1.0));
            const bool hasWordChars = std::any_of(text.begin(), text.end(), [](QChar c) { return c.isLetterOrNumber(); });
            if (text.startsWith(' ') || out.empty()) {
                out.push_back({text.trimmed().toStdString(), hasWordChars ? p : 1.f});
            } else {
                out.back().text += text.toStdString();
                if (hasWordChars) out.back().confidence = std::min(out.back().confidence, p);
            }
        }
    }
    // a lone punctuation token ("," after a space) belongs to the word before it
    std::vector<pron::Heard> merged;
    for (const auto& h : out) {
        const bool punctOnly = std::none_of(h.text.begin(), h.text.end(), [](char c) {
            return std::isalnum(static_cast<unsigned char>(c)) || (static_cast<unsigned char>(c) & 0x80);
        });
        if (h.text.empty()) continue;
        if (punctOnly && !merged.empty()) merged.back().text += h.text;
        else merged.push_back(h);
    }
    return merged;
}

}  // namespace

// ---------------------------------------------------------------- whisper.cpp

QString MicDialog::findWhisperCli(const QString& skip, bool useSaved) {
    QStringList candidates;
    if (useSaved) candidates << QSettings().value("mic/whisperCli").toString();
    const QString app = QCoreApplication::applicationDirPath();
    candidates << app + "/" + exeName("whisper-cli") << app + "/whisper/" + exeName("whisper-cli");
    // A graphics-card build (build-cuda, build-vulkan) first: it checks a sentence many times faster.
    for (const QString& root : whisperRoots())
        for (const char* rel : {"/build-cuda/bin/", "/build-cuda/bin/Release/", "/build-vulkan/bin/",
                                "/build-vulkan/bin/Release/", "/build/bin/", "/build/bin/Release/",
                                "/build-windows/bin/Release/", "/Release/", "/"})
            candidates << root + rel + exeName("whisper-cli");
    for (const QString& dir : qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts))
        candidates << dir + "/" + exeName("whisper-cli");
    const QString skipped = skip.isEmpty() ? QString() : QFileInfo(skip).absoluteFilePath();
    for (const QString& c : candidates)
        if (isExe(c) && QFileInfo(c).absoluteFilePath() != skipped) return QFileInfo(c).absoluteFilePath();
    return {};
}

bool MicDialog::isGpuBuild(const QString& whisperCli) {
    if (whisperCli.isEmpty()) return false;
    const QDir dir = QFileInfo(whisperCli).absoluteDir();
    for (const char* lib : {"ggml-cuda.dll", "libggml-cuda.so", "ggml-vulkan.dll", "libggml-vulkan.so"})
        if (dir.exists(lib)) return true;
    return false;
}

QString MicDialog::findModel(const QString& whisperCli, bool useSaved) {
    const QString saved = useSaved ? QSettings().value("mic/model").toString() : QString();
    if (!saved.isEmpty() && QFileInfo(saved).isFile()) return saved;

    QStringList dirs;
    const QString app = QCoreApplication::applicationDirPath();
    dirs << app + "/whisper/models" << app + "/models" << app;
    if (!whisperCli.isEmpty()) {
        QDir d = QFileInfo(whisperCli).absoluteDir();
        dirs << d.path() << d.filePath("models");
        for (int i = 0; i < 3 && d.cdUp(); ++i) dirs << d.filePath("models");  // build/bin/Release -> whisper.cpp/models
    }
    for (const QString& root : whisperRoots()) dirs << root + "/models";
    dirs << QDir::homePath() + "/.local/share/whisper/models";

    // small.en is a good balance of accuracy and speed for one sentence; then the others.
    const QStringList preferred = {"ggml-small.en.bin", "ggml-base.en.bin", "ggml-small.bin", "ggml-base.bin",
                                   "ggml-medium.en.bin", "ggml-medium.bin", "ggml-tiny.en.bin"};
    for (const QString& name : preferred)
        for (const QString& dir : dirs)
            if (QFileInfo(dir + "/" + name).isFile()) return QFileInfo(dir + "/" + name).absoluteFilePath();
    for (const QString& dir : dirs)  // anything else that looks like a model (not the tiny test files)
        for (const QFileInfo& fi : QDir(dir).entryInfoList({"ggml-*.bin"}, QDir::Files, QDir::Size | QDir::Reversed))
            if (!fi.fileName().startsWith("for-tests") && fi.size() > 10 * 1024 * 1024) return fi.absoluteFilePath();
    return {};
}

void MicDialog::chooseWhisper() {
    QDialog dlg(this);
    dlg.setWindowTitle("whisper settings");
    auto* cli = new QLineEdit(findWhisperCli());
    auto* model = new QLineEdit(findModel(cli->text()));
    for (auto* e : {cli, model}) e->setMinimumWidth(460);
    auto browse = [&dlg](QLineEdit* edit, const QString& title, const QString& filter) {
        auto* b = new QPushButton("Browse…");
        QObject::connect(b, &QPushButton::clicked, &dlg, [&dlg, edit, title, filter] {
            const QString f = QFileDialog::getOpenFileName(&dlg, title, QFileInfo(edit->text()).path(), filter);
            if (!f.isEmpty()) edit->setText(f);
        });
        return b;
    };
    auto row = [](QLineEdit* e, QPushButton* b) {
        auto* w = new QWidget;
        auto* l = new QHBoxLayout(w);
        l->setContentsMargins(0, 0, 0, 0);
        l->addWidget(e, 1);
        l->addWidget(b);
        return w;
    };
    auto* form = new QFormLayout;
    form->addRow("whisper-cli", row(cli, browse(cli, "whisper-cli program", "Programs (*)")));
    form->addRow("Model", row(model, browse(model, "whisper model", "whisper models (*.bin)")));
    auto* note = new QLabel(
        "The Mic window uses <b>whisper.cpp</b> to hear what you said, offline. Build it from "
        "github.com/ggml-org/whisper.cpp and download a model, e.g. <code>ggml-small.en.bin</code> "
        "(<code>models/download-ggml-model.sh small.en</code>). base.en is faster, medium.en more exact.");
    note->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    auto* v = new QVBoxLayout(&dlg);
    v->addWidget(note);
    v->addLayout(form);
    v->addWidget(buttons);
    if (dlg.exec() != QDialog::Accepted) return;
    // Only a choice that differs from what EchoDrill finds by itself is kept, so a faster build added later
    // (e.g. build-cuda) is still picked up when nothing was changed here.
    QSettings s;
    const QString c = cli->text().trimmed(), m = model->text().trimmed();
    const QString autoCli = findWhisperCli({}, false);
    if (c.isEmpty() || QFileInfo(c).absoluteFilePath() == autoCli) s.remove("mic/whisperCli");
    else s.setValue("mic/whisperCli", c);
    const QString autoModel = findModel(c.isEmpty() ? autoCli : c, false);
    if (m.isEmpty() || QFileInfo(m).absoluteFilePath() == autoModel) s.remove("mic/model");
    else s.setValue("mic/model", m);
    updateWhisperInfo();
}

void MicDialog::updateWhisperInfo() {
    const QString cli = findWhisperCli();
    const QString model = findModel(cli);
    if (cli.isEmpty() || model.isEmpty()) {
        whisperInfo_->setText(QString("<span style='color:%1'>%2</span> — <a href='set'>whisper settings…</a>")
                                  .arg(kWrong, cli.isEmpty() ? "whisper-cli not found" : "No whisper model found"));
    } else {
        whisperInfo_->setText(QString("Speech recognition: whisper.cpp %1, model %2 — <a href='set'>change…</a>")
                                  .arg(isGpuBuild(cli) ? "on the graphics card" : "on the processor",
                                       esc(QFileInfo(model).fileName())));
    }
}

// ---------------------------------------------------------------- window

MicDialog::MicDialog(Hooks hooks, QWidget* parent) : QDialog(parent), hooks_(std::move(hooks)) {
    setWindowTitle("🎤 Mic — pronunciation practice");
    setAttribute(Qt::WA_DeleteOnClose, false);
    buildUi();
    recTimer_ = new QTimer(this);
    recTimer_->setInterval(100);
    connect(recTimer_, &QTimer::timeout, this, [this] {
        if (!source_ || !vad_) return;
        const qint64 t = recClock_.elapsed();
        if (t > kMaxRecordMs) stopRecording(true);
        else if (autoStop_->isChecked() && vad_->finished()) stopRecording(true);
        else if (!vad_->speechStarted() && t > kNoVoiceHintMs)
            state_->setText("Still listening, but I can't hear you yet — check the microphone, or speak a little "
                            "louder. Press Space to stop.");
    });
    player_ = new QMediaPlayer(this);
    audioOut_ = new QAudioOutput(this);
    player_->setAudioOutput(audioOut_);
    resize(760, 560);
}

MicDialog::~MicDialog() {
    stopRecording(false);
    if (whisper_) {
        whisper_->disconnect(this);
        whisper_->kill();
        whisper_->waitForFinished(2000);
    }
    delete tmp_;
}

void MicDialog::buildUi() {
    setStyleSheet(QString("QDialog { background:#f4f5f7; } QLabel, QCheckBox { color:%1; }"
                          "QWidget#panel { background:#ffffff; border:1px solid #d9dce1; border-radius:8px; }")
                      .arg(kText));
    auto mkBtn = [](const QString& t, const QString& tip) {
        auto* b = new QPushButton(t);
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolTip(tip);
        b->setMinimumHeight(34);
        return b;
    };

    where_ = new QLabel;
    where_->setStyleSheet(QString("color:%1;").arg(kSubtle));
    korean_ = new QLabel;
    korean_->setWordWrap(true);
    korean_->setAlignment(Qt::AlignCenter);
    korean_->setStyleSheet(QString("font-size:15pt; color:%1;").arg(kSubtle));
    english_ = new QLabel;
    english_->setWordWrap(true);
    english_->setAlignment(Qt::AlignCenter);
    english_->setTextFormat(Qt::RichText);
    english_->setStyleSheet("font-size:22pt; color:#1a56b0; padding:6px;");
    english_->setMinimumHeight(80);
    hideEnglish_ = new QCheckBox("Hide the English until I've spoken (say it from the Korean)");
    hideEnglish_->setFocusPolicy(Qt::NoFocus);
    hideEnglish_->setChecked(QSettings().value("mic/hideEnglish", false).toBool());
    connect(hideEnglish_, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue("mic/hideEnglish", on);
        showSentence();
    });
    autoStop_ = new QCheckBox("Stop by itself when I stop talking (2 s of silence)");
    autoStop_->setFocusPolicy(Qt::NoFocus);
    autoStop_->setToolTip("Untick to always stop the recording yourself (Space or ■ Stop)");
    autoStop_->setChecked(QSettings().value("mic/autoStop", true).toBool());
    connect(autoStop_, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue("mic/autoStop", on); });

    prevBtn_ = mkBtn("◀ Prev", "Previous sentence (←)");
    nextBtn_ = mkBtn("Next ▶", "Next sentence (→)");
    clipBtn_ = mkBtn("🎬 Clip", "Play this line from the video (C)");
    readBtn_ = mkBtn("🔊 Read", "Hear the sentence with the Read voice (T)");
    recordBtn_ = mkBtn("🎤 Record (Space)", "Record yourself saying the sentence. It stops by itself when you stop talking.");
    recordBtn_->setMinimumWidth(170);
    recordBtn_->setStyleSheet("QPushButton { font-weight:bold; }");
    mineBtn_ = mkBtn("▶ My voice", "Play back your recording (P)");
    mineBtn_->setEnabled(false);
    connect(prevBtn_, &QPushButton::clicked, this, [this] { step(-1); });
    connect(nextBtn_, &QPushButton::clicked, this, [this] { step(+1); });
    connect(clipBtn_, &QPushButton::clicked, this, [this] {
        if (first_ >= 0 && hooks_.playClip) hooks_.playClip(first_, last_);
    });
    connect(readBtn_, &QPushButton::clicked, this, [this] {
        if (first_ >= 0 && hooks_.speak) hooks_.speak(hooks_.english(first_, last_));
    });
    connect(recordBtn_, &QPushButton::clicked, this, &MicDialog::toggleRecord);
    connect(mineBtn_, &QPushButton::clicked, this, &MicDialog::playMine);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(prevBtn_);
    buttons->addStretch();
    buttons->addWidget(clipBtn_);
    buttons->addWidget(readBtn_);
    buttons->addWidget(recordBtn_);
    buttons->addWidget(mineBtn_);
    buttons->addStretch();
    buttons->addWidget(nextBtn_);

    level_ = new QProgressBar;
    level_->setRange(0, 100);
    level_->setTextVisible(false);
    level_->setFixedHeight(8);
    level_->setToolTip("Microphone level");
    state_ = new QLabel("Press 🎤 Record (or Space) and say the sentence.");
    state_->setAlignment(Qt::AlignCenter);
    state_->setWordWrap(true);
    state_->setStyleSheet(QString("color:%1;").arg(kSubtle));

    score_ = new QLabel;
    score_->setAlignment(Qt::AlignCenter);
    score_->setTextFormat(Qt::RichText);
    heardLine_ = new QLabel;
    heardLine_->setWordWrap(true);
    heardLine_->setAlignment(Qt::AlignCenter);
    heardLine_->setTextFormat(Qt::RichText);
    heardLine_->setToolTip("What the speech recognizer understood, with no hint of the sentence — roughly what a "
                           "listener who doesn't know the line would catch.\nGreen: as meant. Orange: almost, or "
                           "hard to make out. Red: a different word.");
    words_ = new QLabel;
    words_->setWordWrap(true);
    words_->setAlignment(Qt::AlignCenter);
    words_->setTextFormat(Qt::RichText);
    tips_ = new QLabel;
    tips_->setWordWrap(true);
    tips_->setAlignment(Qt::AlignCenter);
    tips_->setTextFormat(Qt::RichText);
    tips_->setStyleSheet(QString("color:%1;").arg(kText));

    whisperInfo_ = new QLabel;
    whisperInfo_->setTextFormat(Qt::RichText);
    whisperInfo_->setStyleSheet(QString("color:%1;").arg(kSubtle));
    connect(whisperInfo_, &QLabel::linkActivated, this, [this](const QString&) { chooseWhisper(); });
    updateWhisperInfo();

    auto* sentenceBox = new QWidget;
    sentenceBox->setObjectName("panel");
    sentenceBox->setAttribute(Qt::WA_StyledBackground);
    auto* sb = new QVBoxLayout(sentenceBox);
    sb->addWidget(korean_);
    sb->addWidget(english_);

    auto* resultBox = new QWidget;
    resultBox->setObjectName("panel");
    resultBox->setAttribute(Qt::WA_StyledBackground);
    auto* rb = new QVBoxLayout(resultBox);
    rb->addWidget(score_);
    rb->addWidget(heardLine_);
    rb->addWidget(words_);
    rb->addWidget(tips_);
    rb->addStretch();

    auto* v = new QVBoxLayout(this);
    v->addWidget(where_);
    v->addWidget(sentenceBox);
    auto* options = new QHBoxLayout;
    options->addWidget(hideEnglish_);
    options->addStretch();
    options->addWidget(autoStop_);
    v->addLayout(options);
    v->addLayout(buttons);
    v->addWidget(level_);
    v->addWidget(state_);
    v->addWidget(resultBox, 1);
    v->addWidget(whisperInfo_);

    auto sc = [this](const QKeySequence& k, auto fn) {
        auto* s = new QShortcut(k, this);
        connect(s, &QShortcut::activated, this, fn);
    };
    sc(Qt::Key_Space, [this] { toggleRecord(); });
    sc(Qt::Key_Left, [this] { step(-1); });
    sc(Qt::Key_Right, [this] { step(+1); });
    sc(Qt::Key_C, [this] { clipBtn_->click(); });
    sc(Qt::Key_T, [this] { readBtn_->click(); });
    sc(Qt::Key_P, [this] { if (mineBtn_->isEnabled()) playMine(); });
}

void MicDialog::closeEvent(QCloseEvent* e) {
    stopRecording(false);
    if (player_) player_->stop();
    QDialog::closeEvent(e);
}

void MicDialog::setLine(int first, int last) {
    if (first == first_ && last == last_) return;
    if (source_) stopRecording(false);
    first_ = first;
    last_ = std::max(first, last);
    score_->clear();
    heardLine_->clear();
    words_->clear();
    tips_->clear();
    mineBtn_->setEnabled(false);
    state_->setText("Press 🎤 Record (or Space) and say the sentence.");
    showSentence();
}

void MicDialog::showSentence() {
    const int n = hooks_.lineCount ? hooks_.lineCount() : 0;
    if (first_ < 0 || first_ >= n) {
        where_->setText("No sentence — open a video with English subtitles first.");
        korean_->clear();
        english_->clear();
        recordBtn_->setEnabled(false);
        return;
    }
    recordBtn_->setEnabled(true);
    where_->setText(last_ > first_ ? QString("Lines %1–%2 of %3").arg(first_ + 1).arg(last_ + 1).arg(n)
                                   : QString("Line %1 of %2").arg(first_ + 1).arg(n));
    const QString ko = hooks_.korean(first_, last_);
    korean_->setText(ko);
    korean_->setVisible(!ko.isEmpty());
    const bool scored = !words_->text().isEmpty();
    if (hideEnglish_->isChecked() && !scored)
        english_->setText("<span style='color:#9aa0a6'>(English hidden — say it from the Korean)</span>");
    else
        english_->setText(esc(hooks_.english(first_, last_)));
    prevBtn_->setEnabled(first_ > 0);
    nextBtn_->setEnabled(last_ + 1 < n);
}

void MicDialog::step(int dir) {
    const int n = hooks_.lineCount ? hooks_.lineCount() : 0;
    if (n == 0) return;
    const int target = std::clamp(dir > 0 ? last_ + 1 : first_ - 1, 0, n - 1);
    setLine(target, target);
    if (hooks_.goTo) hooks_.goTo(target, target);
}

// ---------------------------------------------------------------- recording

void MicDialog::toggleRecord() {
    if (source_) stopRecording(true);
    else if (!whisper_) startRecording();
}

void MicDialog::startRecording() {
    if (first_ < 0 || !recordBtn_->isEnabled()) return;
    const QAudioDevice dev = QMediaDevices::defaultAudioInput();
    if (dev.isNull()) {
        QMessageBox::warning(this, "Mic", "No microphone found. Plug one in (or allow microphone access) and try again.");
        return;
    }
    if (hooks_.pauseVideo) hooks_.pauseVideo();  // the video's sound would be recorded too
    if (player_) player_->stop();

    format_ = dev.preferredFormat();
    source_ = new QAudioSource(dev, format_, this);
    format_ = source_->format();
    pcm_.clear();
    vad_ = std::make_unique<pron::VoiceDetector>(format_.sampleRate());
    input_ = source_->start();
    if (!input_ || source_->error() != QAudio::NoError) {
        delete source_;
        source_ = nullptr;
        input_ = nullptr;
        QMessageBox::warning(this, "Mic", "Could not open the microphone (" + dev.description() + ").");
        return;
    }
    connect(input_, &QIODevice::readyRead, this, &MicDialog::onAudio);
    recClock_.start();
    recTimer_->start();
    recordBtn_->setText("■ Stop (Space)");
    recordBtn_->setStyleSheet(QString("QPushButton { font-weight:bold; color:%1; }").arg(kWrong));
    state_->setText(autoStop_->isChecked() ? "Listening… say the sentence. It stops by itself when you finish "
                                             "(or press Space)."
                                           : "Listening… say the sentence, then press Space (or ■ Stop).");
    score_->clear();
    heardLine_->clear();
    words_->clear();
    tips_->clear();
    showSentence();
}

void MicDialog::onAudio() {
    if (!input_) return;
    const QByteArray chunk = input_->readAll();
    if (chunk.isEmpty()) return;
    pcm_.append(chunk);
    const std::vector<float> mono = toMono(chunk, format_);
    if (mono.empty() || !vad_) return;
    vad_->feed(mono.data(), mono.size());
    const float db = 20.f * std::log10(std::max(vad_->level(), 1e-5f));
    level_->setValue(std::clamp(int((db + 60.f) * 100.f / 60.f), 0, 100));
}

void MicDialog::stopRecording(bool doRecognize) {
    if (!source_) return;
    recTimer_->stop();
    if (input_) {
        onAudio();  // what is still buffered
        input_->disconnect(this);
    }
    source_->stop();
    source_->deleteLater();
    source_ = nullptr;
    input_ = nullptr;
    level_->setValue(0);
    recordBtn_->setText("🎤 Record (Space)");
    recordBtn_->setStyleSheet("QPushButton { font-weight:bold; }");
    if (!doRecognize) {
        state_->setText("Press 🎤 Record (or Space) and say the sentence.");
        return;
    }
    // Stopped by hand: check it even if the voice was too quiet for the detector, unless it was a mere tap.
    if (!vad_ || (!vad_->speechStarted() && vad_->elapsedMs() < 700)) {
        state_->setText("That was too short. Press 🎤 Record (or Space), say the sentence, then stop.");
        return;
    }
    recognize();
}

bool MicDialog::writeWav(const QString& path, double* seconds) const {
    const std::vector<float> mono = toMono(pcm_, format_);
    const int inRate = std::max(1, format_.sampleRate());
    if (mono.empty()) return false;
    if (seconds) *seconds = double(mono.size()) / inRate;
    // linear resampling to 16 kHz
    const size_t outCount = size_t(double(mono.size()) * kWhisperRate / inRate);
    QByteArray data;
    data.reserve(int(outCount * 2));
    for (size_t i = 0; i < outCount; ++i) {
        const double x = double(i) * inRate / kWhisperRate;
        const size_t k = size_t(x);
        const double f = x - double(k);
        const float a = mono[std::min(k, mono.size() - 1)], b = mono[std::min(k + 1, mono.size() - 1)];
        const float s = std::clamp(float(a + (b - a) * f), -1.f, 1.f);
        putLE(data, quint32(quint16(qint16(std::lround(s * 32767.f)))), 2);
    }
    QByteArray wav("RIFF");
    putLE(wav, quint32(36 + data.size()), 4);
    wav += "WAVEfmt ";
    putLE(wav, 16, 4);              // fmt chunk size
    putLE(wav, 1, 2);               // PCM
    putLE(wav, 1, 2);               // mono
    putLE(wav, kWhisperRate, 4);
    putLE(wav, kWhisperRate * 2, 4);  // bytes per second
    putLE(wav, 2, 2);               // block align
    putLE(wav, 16, 2);              // bits
    wav += "data";
    putLE(wav, quint32(data.size()), 4);
    wav += data;
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(wav) == wav.size();
}

// ---------------------------------------------------------------- recognition

void MicDialog::recognize() {
    const QString cli = findWhisperCli();
    const QString model = findModel(cli);
    if (cli.isEmpty() || model.isEmpty()) {
        state_->setText(QString("<span style='color:%1'>Speech recognition isn't set up yet.</span>").arg(kWrong));
        chooseWhisper();
        return;
    }
    if (!tmp_) tmp_ = new QTemporaryDir;
    wav_ = tmp_->filePath("mine.wav");
    if (!tmp_->isValid() || !writeWav(wav_, &recSeconds_)) {
        state_->setText("Could not save the recording.");
        return;
    }
    mineBtn_->setEnabled(true);
    sentence_ = hooks_.english(first_, last_);
    model_ = model;
    retried_ = false;
    checkClock_.start();
    runWhisper(cli);
}

void MicDialog::runWhisper(const QString& cli) {
    QFile::remove(tmp_->filePath("mine.json"));
    cli_ = cli;
    whisper_ = new QProcess(this);
    whisper_->setProcessChannelMode(QProcess::MergedChannels);
    if (isGpuBuild(cli)) {
        // A CUDA build needs the CUDA runtime DLLs (cudart, cublas), which the CUDA installer doesn't always put
        // on the PATH: add its bin folder for whisper. Without them Windows can't start it (and we fall back).
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        QStringList dirs;
        for (const QString& var : env.keys())
            if (var.compare("CUDA_PATH", Qt::CaseInsensitive) == 0 || var.startsWith("CUDA_PATH_V", Qt::CaseInsensitive))
                dirs << QDir::fromNativeSeparators(env.value(var)) + "/bin";
        for (const QFileInfo& v :
             QDir("C:/Program Files/NVIDIA GPU Computing Toolkit/CUDA").entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            dirs << v.absoluteFilePath() + "/bin";
        QStringList found;
        for (const QString& d : dirs)
            if (QFileInfo(d).isDir() && !found.contains(d)) found << QDir::toNativeSeparators(d);
        if (!found.isEmpty()) {
            env.insert("PATH", found.join(QDir::listSeparator()) + QDir::listSeparator() + env.value("PATH"));
            whisper_->setProcessEnvironment(env);
        }
    }
    const int threads = std::clamp(QThread::idealThreadCount() - 1, 2, 8);
    // No prompt with the sentence: whisper must not be told what to expect, so the result is what a listener
    // who doesn't know the line would catch.
    QStringList args = {"-m", model_, "-f", wav_, "-l", "en", "-nt", "-np", "-ojf",
                        "-of", tmp_->filePath("mine"), "-t", QString::number(threads)};
    // whisper always works through a 30 s window (1500 steps, 50 a second), however short the recording; most of
    // the checking time goes there. A window just longer than the recording gives the same words 2-3x faster.
    // Never under 10 s: shorter windows can cost accuracy.
    const int audioCtx = std::clamp(int(std::ceil((recSeconds_ + 1.5) * 50.0)), 500, 1500);
    if (audioCtx < 1500) args << "-ac" << QString::number(audioCtx);
    connect(whisper_, &QProcess::finished, this, &MicDialog::onRecognized);
    connect(whisper_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) onRecognized();
    });
    setBusy(isGpuBuild(cli) ? "Checking what you said (on the graphics card)…" : "Checking what you said…");
    whisper_->start(cli, args);
}

void MicDialog::setBusy(const QString& message) {
    state_->setText(message);
    recordBtn_->setEnabled(message.isEmpty());
}

void MicDialog::onRecognized() {
    if (!whisper_) return;
    const QString log = QString::fromLocal8Bit(whisper_->readAll());
    const bool ok = whisper_->exitStatus() == QProcess::NormalExit && whisper_->exitCode() == 0;
    whisper_->deleteLater();
    whisper_ = nullptr;
    setBusy({});

    QFile f(tmp_->filePath("mine.json"));
    if (!ok || !f.open(QIODevice::ReadOnly)) {
        // A graphics-card build can fail where the processor build works (no driver, not enough video memory):
        // try the next whisper-cli once before giving up.
        const QString other = retried_ ? QString() : findWhisperCli(cli_);
        if (!other.isEmpty()) {
            retried_ = true;
            runWhisper(other);
            state_->setText(QString("%1 didn't work; checking with %2…")
                                .arg(esc(QDir::toNativeSeparators(cli_)), esc(QDir::toNativeSeparators(other))));
            return;
        }
        state_->setText(QString("<span style='color:%1'>whisper-cli failed.</span> %2")
                            .arg(kWrong, esc(log.trimmed().right(300))));
        return;
    }
    const std::vector<pron::Heard> heard = heardFromJson(QJsonDocument::fromJson(f.readAll()));
    const pron::Result r = pron::score(sentence_.toStdString(), heard);
    showResult(r, heard);
    state_->setText(QString("Checked in %1 s. Press 🎤 Record (Space) to try again, or ▶ My voice to listen to "
                            "yourself.")
                        .arg(double(checkClock_.elapsed()) / 1000.0, 0, 'f', 1));
}

void MicDialog::showResult(const pron::Result& r, const std::vector<pron::Heard>& heard) {
    using pron::Kind;
    auto color = [](Kind k) {
        switch (k) {
        case Kind::Good: return kGood;
        case Kind::Close: return kClose;
        case Kind::Wrong: return kWrong;
        default: return kMissed;
        }
    };

    // the score
    const char* c = r.percent >= 85 ? kGood : (r.percent >= 60 ? kClose : kWrong);
    const QString verdict = r.percent >= 95   ? "Excellent — clear and natural."
                            : r.percent >= 85 ? "Very good — easy to understand."
                            : r.percent >= 60 ? "Good — a few words didn't come across."
                            : r.percent >= 30 ? "Hard to follow — try the colored words slowly."
                                              : "Most of it didn't come across. Listen to the clip and try again.";
    score_->setText(QString("<span style='font-size:30pt; font-weight:bold; color:%1'>%2</span>"
                            "<span style='font-size:13pt; color:#5f6368'> / 100</span><br>"
                            "<span style='font-size:12pt; color:%1'>%3</span>")
                        .arg(c)
                        .arg(r.percent)
                        .arg(verdict));

    // what a listener hears: the transcript as it is
    QStringList heardHtml;
    for (size_t i = 0; i < heard.size(); ++i) {
        const Kind k = i < r.heardKinds.size() ? r.heardKinds[i] : Kind::Good;
        heardHtml << QString("<span style='color:%1'>%2</span>")
                         .arg(k == Kind::Good ? kText : color(k), esc(heard[i].text));
    }
    heardLine_->setText(
        "<span style='font-size:10pt; color:#5f6368'>What a listener hears</span><br>"
        "<span style='font-size:18pt'>“" +
        (heardHtml.isEmpty() ? QString("<span style='color:%1'>(nothing)</span>").arg(kMissed) : heardHtml.join(' ')) +
        "”</span>");

    // the sentence, word by word
    QStringList wordsHtml;
    for (const auto& w : r.words) {
        QString s = esc(w.target);
        if (w.kind == Kind::Missed) s = "<s>" + s + "</s>";
        wordsHtml << QString("<span style='color:%1'>%2</span>").arg(color(w.kind), s);
    }
    words_->setText("<span style='font-size:10pt; color:#5f6368'>Your sentence, word by word</span><br>"
                    "<span style='font-size:16pt'>" +
                    wordsHtml.join(' ') + "</span>");

    // what to work on
    QStringList tips;
    for (const auto& w : r.words) {
        if (tips.size() >= 5) break;
        const QString t = esc(w.target);
        if (w.kind == Kind::Wrong)
            tips << QString("<span style='color:%1'>“%2”</span> sounded like “%3”").arg(kWrong, t, esc(w.heard));
        else if (w.kind == Kind::Missed)
            tips << QString("<span style='color:%1'>“%2”</span> wasn't heard").arg(kMissed, t);
        else if (w.kind == Kind::Close)
            tips << (QString::fromStdString(w.heard).compare(q(w.target), Qt::CaseInsensitive) == 0 ||
                             w.confidence < pron::kSureConfidence
                         ? QString("<span style='color:%1'>“%2”</span> was unclear").arg(kClose, t)
                         : QString("<span style='color:%1'>“%2”</span> came out as “%3”").arg(kClose, t, esc(w.heard)));
    }
    if (!r.extra.empty() && tips.size() < 5) {
        QStringList ex;
        for (const auto& e : r.extra) ex << esc(e);
        tips << QString("also heard: <span style='color:%1'>%2</span>").arg(kWrong, ex.join(' '));
    }
    tips_->setText(tips.join(" &nbsp;·&nbsp; "));
    showSentence();  // reveals the English if it was hidden
}

void MicDialog::playMine() {
    if (!tmp_) return;
    if (hooks_.pauseVideo) hooks_.pauseVideo();
    player_->stop();
    player_->setSource(QUrl());  // reload: the file may have changed
    player_->setSource(QUrl::fromLocalFile(tmp_->filePath("mine.wav")));
    player_->play();
}
