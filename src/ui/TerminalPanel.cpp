#include "TerminalPanel.h"
#include "Theme.h"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>

namespace hefw {
namespace {
constexpr int kMargin = 8;

QByteArray encodeKey(const QKeyEvent &event, bool application)
{
    const auto mods = event.modifiers();
    const bool shift = mods & Qt::ShiftModifier, alt = mods & Qt::AltModifier, ctrl = mods & Qt::ControlModifier;
    const int modifier = 1 + shift + 2 * alt + 4 * ctrl;
    auto arrow = [&](char final) {
        if (modifier > 1) return "\x1b[1;" + QByteArray::number(modifier) + final;
        return (application ? QByteArray("\x1bO") : QByteArray("\x1b[")) + final;
    };
    auto tilde = [&](int code) {
        return "\x1b[" + QByteArray::number(code) + (modifier > 1 ? ";" + QByteArray::number(modifier) : QByteArray()) + "~";
    };
    switch (event.key()) {
    case Qt::Key_Up: return arrow('A');
    case Qt::Key_Down: return arrow('B');
    case Qt::Key_Right: return arrow('C');
    case Qt::Key_Left: return arrow('D');
    case Qt::Key_Home: return arrow('H');
    case Qt::Key_End: return arrow('F');
    case Qt::Key_Insert: return tilde(2);
    case Qt::Key_Delete: return tilde(3);
    case Qt::Key_PageUp: return tilde(5);
    case Qt::Key_PageDown: return tilde(6);
    case Qt::Key_Return: case Qt::Key_Enter: return alt ? "\x1b\r" : "\r";
    case Qt::Key_Tab: return "\t";
    case Qt::Key_Backtab: return "\x1b[Z";
    case Qt::Key_Escape: return "\x1b";
    case Qt::Key_Backspace: return QByteArray(alt ? "\x1b" : "") + (ctrl ? "\x08" : "\x7f");
    default: break;
    }
    if (event.key() >= Qt::Key_F1 && event.key() <= Qt::Key_F4) {
        const char final = char('P' + event.key() - Qt::Key_F1);
        return modifier > 1 ? "\x1b[1;" + QByteArray::number(modifier) + final : QByteArray("\x1bO") + final;
    }
    if (event.key() >= Qt::Key_F5 && event.key() <= Qt::Key_F12) {
        static constexpr int codes[]{15, 17, 18, 19, 20, 21, 23, 24};
        return tilde(codes[event.key() - Qt::Key_F5]);
    }
    if (ctrl && !alt) {
        const int key = event.key();
        if (key == Qt::Key_Space || key == Qt::Key_At) return QByteArray(1, '\0');
        if (key >= Qt::Key_A && key <= Qt::Key_Underscore) return QByteArray(1, char(key - Qt::Key_A + 1));
        if (key == Qt::Key_Slash) return "\x1f";
    }
    auto text = event.text();
    if (text.isEmpty() || (!text.front().isPrint() && !text.front().isSurrogate())) return {};
    // AltGr 在 Windows 上表现为 Ctrl+Alt，此时按普通字符输入。
    return QByteArray(alt && !ctrl ? "\x1b" : "") + text.toUtf8();
}
}

TerminalView::TerminalView(QWidget *parent) : QAbstractScrollArea(parent)
{
    setObjectName("terminalView");
    setAccessibleName(tr("终端"));
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    viewport()->setCursor(Qt::IBeamCursor);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    m_repaint.setSingleShot(true);
    m_repaint.setInterval(12);
    connect(&m_repaint, &QTimer::timeout, viewport(), qOverload<>(&QWidget::update));
    connect(theme::notifier(), &theme::Notifier::changed, viewport(), qOverload<>(&QWidget::update));
    measure();
}

void TerminalView::measure()
{
    auto next = theme::mono(13);
    next.setStyleHint(QFont::Monospace);
    next.setKerning(false);
    // 字距补足到整数像素，字符才能与格子对齐。
    const QFontMetricsF exact(next);
    m_cellWidth = qMax(4, qCeil(exact.horizontalAdvance('M') - 0.01));
    next.setLetterSpacing(QFont::AbsoluteSpacing, m_cellWidth - exact.horizontalAdvance('M'));
    setFont(next);
    m_ascent = qCeil(exact.ascent()) + 1;
    m_cellHeight = m_ascent + qCeil(exact.descent()) + 2;
}

void TerminalView::fit()
{
    const QSize next((viewport()->width() - kMargin * 2) / m_cellWidth, (viewport()->height() - kMargin) / m_cellHeight);
    if (next.width() < 2 || next.height() < 1 || next == m_screen.size()) return;
    m_screen.resize(next);
    emit resized(next);
}

void TerminalView::refresh(bool follow)
{
    auto *bar = verticalScrollBar();
    const QSignalBlocker quiet(bar);
    bar->setRange(0, m_screen.history());
    bar->setPageStep(m_screen.size().height());
    if (follow) bar->setValue(bar->maximum());
    if (!m_repaint.isActive()) m_repaint.start();
}

void TerminalView::receive(const QByteArray &bytes)
{
    auto *bar = verticalScrollBar();
    // 用户向上翻看时保持位置，不随新输出跳动。
    const bool follow = bar->value() == bar->maximum();
    const auto top = m_screen.dropped() + bar->value();
    const auto title = m_screen.title();
    m_screen.feed(bytes);
    if (const auto reply = m_screen.takeReply(); !reply.isEmpty()) emit typed(reply);
    refresh(follow);
    if (!follow) {
        const QSignalBlocker quiet(bar);
        bar->setValue(int(qMax<qint64>(0, top - m_screen.dropped())));
    }
    if (title != m_screen.title()) emit titleChanged(m_screen.title());
}

void TerminalView::notice(const QString &text)
{
    receive("\r\n\x1b[0;2m" + text.toUtf8() + "\x1b[0m\r\n");
}

void TerminalView::restart()
{
    m_screen = Screen(m_screen.size());
    m_from = m_to = {};
    refresh(true);
}

void TerminalView::clear()
{
    m_screen.clearHistory();
    m_from = m_to = {};
    refresh(true);
}

void TerminalView::send(const QByteArray &bytes)
{
    if (bytes.isEmpty()) return;
    m_from = m_to = {};
    refresh(true);
    emit typed(bytes);
}

QString TerminalView::selectedText() const
{
    const auto from = qMin(m_from, m_to), to = qMax(m_from, m_to);
    QString result;
    for (qint64 row = qMax(from.line, m_screen.dropped()); row <= to.line && from != to; ++row) {
        const auto index = row - m_screen.dropped();
        if (index >= m_screen.lines()) break;
        const auto &line = m_screen.line(int(index));
        const bool last = row == to.line;
        auto text = line.text(row == from.line ? from.column : 0, last ? to.column : -1);
        if (!line.wrapped && (!last || to.column >= line.cells.size()))
            while (text.endsWith(' ')) text.chop(1);
        result += text;
        if (!last && !line.wrapped) result += '\n';
    }
    return result;
}

void TerminalView::copy()
{
    if (const auto text = selectedText(); !text.isEmpty()) QApplication::clipboard()->setText(text);
}

void TerminalView::paste()
{
    auto text = QApplication::clipboard()->text();
    text.replace("\r\n", "\r").replace('\n', '\r');
    // 去掉控制字符，避免剪贴板内容冒充按键或提前结束粘贴。
    text.removeIf([](QChar c) { return (c < ' ' && c != '\r' && c != '\t') || c == QChar(0x7f); });
    if (text.isEmpty()) return;
    if (m_screen.bracketedPaste()) {
        send("\x1b[200~" + text.toUtf8() + "\x1b[201~");
        return;
    }
    if (const int lines = int(text.count('\r')); lines &&
        QMessageBox::question(this, tr("粘贴多行内容"), tr("将粘贴 %1 行，其中的命令会立即执行。继续？").arg(lines + !text.endsWith('\r')))
            != QMessageBox::Yes)
        return;
    send(text.toUtf8());
}

void TerminalView::selectAll()
{
    m_from = {m_screen.dropped(), 0};
    m_to = {m_screen.dropped() + m_screen.lines() - 1, m_screen.size().width()};
    viewport()->update();
}

QColor TerminalView::color(quint32 value, bool back) const
{
    if (value & Screen::kRgb) return QColor::fromRgb(value & 0xffffff);
    if (!(value & Screen::kIndexed)) return back ? theme::kCanvas : theme::kText;
    const int i = int(value & 0xff);
    if (i < 16) {
        const QColor base[]{theme::kOutline, theme::kRed, theme::kGreen, theme::kAccent,
                            theme::kBlue, theme::kViolet, theme::mix(theme::kBlue, theme::kGreen, 0.5), theme::kText};
        if (i < 8) return i == 7 ? theme::mix(theme::kText, theme::kMuted, 0.6) : base[i];
        return i == 8 ? theme::kMuted : i == 15 ? QColor(Qt::white) : base[i - 8].lighter(118);
    }
    if (i >= 232) {
        const int gray = 8 + (i - 232) * 10;
        return {gray, gray, gray};
    }
    auto level = [](int n) { return n ? 55 + n * 40 : 0; };
    return {level((i - 16) / 36), level((i - 16) / 6 % 6), level((i - 16) % 6)};
}

QRect TerminalView::cursorRect() const
{
    const auto at = m_screen.cursor();
    const int row = m_screen.history() + at.y() - verticalScrollBar()->value();
    return {kMargin + at.x() * m_cellWidth, kMargin / 2 + row * m_cellHeight, m_cellWidth, m_cellHeight};
}

void TerminalView::paintEvent(QPaintEvent *event)
{
    QPainter painter(viewport());
    painter.fillRect(event->rect(), theme::kCanvas);
    painter.setFont(font());
    const auto from = qMin(m_from, m_to), to = qMax(m_from, m_to);
    const int top = verticalScrollBar()->value(), columns = m_screen.size().width();
    for (int row = 0; row <= viewport()->height() / m_cellHeight && top + row < m_screen.lines(); ++row) {
        const int y = kMargin / 2 + row * m_cellHeight;
        if (y > event->rect().bottom() || y + m_cellHeight < event->rect().top()) continue;
        const auto &line = m_screen.line(top + row);
        const qint64 number = m_screen.dropped() + top + row;
        auto selected = [&](int column) { return Spot{number, column} >= from && Spot{number, column} < to; };
        if (from != to)
            for (int i = int(line.cells.size()); i < columns; ++i)
                if (selected(i)) painter.fillRect(kMargin + i * m_cellWidth, y, m_cellWidth, m_cellHeight, theme::kSelection);
        for (int i = 0; i < qMin(columns, int(line.cells.size()));) {
            const auto &first = line.cells.at(i);
            const bool chosen = selected(i);
            // 样式相同的 ASCII 字符一次绘制，其余逐格绘制以保持对齐。
            auto plain = [](const Screen::Cell &c) { return c.code < 0x80 && !c.mark; };
            int end = i + qMax(1, int(first.width));
            QString text = first.width ? QString::fromUcs4(&first.code, 1) : QString();
            if (first.mark) text += QString::fromUcs4(&first.mark, 1);
            if (plain(first))
                for (; end < qMin(columns, int(line.cells.size())); ++end) {
                    const auto &next = line.cells.at(end);
                    if (!plain(next) || !next.width || next.style != first.style || selected(end) != chosen) break;
                    text += QChar(char16_t(next.code));
                }
            const auto &style = first.style;
            auto fore = style.fore;
            if ((style.flags & Screen::Bold) && (fore & Screen::kIndexed) && (fore & 0xff) < 8) fore += 8;
            auto ink = color(fore, false), back = color(style.back, true);
            if (style.flags & Screen::Inverse) std::swap(ink, back);
            if (style.flags & Screen::Dim) ink = theme::mix(ink, back, 0.6);
            const QRect area(kMargin + i * m_cellWidth, y, (end - i) * m_cellWidth, m_cellHeight);
            if (chosen) painter.fillRect(area, theme::kSelection);
            else if (back != theme::kCanvas) painter.fillRect(area, back);
            if (!(style.flags & Screen::Hidden)) {
                if (style.flags & (Screen::Bold | Screen::Italic)) {
                    auto styled = font();
                    if (style.flags & Screen::Bold) styled.setWeight(QFont::DemiBold);
                    styled.setItalic(style.flags & Screen::Italic);
                    painter.setFont(styled);
                }
                painter.setPen(ink);
                painter.drawText(area.x(), y + m_ascent, text);
                if (style.flags & (Screen::Bold | Screen::Italic)) painter.setFont(font());
                if (style.flags & Screen::Underline) painter.drawLine(area.left(), y + m_ascent + 2, area.right(), y + m_ascent + 2);
                if (style.flags & Screen::Strike) painter.drawLine(area.left(), y + m_cellHeight / 2, area.right(), y + m_cellHeight / 2);
            }
            i = end;
        }
    }
    auto cursor = cursorRect();
    if (!m_preedit.isEmpty()) {
        // 输入法正在组字，内容先显示在光标处。
        cursor.setWidth(QFontMetrics(font()).horizontalAdvance(m_preedit) + 2);
        painter.fillRect(cursor, theme::kRaised);
        painter.setPen(theme::kText);
        painter.drawText(cursor.x(), cursor.y() + m_ascent, m_preedit);
        painter.setPen(theme::kAccent);
        painter.drawLine(cursor.bottomLeft(), cursor.bottomRight());
    } else if (m_screen.cursorVisible()) {
        const auto at = m_screen.cursor();
        const auto &cells = m_screen.line(m_screen.history() + at.y()).cells;
        const bool any = at.x() < cells.size();
        if (any && cells.at(at.x()).width == 2) cursor.setWidth(m_cellWidth * 2);
        if (hasFocus()) {
            painter.fillRect(cursor, theme::kAccent);
            if (any) {
                painter.setPen(theme::kCanvas);
                painter.drawText(cursor.x(), cursor.y() + m_ascent, QString::fromUcs4(&cells.at(at.x()).code, 1));
            }
        } else {
            painter.setPen(theme::kMuted);
            painter.drawRect(cursor.adjusted(0, 0, -1, -1));
        }
    }
}

void TerminalView::resizeEvent(QResizeEvent *event)
{
    QAbstractScrollArea::resizeEvent(event);
    fit();
    refresh(true);
}

void TerminalView::scrollContentsBy(int, int) { viewport()->update(); }

bool TerminalView::event(QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride) {
        // 终端有焦点时按键归 shell。保留 Ctrl+Shift 组合、面板开关和切换标签的快捷键。
        const auto *key = static_cast<QKeyEvent *>(event);
        const auto mods = key->modifiers();
        const bool ours = (mods & Qt::ControlModifier) &&
            ((mods & Qt::ShiftModifier) || key->key() == Qt::Key_QuoteLeft || key->key() == Qt::Key_Tab ||
             (key->key() >= Qt::Key_0 && key->key() <= Qt::Key_9));
        const bool clipboard = (mods & Qt::ControlModifier) && (mods & Qt::ShiftModifier) &&
            (key->key() == Qt::Key_C || key->key() == Qt::Key_V);
        if (!ours || clipboard) event->accept();
        return true;
    }
    return QAbstractScrollArea::event(event);
}

