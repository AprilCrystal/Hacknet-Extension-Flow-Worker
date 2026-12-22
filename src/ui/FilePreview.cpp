#include "FileTabs.h"

#include <QFileInfo>
#include <QImageReader>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtMultimedia/QAudioOutput>
#include <QtMultimedia/QMediaPlayer>
#include <QtMultimediaWidgets/QVideoWidget>

namespace hefw {
namespace {
class Picture final : public QLabel
{
public:
    explicit Picture(QPixmap image) : m_image(std::move(image))
    {
        setAlignment(Qt::AlignCenter);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    }
    void resizeEvent(QResizeEvent *event) override
    {
        QLabel::resizeEvent(event);
        setPixmap(m_image.scaled(size().boundedTo(m_image.size()), Qt::KeepAspectRatio,
                                 Qt::SmoothTransformation));
    }
private:
    QPixmap m_image;
};

class Player final : public QWidget
{
public:
    Player(const QString &path, bool video)
    {
        auto *layout = new QVBoxLayout(this);
        auto *audio = new QAudioOutput(this);
        m_player = new QMediaPlayer(this);
        m_player->setAudioOutput(audio);
        if (video) {
            auto *display = new QVideoWidget;
            display->setMinimumSize(1, 1);
            display->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
            layout->addWidget(display, 1);
            m_player->setVideoOutput(display);
        } else {
            layout->addStretch();
        }
        layout->setContentsMargins(20, 20, 20, 16);
        layout->setSpacing(12);
        auto *info = new QLabel;
        info->setTextFormat(Qt::PlainText);
        info->setWordWrap(true);
        info->setText(QFileInfo(path).fileName());
        info->setAlignment(Qt::AlignCenter);
        layout->addWidget(info);
        auto *controls = new QHBoxLayout;
        layout->addLayout(controls);
        auto *play = new QToolButton;
        play->setText(FileTabs::tr("播放"));
        play->setProperty("boxed", true);
        controls->setSpacing(10);
        controls->addWidget(play);
        auto *seek = new QSlider(Qt::Horizontal);
        seek->setRange(0, 0);
        controls->addWidget(seek, 1);
        auto *time = new QLabel("0:00 / 0:00");
        controls->addWidget(time);
        auto *mute = new QToolButton;
        mute->setText(FileTabs::tr("静音"));
        mute->setCheckable(true);
        mute->setProperty("boxed", true);
        controls->addWidget(mute);
        connect(mute, &QToolButton::toggled, audio, &QAudioOutput::setMuted);
        connect(play, &QToolButton::clicked, this, [this] {
            if (m_player->isPlaying())
                m_player->pause();
            else
                m_player->play();
        });
        connect(m_player, &QMediaPlayer::playingChanged, play, [play](bool playing) {
            play->setText(playing ? FileTabs::tr("暂停") : FileTabs::tr("播放"));
        });
        connect(seek, &QSlider::sliderMoved, m_player, &QMediaPlayer::setPosition);
        auto update = [this, seek, time] {
            auto stamp = [](qint64 ms) {
                return QString("%1:%2").arg(ms / 60000).arg(ms / 1000 % 60, 2, 10, QChar('0'));
            };
            seek->setMaximum(m_player->duration());
            if (!seek->isSliderDown())
                seek->setValue(m_player->position());
            time->setText(stamp(m_player->position()) + " / " + stamp(m_player->duration()));
        };
        connect(m_player, &QMediaPlayer::durationChanged, this, update);
        connect(m_player, &QMediaPlayer::positionChanged, this, update);
        connect(m_player, &QMediaPlayer::errorOccurred, info, [info](auto, const QString &reason) {
            info->setText(FileTabs::tr("无法播放此媒体。请检查文件和系统解码器。\n%1").arg(reason));
        });
        m_player->setSource(QUrl::fromLocalFile(path));
    }

    void hideEvent(QHideEvent *event) override
    {
        m_player->pause();
        QWidget::hideEvent(event);
    }
private:
    QMediaPlayer *m_player;
};
}

QWidget *makePreview(const QString &path, const QByteArray &sample, const QString &mime)
{
    if (mime.startsWith("audio/") || mime.startsWith("video/"))
        return new Player(path, mime.startsWith("video/"));

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    const QFileInfo file(path);
    QString details = QString("%1   ·   %2   ·   %3")
        .arg(file.fileName(), mime, QLocale().formattedDataSize(file.size()));
    QImageReader reader(path);
    reader.setAutoTransform(true);
    if (reader.canRead()) {
        auto size = reader.size();
        details += QString("   ·   %1 × %2").arg(size.width()).arg(size.height());
        if (size.width() > 4096 || size.height() > 4096)
            reader.setScaledSize(size.scaled(4096, 4096, Qt::KeepAspectRatio));
        const auto image = reader.read();
        if (!image.isNull())
            layout->addWidget(new Picture(QPixmap::fromImage(image)), 1);
    }
    if (!layout->count()) {
        auto *hex = new QPlainTextEdit;
        hex->setReadOnly(true);
        QString dump;
        for (int i = 0; i < sample.size(); i += 16) {
            const auto row = sample.mid(i, 16);
            QString ascii;
            for (unsigned char c : row)
                ascii += c >= 32 && c < 127 ? QChar(c) : QChar('.');
            dump += QString("%1   %2   %3\n").arg(i, 8, 16, QChar('0'))
                        .arg(QString::fromLatin1(row.toHex(' ')), -47).arg(ascii);
        }
        hex->setPlainText(dump);
        hex->setLineWrapMode(QPlainTextEdit::NoWrap);
        layout->addWidget(hex);
        details += FileTabs::tr("   ·   只读预览（前 %1 字节）").arg(sample.size());
    }
    auto *caption = new QLabel;
    caption->setProperty("role", "muted");
    caption->setTextFormat(Qt::PlainText);
    caption->setText(details);
    caption->setWordWrap(true);
    caption->setAlignment(Qt::AlignCenter);
    layout->addWidget(caption);
    return page;
}
}
