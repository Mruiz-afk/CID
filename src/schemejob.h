#pragma once

#include <QByteArray>
#include <QObject>
#include <QUrl>

#include "include/cef_scheme.h"

#include <functional>

// A request for a cid: URL (see startpage.h), handled on Qt's thread: answer it with
// reply() or fail(), now or later. It is deleted when the request goes away (answered
// or cancelled). Answers are never cached, and any cid: page may read them (theirs is
// an opaque origin).
class SchemeJob : public QObject
{
    Q_OBJECT
public:
    enum Error { UrlNotFound, RequestDenied };

    QUrl requestUrl() const { return m_url; }
    // The page that made the request (empty for the address bar and links).
    QUrl initiator() const { return m_initiator; }

    void reply(const QByteArray &mimeType, const QByteArray &data);
    void fail(Error error);

    // The handler that runs the jobs of a profile; its factory is registered on the
    // profile's request context.
    using Handler = std::function<void(SchemeJob *)>;
    static CefRefPtr<CefSchemeHandlerFactory> factory(Handler handler);

private:
    friend class SchemeResourceHandler;
    SchemeJob() = default;

    QUrl m_url;
    QUrl m_initiator;
    std::function<void(int status, const QByteArray &mime, const QByteArray &data)> m_done;
};
