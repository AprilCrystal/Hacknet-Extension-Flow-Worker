#pragma once

#include "xml/XmlDocument.h"
#include <ScintillaEditBase.h>
#include <QFutureWatcher>
#include <QStringConverter>
#include <QTimer>

namespace hefw {

class ICodeEditor
{
public:
    virtual ~ICodeEditor() = default;
    virtual QByteArray utf8() const = 0;
    virtual bool replaceRange(int begin, int end, const QByteArray &text) = 0;
    virtual void selectRange(int begin, int end) = 0;
    virtual const Diagnostic &diagnostic() const = 0;
};

class ScintillaEditor final : public ScintillaEditBase, public ICodeEditor
{
    Q_OBJECT
public:
    explicit ScintillaEditor(QWidget *parent = nullptr);
    bool load(const QByteArray &bytes, bool xml, bool readOnly);
    bool save(const QString &path);
    const QByteArray &original() const { return m_original; }
    bool reload(const QByteArray &bytes);
    static bool saveGroup(const QList<ScintillaEditor *> &editors);
    bool isModified() const;
    QByteArray utf8() const override;
    bool replaceRange(int begin, int end, const QByteArray &text) override;
    void selectRange(int begin, int end) override;
    const Diagnostic &diagnostic() const override { return m_document.error; }
    void finishGroup();
    void replay(bool redo);

signals:
    void diagnosticsChanged();
    void actionStarted();
    void dirtyChanged();

protected:
    void inputMethodEvent(QInputMethodEvent *event) override;

private:
    void parse();
    void applyResult();
    void updateMargin();
    void restyle();
    QTimer m_delay;
    QFutureWatcher<XmlDocument> m_worker;
    XmlDocument m_document;
    QByteArray m_original;
    QByteArray m_bom;
    QStringConverter::Encoding m_encoding = QStringConverter::Utf8;
    quint64 m_revision = 0;
    quint64 m_pending = 0;
    bool m_xml = false;
    bool m_composing = false;
    bool m_loading = false;
    bool m_busy = false;
};

}