void TerminalView::keyPressEvent(QKeyEvent *event)
{
    const auto mods = event->modifiers() & ~Qt::KeypadModifier;
    const int key = event->key();
    const bool ctrl = mods == Qt::ControlModifier, both = mods == (Qt::ControlModifier | Qt::ShiftModifier);
    auto *bar = verticalScrollBar();
    event->accept();
    if ((both || (ctrl && !selectedText().isEmpty())) && key == Qt::Key_C) {
        copy();
        m_from = m_to;
        viewport()->update();
    } else if ((both || ctrl) && key == Qt::Key_V) {
        paste();
    } else if (mods == Qt::ShiftModifier && key == Qt::Key_Insert) {
        paste();
    } else if (mods == Qt::ShiftModifier && (key == Qt::Key_PageUp || key == Qt::Key_PageDown)) {
        bar->setValue(bar->value() + (key == Qt::Key_PageUp ? -1 : 1) * bar->pageStep());
    } else {
        send(encodeKey(*event, m_screen.applicationKeys()));
    }
}

void TerminalView::inputMethodEvent(QInputMethodEvent *event)
{
    m_preedit = event->preeditString();
    if (!event->commitString().isEmpty()) send(event->commitString().toUtf8());
    event->accept();
    viewport()->update();
}

QVariant TerminalView::inputMethodQuery(Qt::InputMethodQuery query) const
{
    if (query == Qt::ImCursorRectangle) return cursorRect().translated(viewport()->pos());
    if (query == Qt::ImFont) return font();
    if (query == Qt::ImEnabled) return true;
    return QAbstractScrollArea::inputMethodQuery(query);
}

