#include <QFile>
#include <QFileInfo>
#include "ScintillaEditor.h"
#include "Theme.h"

#include <QInputMethodEvent>
#include <QMessageBox>
#include <QSaveFile>
#include <QtConcurrent/QtConcurrentRun>

namespace hefw {
namespace {
constexpr int kErrorIndicator = 10;
}

ScintillaEditor::ScintillaEditor(QWidget *parent) : ScintillaEditBase(parent)
{
    setFrameShape(QFrame::NoFrame);
    send(SCI_SETCODEPAGE, SC_CP_UTF8);
    sends(SCI_STYLESETFONT, STYLE_DEFAULT, "Consolas");
    send(SCI_STYLESETSIZE, STYLE_DEFAULT, 11);
    restyle();
    send(SCI_SETMARGINTYPEN, 0, SC_MARGIN_NUMBER);
    send(SCI_SETMARGINWIDTHN, 1, 0);
    send(SCI_SETMARGINLEFT, 0, 8);
    send(SCI_SETCARETLINEVISIBLE, 1);
    send(SCI_SETTABWIDTH, 4);
    send(SCI_SETUSETABS, 0);
    send(SCI_SETINDENT, 4);
    send(SCI_SETSCROLLWIDTH, 1);
    send(SCI_SETSCROLLWIDTHTRACKING, 1);
    send(SCI_SETEXTRAASCENT, 3);
    send(SCI_SETEXTRADESCENT, 3);
    send(SCI_INDICSETSTYLE, kErrorIndicator, INDIC_SQUIGGLE);
    send(SCI_SETMARGINTYPEN, 2, SC_MARGIN_SYMBOL);
    send(SCI_SETMARGINMASKN, 2, SC_MASK_FOLDERS);
    send(SCI_SETMARGINSENSITIVEN, 2, 1);
    for (int i = SC_MARKNUM_FOLDEREND; i <= SC_MARKNUM_FOLDEROPEN; ++i) {
        send(SCI_MARKERDEFINE, i, i == SC_MARKNUM_FOLDER ? SC_MARK_ARROW :
             i == SC_MARKNUM_FOLDEROPEN ? SC_MARK_ARROWDOWN : SC_MARK_EMPTY);
    }
    send(SCI_SETAUTOMATICFOLD, SC_AUTOMATICFOLD_CLICK | SC_AUTOMATICFOLD_SHOW | SC_AUTOMATICFOLD_CHANGE);
    // 由标签容器统一调度撤销，禁止原生菜单绕过跨文件顺序。
    send(SCI_USEPOPUP, SC_POPUP_NEVER);
    send(SCI_CLEARCMDKEY, SCK_BACK | (SCMOD_ALT << 16));
    // Ctrl+L 用于在流程图中定位，Scintilla 默认会剪切整行。
    send(SCI_CLEARCMDKEY, 'L' | (SCMOD_CTRL << 16));
    connect(theme::notifier(), &theme::Notifier::changed, this, &ScintillaEditor::restyle);
    m_delay.setSingleShot(true);
    m_delay.setInterval(300);
    connect(&m_delay, &QTimer::timeout, this, &ScintillaEditor::parse);
    connect(&m_worker, &QFutureWatcher<XmlDocument>::finished, this, [this] {
        m_busy = false;
        if (m_pending != m_revision) {
            if (!m_delay.isActive())
                parse();
            return;
        }
        m_document = m_worker.result();
        applyResult();
        emit diagnosticsChanged();
    });
    connect(this, &ScintillaEditBase::modified, this, [this](Scintilla::ModificationFlags flags) {
        const int mask = int(flags);
        if (m_loading || !(mask & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)))
            return;
        if ((mask & SC_STARTACTION) && (mask & SC_PERFORMED_USER) && !m_composing)
            emit actionStarted();
        emit dirtyChanged();
        if (m_xml) {
            ++m_revision;
            if (!m_document.error.message.isEmpty()) {
                m_document.error = {};
                emit diagnosticsChanged();
            }
            m_delay.start();
        }
    });
    connect(this, &ScintillaEditBase::savePointChanged, this, &ScintillaEditor::dirtyChanged);
    connect(this, &ScintillaEditBase::linesAdded, this, &ScintillaEditor::updateMargin);
}

