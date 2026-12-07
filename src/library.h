#pragma once

#include <QDateTime>
#include <QHash>
#include <QIcon>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QUrl>

#include <utility>

// History and bookmarks (normal windows only: incognito saves nothing).
//  - History: ~/.local/share/CID/history.jsonl, one visit per line (appending is cheap).
//    Loaded on first use; visits older than 90 days are dropped.
//  - Bookmarks: ~/.local/share/CID/bookmarks.json.
class Library : public QObject
{
    Q_OBJECT
public:
    struct Entry {
        QUrl url;
        QString title;
        QDateTime time; // visit (history) or when it was saved (bookmark)
        QString icon;   // bookmarks only: data:image/png;base64,… (as in Brave)
    };

    static Library *instance();

    // Is this address worth saving? (not internal or error pages)
    static bool isRecordable(const QUrl &url);

    QList<Entry> history() const; // newest first
    void addVisit(const QUrl &url, const QString &title);
    void removeVisit(const QUrl &url, qint64 secs); // only that visit
    void clearHistory();

    QList<Entry> bookmarks() const; // as on the bar: oldest first
    bool isBookmarked(const QUrl &url) const;
    void addBookmark(const QUrl &url, const QString &title, const QIcon &icon = QIcon());
    void removeBookmark(const QUrl &url);
    void renameBookmark(const QUrl &url, const QString &title);
    // Moves a bookmark on the bar (positions left to right; to is the gap
    // where it's dropped, from 0 to the number of bookmarks).
    void moveBookmark(int from, int to);

    // Bookmarks HTML file (Netscape format: used by Brave, Chrome, Firefox and Edge).
    // Import appends those not already present (folders are flattened) and returns
    // how many were in the file and how many were added; -1 if it couldn't be read.
    std::pair<int, int> importBookmarks(const QString &path);
    // icons: icons not stored in the bookmark (from the browser cache).
    bool exportBookmarks(const QString &path, const QHash<QUrl, QString> &icons = {}) const;

    static QByteArray pngData(const QIcon &icon, int size); // empty if none
    static QString iconToData(const QIcon &icon);
    static QIcon iconFromData(const QString &data);
    // {u: url, t: title, d: time in seconds, i: icon}: on disk and for the cid: pages.
    static QJsonObject toJson(const Entry &e);

signals:
    void bookmarksChanged();

private:
    Library();
    void loadHistory() const;
    void loadBookmarks() const;
    void saveHistory() const;
    void commitBookmarks(); // saves them and says they changed
    static QByteArray jsonLine(const Entry &e); // a history line

    mutable bool m_historyLoaded = false;
    mutable bool m_bookmarksLoaded = false;
    mutable QList<Entry> m_history;   // oldest first (like the file)
    mutable QList<Entry> m_bookmarks; // oldest first
};