TerminalView::Spot TerminalView::spotAt(QPointF pos) const
{
    const int row = qBound(0, verticalScrollBar()->value() + int((pos.y() - kMargin / 2) / m_cellHeight), m_screen.lines() - 1);
    int column = qBound(0, qRound((pos.x() - kMargin) / m_cellWidth), m_screen.size().width());
    // 不从宽字符中间切开。
    const auto &cells = m_screen.line(row).cells;
    if (column < cells.size() && !cells.at(column).width) ++column;
    return {m_screen.dropped() + row, column};
}

void TerminalView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) return;
    const auto spot = spotAt(event->position());
    if (!(event->modifiers() & Qt::ShiftModifier)) m_from = spot;
    m_to = spot;
    m_selecting = true;
    viewport()->update();
}

void TerminalView::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_selecting) return;
    auto *bar = verticalScrollBar();
    if (event->position().y() < 0) bar->setValue(bar->value() - 1);
    if (event->position().y() > viewport()->height()) bar->setValue(bar->value() + 1);
    m_to = spotAt(event->position());
    viewport()->update();
}

void TerminalView::mouseReleaseEvent(QMouseEvent *) { m_selecting = false; }

void TerminalView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) return;
    // 选中一个词，路径中的符号算在内。
    auto spot = spotAt(event->position() - QPointF(m_cellWidth / 2.0, 0));
    const auto &cells = m_screen.line(int(spot.line - m_screen.dropped())).cells;
    auto word = [&](int i) {
        if (i < 0 || i >= cells.size()) return false;
        const auto code = cells.at(i).code;
        return !cells.at(i).width || QChar::isLetterOrNumber(code) || (code < 0x80 && QString("_-./\\:~+@%#").contains(QChar(char16_t(code))));
    };
    if (!word(spot.column)) return;
    m_from = m_to = spot;
    while (word(m_from.column - 1)) --m_from.column;
    while (word(m_to.column)) ++m_to.column;
    viewport()->update();
}