void ScintillaEditor::restyle()
{
    using theme::bgr;
    const int kBackground = bgr(theme::kCanvas), kForeground = bgr(theme::kText), folder = bgr(theme::kMuted);
    send(SCI_STYLESETFORE, STYLE_DEFAULT, kForeground);
    send(SCI_STYLESETBACK, STYLE_DEFAULT, kBackground);
    // 清除会把所有样式重置为默认样式，须先于其余颜色。
    send(SCI_STYLECLEARALL);
    send(SCI_STYLESETFORE, STYLE_LINENUMBER, bgr(theme::kDisabled));
    send(SCI_STYLESETBACK, STYLE_LINENUMBER, kBackground);
    send(SCI_SETCARETFORE, bgr(theme::kAccentHover));
    send(SCI_SETCARETLINEBACK, bgr(theme::kPanel));
    send(SCI_SETSELBACK, 1, bgr(theme::mix(theme::kBlue, theme::kCanvas, .32)));
    send(SCI_STYLESETFORE, XmlDocument::Tag, bgr(theme::kBlue));
    send(SCI_STYLESETFORE, XmlDocument::Attribute, bgr(theme::mix(theme::kAccent, theme::kText, .55)));
    send(SCI_STYLESETFORE, XmlDocument::Value, bgr(theme::kGreen));
    send(SCI_STYLESETFORE, XmlDocument::Comment, bgr(theme::mix(theme::kMuted, theme::kCanvas, .82)));
    send(SCI_STYLESETFORE, XmlDocument::CData, bgr(theme::mix(theme::kRed, theme::kText, .4)));
    send(SCI_STYLESETFORE, XmlDocument::Entity, bgr(theme::kViolet));
    send(SCI_INDICSETFORE, kErrorIndicator, bgr(theme::kRed));
    send(SCI_SETFOLDMARGINCOLOUR, 1, kBackground);
    send(SCI_SETFOLDMARGINHICOLOUR, 1, kBackground);
    for (int i = SC_MARKNUM_FOLDEREND; i <= SC_MARKNUM_FOLDEROPEN; ++i) {
        send(SCI_MARKERSETFORE, i, folder);
        send(SCI_MARKERSETBACK, i, folder);
    }
}

void ScintillaEditor::updateMargin()
{
    const int digits = qMax(3, int(QString::number(send(SCI_GETLINECOUNT)).size()));
    send(SCI_SETMARGINWIDTHN, 0, digits * sends(SCI_TEXTWIDTH, STYLE_LINENUMBER, "9") + 12);
}

bool ScintillaEditor::load(const QByteArray &bytes, bool xml, bool readOnly)
{
    auto nextEncoding = QStringConverter::Utf8;
    QByteArray nextBom;
    if (const auto encoding = QStringConverter::encodingForData(bytes)) {
        nextEncoding = *encoding;
        const bool wide = nextEncoding == QStringConverter::Utf16LE || nextEncoding == QStringConverter::Utf16BE;
        nextBom = bytes.left(nextEncoding == QStringConverter::Utf8 ? 3 : wide ? 2 : 4);
    }
    QStringDecoder decoder(nextEncoding, QStringConverter::Flag::Stateless);
    const QString text = decoder.decode(bytes);
    if (decoder.hasError())
        return false;
    for (QChar c : text)
        if (c.unicode() < 32 && !c.isSpace())
            return false;
    m_encoding = nextEncoding;
    m_bom = nextBom;
    m_original = bytes;
    m_loading = true;
    ++m_revision;
    m_delay.stop();
    send(SCI_AUTOCCANCEL);
    send(SCI_SETREADONLY,false);
    m_xml = xml;
    const int eol = text.indexOf('\r');
    send(SCI_SETEOLMODE, eol < 0 || (text.indexOf('\n') >= 0 && text.indexOf('\n') < eol)
             ? SC_EOL_LF : text.mid(eol, 2) == "\r\n" ? SC_EOL_CRLF : SC_EOL_CR);
    send(SCI_SETMARGINWIDTHN, 2, xml ? 16 : 0);
    sends(SCI_SETTEXT, 0, text.toUtf8().constData());
    send(SCI_EMPTYUNDOBUFFER);
    send(SCI_SETSAVEPOINT);
    send(SCI_SETREADONLY, readOnly);
    updateMargin();
    m_loading = false;
    if (xml)
        parse();
    return true;
}

