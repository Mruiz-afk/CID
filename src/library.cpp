#include "library.h"
#include "settings.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QPixmap>
#include <QRegularExpression>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <utility>

namespace {

constexpr int kKeepDays = 90;
constexpr int kMaxVisits = 20000;
constexpr qint64 kSameVisitSecs = 30 * 60; // returning to the same page within half an hour isn't a new visit

QString libraryFile(const char *name)
{
    QDir().mkpath(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    return dataPath(QLatin1String(name));
}

constexpr char kHistoryFile[] = "history.jsonl";
constexpr char kBookmarksFile[] = "bookmarks.json";

Library::Entry fromJson(const QJsonObject &o)
{
    return {QUrl(o.value(QStringLiteral("u")).toString()), o.value(QStringLiteral("t")).toString(),
            QDateTime::fromSecsSinceEpoch(o.value(QStringLiteral("d")).toInteger()),
            o.value(QStringLiteral("i")).toString()};
}

// HTML entities in bookmark files.
QString unescapeHtml(QString s)
{
    static const QRegularExpression numeric(QStringLiteral("&#(x?)([0-9a-fA-F]+);"));
    QRegularExpressionMatch m;
    qsizetype from = 0;
    while ((m = numeric.match(s, from)).hasMatch()) {
        bool ok = false;
        const uint code = m.captured(2).toUInt(&ok, m.captured(1).isEmpty() ? 10 : 16);
        const QString ch = ok ? QString::fromUcs4(reinterpret_cast<const char32_t *>(&code), 1) : QString();
        s.replace(m.capturedStart(), m.capturedLength(), ch);
        from = m.capturedStart() + ch.size();
    }
    s.replace(QLatin1String("&lt;"), QLatin1String("<"));
    s.replace(QLatin1String("&gt;"), QLatin1String(">"));
    s.replace(QLatin1String("&quot;"), QLatin1String("\""));
    s.replace(QLatin1String("&#39;"), QLatin1String("'"));
    s.replace(QLatin1String("&nbsp;"), QLatin1String(" "));
    s.replace(QLatin1String("&amp;"), QLatin1String("&"));
    return s;
}

} // namespace

Library *Library::instance()
{
    static Library *library = new Library;
    return library;
}

Library::Library()
    : QObject(QCoreApplication::instance())
{
}

QByteArray Library::jsonLine(const Entry &e)
{
    return QJsonDocument(toJson(e)).toJson(QJsonDocument::Compact) + '\n';
}

QJsonObject Library::toJson(const Entry &e)
{
    QJsonObject o{{QStringLiteral("u"), e.url.toString()},
                  {QStringLiteral("t"), e.title},
                  {QStringLiteral("d"), e.time.toSecsSinceEpoch()}};
    if (!e.icon.isEmpty())
        o.insert(QStringLiteral("i"), e.icon);
    return o;
}

bool Library::isRecordable(const QUrl &url)
{
    const QString scheme = url.scheme();
    return url.isValid() && (scheme == QLatin1String("https") || scheme == QLatin1String("http")
                             || scheme == QLatin1String("file"));
}

// ---- History ----

void Library::loadHistory() const
{
    if (std::exchange(m_historyLoaded, true))
        return;
    QFile f(libraryFile(kHistoryFile));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QDateTime oldest = QDateTime::currentDateTime().addDays(-kKeepDays);
    bool pruned = false;
    while (!f.atEnd()) {
        const QByteArray line = f.readLine().trimmed();
        if (line.isEmpty())
            continue;
        const Entry e = fromJson(QJsonDocument::fromJson(line).object());
        if (e.url.isValid() && e.time >= oldest)
            m_history.append(e);
        else
            pruned = true;
    }
    if (m_history.size() > kMaxVisits) {
        m_history.remove(0, m_history.size() - kMaxVisits);
        pruned = true;
    }
    if (pruned) // rewrite without expired entries
        saveHistory();
}

void Library::saveHistory() const
{
    QSaveFile f(libraryFile(kHistoryFile));
    if (!f.open(QIODevice::WriteOnly))
        return;
    for (const Entry &e : m_history)
        f.write(jsonLine(e));
    f.commit();
}

QList<Library::Entry> Library::history() const
{
    loadHistory();
    return {m_history.crbegin(), m_history.crend()};
}

void Library::addVisit(const QUrl &url, const QString &title)
{
    if (!isRecordable(url))
        return;
    loadHistory();
    const QDateTime now = QDateTime::currentDateTime();
    const QString name = title.isEmpty() ? url.host() : title;
    // Same page again right away (reload, go back): just update the title.
    if (!m_history.isEmpty() && m_history.last().url == url
        && m_history.last().time.secsTo(now) < kSameVisitSecs) {
        if (m_history.last().title == name)
            return;
        m_history.last().title = name;
        saveHistory();
        return;
    }
    const Entry e{url, name, now};
    m_history.append(e);
    QFile f(libraryFile(kHistoryFile));
    if (f.open(QIODevice::Append))
        f.write(jsonLine(e));
}

void Library::removeVisit(const QUrl &url, qint64 secs)
{
    loadHistory();
    const auto it = std::find_if(m_history.begin(), m_history.end(), [&](const Entry &e) {
        return e.url == url && e.time.toSecsSinceEpoch() == secs;
    });
    if (it == m_history.end())
        return;
    m_history.erase(it);
    saveHistory();
}

void Library::clearHistory()
{
    loadHistory();
    m_history.clear();
    saveHistory();
}

// ---- Bookmarks ----

void Library::loadBookmarks() const
{
    if (std::exchange(m_bookmarksLoaded, true))
        return;
    QFile f(libraryFile(kBookmarksFile));
    if (!f.open(QIODevice::ReadOnly))
        return;
    for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).array())
        m_bookmarks.append(fromJson(v.toObject()));
}