void TerminalView::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu menu(this);
    menu.addAction(tr("复制") + "\tCtrl+Shift+C", this, &TerminalView::copy)->setEnabled(!selectedText().isEmpty());
    menu.addAction(tr("粘贴") + "\tCtrl+V", this, &TerminalView::paste)->setEnabled(!QApplication::clipboard()->text().isEmpty());
    menu.addAction(tr("全选"), this, &TerminalView::selectAll);
    menu.addSeparator();
    menu.addAction(tr("清空"), this, &TerminalView::clear);
    menu.exec(event->globalPos());
}

void TerminalView::wheelEvent(QWheelEvent *event)
{
    m_wheel += event->angleDelta().y();
    const int steps = m_wheel / 40;
    m_wheel -= steps * 40;
    event->accept();
    if (!steps) return;
    if (m_screen.alternate()) {
        // 全屏程序没有历史可翻，滚轮换成方向键。
        const QByteArray key = QByteArray(m_screen.applicationKeys() ? "\x1bO" : "\x1b[") + (steps > 0 ? "A" : "B");
        emit typed(key.repeated(qAbs(steps)));
        return;
    }
    verticalScrollBar()->setValue(verticalScrollBar()->value() - steps);
}

void TerminalView::focusInEvent(QFocusEvent *event)
{
    QAbstractScrollArea::focusInEvent(event);
    viewport()->update();
}