bool ScintillaEditor::reload(const QByteArray &bytes)
{
    int row = send(SCI_GETFIRSTVISIBLELINE);
    int pos = send(SCI_GETCURRENTPOS);
    if (!load(bytes,m_xml,!QFileInfo(property("filePath").toString()).isWritable())) return false;
    send(SCI_GOTOPOS,qMin(pos,int(send(SCI_GETLENGTH))));
    send(SCI_SETFIRSTVISIBLELINE,row);
    emit dirtyChanged();
    return true;
}

QByteArray ScintillaEditor::utf8() const
{
    const auto length = send(SCI_GETLENGTH);
    QByteArray bytes(length + 1, Qt::Uninitialized);
    send(SCI_GETTEXT, length + 1, reinterpret_cast<sptr_t>(bytes.data()));
    bytes.resize(length);
    return bytes;
}

bool ScintillaEditor::replaceRange(int begin, int end, const QByteArray &text)
{
    if (send(SCI_GETREADONLY) || begin < 0 || end < begin || end > send(SCI_GETLENGTH)
        || (send(SCI_GETCHARAT, begin) & 0xc0) == 0x80 || (send(SCI_GETCHARAT, end) & 0xc0) == 0x80
        || !text.isValidUtf8() || text.contains('\0'))
        return false;
    send(SCI_BEGINUNDOACTION);
    send(SCI_SETTARGETRANGE, begin, end);
    sends(SCI_REPLACETARGET, text.size(), text.constData());
    send(SCI_ENDUNDOACTION);
    return true;
}

void ScintillaEditor::selectRange(int begin, int end)
{
    send(SCI_ENSUREVISIBLE, send(SCI_LINEFROMPOSITION, begin));
    send(SCI_SETSEL, begin, end);
    send(SCI_SCROLLCARET);
    setFocus();
}

void ScintillaEditor::finishGroup()
{
    send(SCI_BEGINUNDOACTION);
    send(SCI_ENDUNDOACTION);
}

void ScintillaEditor::replay(bool redo)
{
    send(redo ? SCI_REDO : SCI_UNDO);
    send(SCI_SCROLLCARET);
}

void ScintillaEditor::inputMethodEvent(QInputMethodEvent *event)
{
    m_composing = !event->preeditString().isEmpty() && event->commitString().isEmpty();
    ScintillaEditBase::inputMethodEvent(event);
    m_composing = false;
}

bool ScintillaEditor::isModified() const
{
    return send(SCI_GETMODIFY);
}

bool ScintillaEditor::save(const QString &path)
{
    if (!isModified())
        return true;
    QFile disk(path);
    if (!disk.open(QIODevice::ReadOnly) || disk.size() != m_original.size() || disk.readAll() != m_original) {
        QMessageBox::warning(this, tr("保存冲突"), tr("磁盘文件已改变或无法读取，未覆盖原文件。"));
        return false;
    }
    disk.close();
    QStringEncoder encoder(m_encoding, QStringConverter::Flag::Stateless);
    QByteArray data = encoder.encode(QString::fromUtf8(utf8()));
    data.prepend(m_bom);
    QSaveFile out(path);
    if (encoder.hasError() || !out.open(QIODevice::WriteOnly) ||
        out.write(data) != data.size() || !out.commit()) {
        QMessageBox::warning(this, tr("保存失败"), out.errorString());
        return false;
    }
    m_original = data;
    send(SCI_SETSAVEPOINT);
    return true;
}