void Library::commitBookmarks()
{
    QJsonArray array;
    for (const Entry &e : m_bookmarks)
        array.append(toJson(e));
    QSaveFile f(libraryFile(kBookmarksFile));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(array).toJson());
        f.commit();
    }
    emit bookmarksChanged();
}

QList<Library::Entry> Library::bookmarks() const
{
    loadBookmarks();
    return m_bookmarks;
}

bool Library::isBookmarked(const QUrl &url) const
{
    loadBookmarks();
    return std::any_of(m_bookmarks.cbegin(), m_bookmarks.cend(), [&url](const Entry &e) { return e.url == url; });
}

void Library::addBookmark(const QUrl &url, const QString &title, const QIcon &icon)
{
    if (!isRecordable(url) || isBookmarked(url))
        return;
    m_bookmarks.append({url, title.isEmpty() ? url.host() : title, QDateTime::currentDateTime(), iconToData(icon)});
    commitBookmarks();
}

void Library::removeBookmark(const QUrl &url)
{
    loadBookmarks();
    if (m_bookmarks.removeIf([&url](const Entry &e) { return e.url == url; }) > 0)
        commitBookmarks();
}

void Library::renameBookmark(const QUrl &url, const QString &title)
{
    loadBookmarks();
    const QString name = title.trimmed();
    for (Entry &e : m_bookmarks)
        if (e.url == url && !name.isEmpty() && e.title != name) {
            e.title = name;
            commitBookmarks();
            return;
        }
}

void Library::moveBookmark(int from, int to)
{
    loadBookmarks();
    if (from < 0 || from >= m_bookmarks.size() || to < 0 || to > m_bookmarks.size())
        return;
    if (to > from)
        --to; // the gap counts the bookmark still in place
    if (to == from)
        return;
    m_bookmarks.move(from, to);
    commitBookmarks();
}

// ---- Import and export (Brave, Chrome, Firefox, Edge format) ----

QByteArray Library::pngData(const QIcon &icon, int size)
{
    QByteArray png;
    if (icon.isNull())
        return png;
    QBuffer out(&png);
    out.open(QIODevice::WriteOnly);
    if (!icon.pixmap(size, size).save(&out, "PNG"))
        png.clear();
    return png;
}

QString Library::iconToData(const QIcon &icon)
{
    const QByteArray png = pngData(icon, 16);
    return png.isEmpty() ? QString() : QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
}