void TerminalView::focusOutEvent(QFocusEvent *event)
{
    QAbstractScrollArea::focusOutEvent(event);
    m_preedit.clear();
    viewport()->update();
}

QList<QPair<QString, QStringList>> TerminalPanel::shells()
{
    QList<QPair<QString, QStringList>> result;
    auto add = [&](const QString &name, const QString &program, const QStringList &arguments = {}) {
        const auto path = QStandardPaths::findExecutable(program);
        if (path.isEmpty()) return;
        for (const auto &known : std::as_const(result))
            if (known.second.first() == path) return;
        result.append({name, QStringList{path} + arguments});
    };
#ifdef Q_OS_WIN
    add("PowerShell 7", "pwsh.exe", {"-NoLogo"});
    add("Windows PowerShell", "powershell.exe", {"-NoLogo"});
    add(QApplication::translate("hefw::TerminalPanel", "命令提示符"), "cmd.exe");
    for (const char *root : {"ProgramFiles", "LocalAppData"})
        add("Git Bash", QDir::fromNativeSeparators(qEnvironmentVariable(root)) +
            (qstrcmp(root, "LocalAppData") ? "/Git/bin/bash.exe" : "/Programs/Git/bin/bash.exe"), {"--login", "-i"});
#else
    const auto own = qEnvironmentVariable("SHELL");
    if (!own.isEmpty()) add(QFileInfo(own).fileName(), own);
    for (const char *name : {"bash", "zsh", "sh"}) add(name, name);
#endif
    return result;
}

