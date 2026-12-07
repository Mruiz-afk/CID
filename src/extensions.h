#pragma once

#include <QFileSystemWatcher>
#include <QIcon>
#include <QObject>
#include <QTimer>
#include <QUrl>

// Chrome extensions installed in CID's profile. Chromium installs, runs, updates and
// manages them (Chrome Web Store, chrome://extensions) in Chrome-style tabs; CEF has no
// API for them, so CID reads what Chromium keeps in the profile folder: each extension's
// folder and manifest, and its state in "Secure Preferences".
class Extensions : public QObject
{
    Q_OBJECT
public:
    struct Item {
        QString id;
        QString name;
        QString version;
        QString description;
        QUrl popup;   // what its toolbar button opens, if anything
        QUrl options; // its settings page, if any
        QString iconFile;
        bool enabled = true;
        bool unpacked = false; // loaded from a folder (chrome://extensions, developer mode)
    };

    static Extensions *instance();

    QList<Item> items() const { return m_items; } // by name
    Item item(const QString &id) const;
    static QIcon icon(const Item &item);

    // chrome://extensions, or one extension's details there.
    static QUrl manageUrl(const QString &id = {});
    static QUrl storeUrl();

    // CID's tabs are windows of type "popup" to Chromium: extcompat.js makes extensions
    // see them as normal windows. In an extension's popup, windowId is its tab's window.
    static QString compatScript(int windowId = 0);
    // The same in every extension service worker, each time one starts (after Chromium
    // has started, through DevToolsPipe).
    void fixServiceWorkers();

signals:
    void changed();

private:
    Extensions();
    void reload();
    void watch();

    QList<Item> m_items;
    QFileSystemWatcher m_watcher;
    QTimer m_reload; // changes come in bursts: read once they settle
};
