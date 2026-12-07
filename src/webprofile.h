#pragma once

#include <QHash>
#include <QIcon>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

#include "include/cef_request_context.h"

// A file being downloaded (or already finished), for the downloads menu.
class Download : public QObject
{
    Q_OBJECT
public:
    enum State { InProgress, Completed, Cancelled, Interrupted };

    QString fileName() const { return m_fileName; }
    QString path() const { return m_directory + QLatin1Char('/') + m_fileName; }
    State state() const { return m_state; }
    qint64 receivedBytes() const { return m_received; }
    qint64 totalBytes() const { return m_total; }

signals:
    void finished();

private:
    friend class WebClient;
    using QObject::QObject;
    QString m_fileName;
    QString m_directory;
    State m_state = InProgress;
    qint64 m_received = 0;
    qint64 m_total = 0;
};

// A browsing profile: the normal one (cookies, cache and history on disk) or an incognito
// one (all in memory), on a CEF request context: its tabs share cookies and cache, and
// it holds what CID adds to their pages.
class WebProfile : public QObject
{
    Q_OBJECT
public:
    // A script run in every page at document start. Lines "// @match <glob>" in a
    // "// ==UserScript==" header limit it to those addresses.
    struct Script {
        QString name;
        QString source;
        bool isolated = false;  // in CID's own world: the page can't see or touch it
        bool documentReady = false; // after the DOM is built, not at document start
    };

    explicit WebProfile(bool offTheRecord, QObject *parent = nullptr);
    ~WebProfile() override;

    CefRefPtr<CefRequestContext> context() const { return m_context; }

    QList<Script> scripts() const { return m_scripts; }
    void insertScript(const Script &script); // replaces one with the same name
    void removeScript(const QString &name);

    bool forceDark() const { return m_forceDark; }
    void setForceDark(bool on);

    static QString downloadPath();
    void deleteAllCookies();

    // The site's icon, from CID's icon cache (no network); null if unknown.
    QIcon iconForPage(const QUrl &page) const;
    void storeIcon(const QUrl &page, const QImage &image);

    // Downloads of this session (for the downloads menu), newest last.
    static const QList<QPointer<Download>> &downloads();
    static void addDownload(Download *download);

signals:
    void scriptsChanged();
    void forceDarkChanged(bool on);

private:
    bool m_offTheRecord;
    CefRefPtr<CefRequestContext> m_context;
    QList<Script> m_scripts;
    bool m_forceDark = false;
    QHash<QString, QIcon> m_icons; // by host
};