QIcon Library::iconFromData(const QString &data)
{
    const qsizetype comma = data.indexOf(QLatin1Char(','));
    if (!data.startsWith(QLatin1String("data:image/")) || comma < 0)
        return {};
    QPixmap pixmap;
    pixmap.loadFromData(QByteArray::fromBase64(data.mid(comma + 1).toLatin1()));
    return pixmap.isNull() ? QIcon() : QIcon(pixmap);
}

std::pair<int, int> Library::importBookmarks(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 64 * 1024 * 1024)
        return {-1, 0};
    const QString html = QString::fromUtf8(f.readAll());
    if (!html.contains(QLatin1String("<A "), Qt::CaseInsensitive))
        return {-1, 0};

    loadBookmarks();
    static const QRegularExpression link(QStringLiteral("<A\\s+([^>]*)>(.*?)</A>"),
                                         QRegularExpression::CaseInsensitiveOption
                                             | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression attr(QStringLiteral("([A-Za-z_]+)\\s*=\\s*\"([^\"]*)\""));
    int found = 0, added = 0;
    for (auto it = link.globalMatch(html); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        QHash<QString, QString> attrs;
        for (auto a = attr.globalMatch(m.captured(1)); a.hasNext();) {
            const QRegularExpressionMatch am = a.next();
            attrs.insert(am.captured(1).toUpper(), unescapeHtml(am.captured(2)));
        }
        const QUrl url(attrs.value(QStringLiteral("HREF")));
        if (!isRecordable(url)) // javascript:, place:… aren't saved
            continue;
        ++found;
        if (isBookmarked(url))
            continue;
        QString title = unescapeHtml(m.captured(2)).simplified();
        if (title.isEmpty())
            title = url.host();
        const qint64 added_at = attrs.value(QStringLiteral("ADD_DATE")).toLongLong();
        QString icon = attrs.value(QStringLiteral("ICON"));
        if (!icon.startsWith(QLatin1String("data:image/")) || icon.size() > 64 * 1024)
            icon.clear();
        m_bookmarks.append({url, title,
                            added_at > 0 ? QDateTime::fromSecsSinceEpoch(added_at) : QDateTime::currentDateTime(),
                            icon});
        ++added;
    }
    if (added)
        commitBookmarks();
    return {found, added};
}

bool Library::exportBookmarks(const QString &path, const QHash<QUrl, QString> &icons) const
{
    loadBookmarks();
    auto esc = [](const QString &s) { return s.toHtmlEscaped(); };
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    qint64 newest = 0;
    for (const Entry &e : m_bookmarks)
        newest = std::max(newest, e.time.toSecsSinceEpoch());

    QString out = QStringLiteral(
        "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n"
        "<!-- This is an automatically generated file.\n"
        "     It will be read and overwritten.\n"
        "     DO NOT EDIT! -->\n"
        "<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=UTF-8\">\n"
        "<TITLE>Bookmarks</TITLE>\n"
        "<H1>Bookmarks</H1>\n"
        "<DL><p>\n");
    out += QStringLiteral("    <DT><H3 ADD_DATE=\"%1\" LAST_MODIFIED=\"%2\" PERSONAL_TOOLBAR_FOLDER=\"true\">%3</H3>\n"
                          "    <DL><p>\n")
               .arg(QString::number(m_bookmarks.isEmpty() ? now : m_bookmarks.first().time.toSecsSinceEpoch()),
                    QString::number(newest ? newest : now), esc(tr("Barra de marcadores")));
    for (const Entry &e : m_bookmarks) {
        const QString icon = e.icon.isEmpty() ? icons.value(e.url) : e.icon;
        out += QStringLiteral("        <DT><A HREF=\"%1\" ADD_DATE=\"%2\"%3>%4</A>\n")
                   .arg(esc(QString::fromUtf8(e.url.toEncoded())), QString::number(e.time.toSecsSinceEpoch()),
                        icon.isEmpty() ? QString() : QStringLiteral(" ICON=\"") + icon + QLatin1Char('"'),
                        esc(e.title));
    }
    out += QStringLiteral("    </DL><p>\n</DL><p>\n");

    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(out.toUtf8());
    return f.commit();
}
