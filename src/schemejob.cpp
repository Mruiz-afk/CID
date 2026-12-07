#include "schemejob.h"
#include "qtcef.h"

#include <QCoreApplication>
#include <QPointer>

#include "include/cef_resource_handler.h"

#include <cstring>
#include <mutex>

// Lives on CEF's IO thread; the job it creates lives on Qt's.
class SchemeResourceHandler : public CefResourceHandler
{
public:
    SchemeResourceHandler(SchemeJob::Handler handler, const QUrl &url, const QUrl &initiator)
        : m_handler(std::move(handler))
        , m_url(url)
        , m_initiator(initiator)
    {
    }

    bool Open(CefRefPtr<CefRequest>, bool &handleRequest, CefRefPtr<CefCallback> callback) override
    {
        handleRequest = false; // answered later, through callback
        m_callback = callback;
        CefRefPtr<SchemeResourceHandler> self(this);
        QMetaObject::invokeMethod(qApp, [self] { self->start(); }, Qt::QueuedConnection);
        return true;
    }

    void GetResponseHeaders(CefRefPtr<CefResponse> response, int64_t &length, CefString &) override
    {
        std::lock_guard lock(m_mutex);
        response->SetStatus(m_status);
        response->SetStatusText(m_status == 200 ? "OK" : m_status == 403 ? "Forbidden" : "Not Found");
        response->SetMimeType(m_mime.toStdString());
        response->SetHeaderMap({{"Cache-Control", "no-store"}, {"Access-Control-Allow-Origin", "*"}});
        length = m_data.size();
    }

    bool Read(void *out, int bytesToRead, int &bytesRead, CefRefPtr<CefResourceReadCallback>) override
    {
        std::lock_guard lock(m_mutex);
        const qsizetype left = m_data.size() - m_offset;
        if (left <= 0) {
            bytesRead = 0;
            return false;
        }
        bytesRead = int(std::min<qsizetype>(left, bytesToRead));
        std::memcpy(out, m_data.constData() + m_offset, size_t(bytesRead));
        m_offset += bytesRead;
        return true;
    }

    void Cancel() override
    {
        CefRefPtr<SchemeResourceHandler> self(this);
        QMetaObject::invokeMethod(qApp, [self] {
            if (self->m_job)
                self->m_job->deleteLater();
        }, Qt::QueuedConnection);
    }

private:
    // On Qt's thread.
    void start()
    {
        auto *job = new SchemeJob;
        job->m_url = m_url;
        job->m_initiator = m_initiator;
        CefRefPtr<SchemeResourceHandler> self(this);
        job->m_done = [self](int status, const QByteArray &mime, const QByteArray &data) {
            {
                std::lock_guard lock(self->m_mutex);
                self->m_status = status;
                self->m_mime = mime;
                self->m_data = data;
            }
            self->m_callback->Continue();
        };
        m_job = job;
        m_handler(job);
    }

    SchemeJob::Handler m_handler;
    const QUrl m_url;
    const QUrl m_initiator;
    CefRefPtr<CefCallback> m_callback;
    QPointer<SchemeJob> m_job;

    std::mutex m_mutex;
    int m_status = 404;
    QByteArray m_mime;
    QByteArray m_data;
    qsizetype m_offset = 0;

    IMPLEMENT_REFCOUNTING(SchemeResourceHandler);
};

namespace {

class Factory : public CefSchemeHandlerFactory
{
public:
    explicit Factory(SchemeJob::Handler handler)
        : m_handler(std::move(handler))
    {
    }

    CefRefPtr<CefResourceHandler> Create(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame, const CefString &,
                                         CefRefPtr<CefRequest> request) override
    {
        // A navigation has no initiating page here; a fetch() comes from the frame's page.
        const bool navigation = request->GetResourceType() == RT_MAIN_FRAME || request->GetResourceType() == RT_SUB_FRAME;
        const QUrl initiator = navigation || !frame ? QUrl() : urlFromCef(frame->GetURL());
        return new SchemeResourceHandler(m_handler, urlFromCef(request->GetURL()), initiator);
    }

private:
    SchemeJob::Handler m_handler;
    IMPLEMENT_REFCOUNTING(Factory);
};

} // namespace

void SchemeJob::reply(const QByteArray &mimeType, const QByteArray &data)
{
    if (auto done = std::exchange(m_done, nullptr))
        done(200, mimeType, data);
    deleteLater();
}

void SchemeJob::fail(Error error)
{
    if (auto done = std::exchange(m_done, nullptr))
        done(error == RequestDenied ? 403 : 404, "text/plain", QByteArray());
    deleteLater();
}

CefRefPtr<CefSchemeHandlerFactory> SchemeJob::factory(Handler handler)
{
    return new Factory(std::move(handler));
}