bool ScintillaEditor::saveGroup(const QList<ScintillaEditor *> &editors)
{
    struct Pending {
        ScintillaEditor *editor;
        QString path;
        QByteArray data;
        std::unique_ptr<QSaveFile> file;
    };
    std::vector<Pending> pending;
    for (auto *text : editors) {
        const auto path = text->property("filePath").toString();
        QFile original(path);
        if (!original.open(QIODevice::ReadOnly) || original.size() != text->m_original.size() ||
            original.readAll() != text->m_original) {
            QMessageBox::warning(text, tr("保存冲突"), tr("文件已改变或无法读取：%1").arg(path));
            return false;
        }
        original.close();
        QStringEncoder encoder(text->m_encoding, QStringConverter::Flag::Stateless);
        QByteArray data = encoder.encode(QString::fromUtf8(text->utf8()));
        data.prepend(text->m_bom);
        auto file = std::make_unique<QSaveFile>(path);
        if (encoder.hasError() || !file->open(QIODevice::WriteOnly) || file->write(data) != data.size()) {
            QMessageBox::warning(text, tr("保存失败"), path + "\n" + file->errorString());
            return false;
        }
        pending.push_back({text, path, data, std::move(file)});
    }
    for (size_t i = 0; i < pending.size(); ++i) {
        auto &current = pending[i];
        QFile check(current.path);
        bool unchanged = check.open(QIODevice::ReadOnly) && check.size() == current.editor->m_original.size()
                         && check.readAll() == current.editor->m_original;
        check.close();
        if (unchanged && current.file->commit())
            continue;
        QStringList unrecovered;
        for (size_t j = 0; j < i; ++j) {
            auto &done = pending[j];
            const auto &old = done.editor->m_original;
            QSaveFile restore(done.path);
            QFile latest(done.path);
            bool stillOurs = latest.open(QIODevice::ReadOnly) && latest.size() == done.data.size() && latest.readAll() == done.data;
            latest.close();
            if (!stillOurs || !restore.open(QIODevice::WriteOnly) || restore.write(old) != old.size() || !restore.commit())
                unrecovered << done.path;
        }
        QString reason = unchanged ? current.file->errorString() : tr("提交前文件被外部修改：%1").arg(current.path);
        if (!unrecovered.isEmpty())
            reason += tr("\n以下文件未能恢复：\n") + unrecovered.join("\n");
        QMessageBox::warning(current.editor, tr("保存失败"), reason);
        return false;
    }
    for (auto &change : pending) {
        change.editor->m_original = change.data;
        change.editor->send(SCI_SETSAVEPOINT);
    }
    return true;
}


void ScintillaEditor::parse()
{
    if (m_busy)
        return;
    m_busy = true;
    m_pending = m_revision;
    m_worker.setFuture(QtConcurrent::run(&XmlDocument::parse, utf8(), m_document));
}

void ScintillaEditor::applyResult()
{
    if (!m_document.styles.isEmpty()) {
        send(SCI_STARTSTYLING, 0);
        sends(SCI_SETSTYLINGEX, m_document.styles.size(), m_document.styles.constData());
    }
    const int lines = send(SCI_GETLINECOUNT);
    QVector<int> delta(lines + 1);
    QVector<bool> header(lines);
    for (auto [start, end] : m_document.folds) {
        if (end >= lines)
            continue;
        header[start] = true;
        ++delta[start + 1];
        --delta[end + 1];
    }
    int level = SC_FOLDLEVELBASE;
    for (int line = 0; line < lines; ++line) {
        level += delta[line];
        const int value = qMin(level, SC_FOLDLEVELNUMBERMASK) | (header[line] ? SC_FOLDLEVELHEADERFLAG : 0);
        if (send(SCI_GETFOLDLEVEL, line) != value)
            send(SCI_SETFOLDLEVEL, line, value);
    }
    send(SCI_SETINDICATORCURRENT, kErrorIndicator);
    send(SCI_INDICATORCLEARRANGE, 0, send(SCI_GETLENGTH));
    const auto &error = diagnostic();
    if (error.length > 0)
        send(SCI_INDICATORFILLRANGE, error.offset, error.length);
}
}