TerminalPanel::TerminalPanel(QSettings &settings, QWidget *parent) : QWidget(parent), m_settings(settings)
{
    setObjectName("terminalPanel");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *tools = new QHBoxLayout;
    tools->setContentsMargins(8, 6, 8, 6);
    tools->setSpacing(8);
    m_shell = new QComboBox;
    m_shell->setObjectName("terminalShell");
    m_shell->setAccessibleName(tr("命令行程序"));
    for (const auto &[name, command] : shells()) m_shell->addItem(name, command);
    m_shell->setCurrentIndex(qMax(0, m_shell->findText(settings.value("terminal/shell").toString())));
    m_where = new QLabel;
    m_where->setObjectName("terminalFolder");
    m_where->setProperty("role", "muted");
    m_where->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto button = [&](const char *name, const QString &text, auto call) {
        auto *item = new QToolButton;
        item->setObjectName(name);
        item->setText(text);
        connect(item, &QToolButton::clicked, this, call);
        return item;
    };
    m_view = new TerminalView;
    m_restart = button("terminalRestart", {}, [this] {
        if (busy() && QMessageBox::question(this, tr("重新启动终端"), tr("终端中还有程序在运行，重新启动会结束它。继续？")) != QMessageBox::Yes)
            return;
        start();
        m_view->setFocus();
    });
    m_stop = button("terminalStop", tr("结束"), [this] {
        if (busy() && QMessageBox::question(this, tr("结束终端"), tr("终端中还有程序在运行，会一并结束。继续？")) != QMessageBox::Yes)
            return;
        stop();
        m_view->notice(tr("终端已结束"));
    });
    auto *clear = button("terminalClear", tr("清空"), [this] { m_view->clear(); });
    tools->addWidget(m_shell);
    tools->addWidget(m_where, 1);
    for (auto *item : {m_restart, m_stop, clear}) tools->addWidget(item);
    layout->addLayout(tools);
    layout->addWidget(m_view, 1);
    connect(m_shell, &QComboBox::activated, this, [this] {
        m_settings.setValue("terminal/shell", m_shell->currentText());
        m_restart->click();
    });
    connect(m_view, &TerminalView::typed, this, [this](const QByteArray &bytes) {
        if (m_pty) m_pty->write(bytes);
    });
    connect(m_view, &TerminalView::resized, this, [this](QSize cells) {
        if (m_pty) m_pty->resize(cells);
    });
    update();
}

void TerminalPanel::update()
{
    m_restart->setText(m_pty ? tr("重新启动") : tr("启动"));
    m_restart->setEnabled(m_shell->count());
    m_stop->setEnabled(m_pty != nullptr);
    const auto folder = QDir::toNativeSeparators(m_pty ? m_started : m_folder.isEmpty() ? QDir::homePath() : m_folder);
    m_where->setText(folder);
    m_where->setToolTip(tr("启动时所在的文件夹：%1").arg(folder));
}

void TerminalPanel::setFolder(const QString &folder)
{
    if (folder == m_folder) return;
    m_folder = folder;
    // 换了项目而终端还没用过时，直接换到新目录。用过的终端由用户决定何时重新启动。
    if (m_pty && !m_used && !m_folder.isEmpty()) {
        stop();
        if (isVisible()) start();
    }
    update();
}

void TerminalPanel::begin()
{
    if (!m_pty) start();
    m_view->setFocus();
}

void TerminalPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    // 布局完成后才知道行列数。
    if (!m_pty && m_started.isEmpty())
        QTimer::singleShot(0, this, [this] { if (isVisible() && !m_pty && m_started.isEmpty()) start(); });
}

void TerminalPanel::stop()
{
    m_pty.reset();
    update();
}

void TerminalPanel::start()
{
    stop();
    m_view->restart();
    m_used = false;
    m_started = m_folder.isEmpty() ? QDir::homePath() : m_folder;
    const auto command = m_shell->currentData().toStringList();
    if (command.isEmpty()) {
        m_view->notice(tr("没有找到可用的命令行程序。"));
        return;
    }
    m_pty = Pty::create();
    connect(m_pty.get(), &Pty::output, m_view, &TerminalView::receive);
    connect(m_view, &TerminalView::typed, m_pty.get(), [this] { m_used = true; });
    connect(m_pty.get(), &Pty::finished, this, [this] {
        // 信号来自将要销毁的对象，返回事件循环后再处理。
        QTimer::singleShot(0, this, [this, ended = m_pty.get()] {
            if (m_pty.get() != ended) return;
            stop();
            m_view->notice(tr("终端已结束"));
        });
    });
    if (const auto error = m_pty->start(command, m_started, m_view->cells()); !error.isEmpty()) {
        m_pty.reset();
        m_view->notice(tr("无法启动终端：%1").arg(error));
    }
    update();
}
}
