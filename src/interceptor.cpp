#include "interceptor.h"
#include "adblock.h"
#include "qtcef.h"
#include "vpn.h"

#include <QHostAddress>
#include <QUrl>

#include "include/cef_resource_request_handler.h"

namespace {

// Local network addresses (router, printer, NAS…): no HTTPS there and they don't use the VPN.
bool isLocalHost(const QString &host)
{
    if (host == QLatin1String("localhost") || host.endsWith(QLatin1String(".local"))
        || host.endsWith(QLatin1String(".localhost")) || !host.contains(QLatin1Char('.')))
        return true;
    const QHostAddress address(host);
    return !address.isNull()
        && (address.isLoopback() || address.isPrivateUse() || address.isLinkLocal() || address.isUniqueLocalUnicast());
}

class Handler : public CefResourceRequestHandler, public CefCookieAccessFilter
{
public:
    CefRefPtr<CefCookieAccessFilter> GetCookieAccessFilter(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
                                                           CefRefPtr<CefRequest>) override
    {
        return this;
    }

    ReturnValue OnBeforeResourceLoad(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest> request,
                                     CefRefPtr<CefCallback> callback) override
    {
        QUrl url = urlFromCef(request->GetURL());

        // With the VPN on, encrypted connections only: on a non-HTTPS page, the Tor exit
        // node (or the VPN server) could read or alter what is shown and sent.
        if (Vpn::isProtecting()) {
            const QString scheme = url.scheme();
            if ((scheme == QLatin1String("http") || scheme == QLatin1String("ws")) && !isLocalHost(url.host())) {
                url.setScheme(scheme == QLatin1String("http") ? QStringLiteral("https") : QStringLiteral("wss"));
                if (url.port() == 80)
                    url.setPort(-1);
                request->SetURL(toCef(url)); // a redirect
                return RV_CONTINUE;
            }
        }

        // The page the user opens is never blocked; what that page loads may be.
        const int type = request->GetResourceType();
        if (type == RT_MAIN_FRAME)
            return RV_CONTINUE;
        const QUrl page = urlFromCef(request->GetFirstPartyForCookies());
        // At start-up, until the lists are loaded (the page itself goes on loading).
        const bool loaded = AdBlock::instance()->whenRulesLoaded([callback, url, page, type] {
            if (AdBlock::instance()->shouldBlock(url, page, type))
                callback->Cancel();
            else
                callback->Continue();
        });
        if (!loaded)
            return RV_CONTINUE_ASYNC;
        return AdBlock::instance()->shouldBlock(url, page, type) ? RV_CANCEL : RV_CONTINUE;
    }

    // With the VPN on, no third-party cookies: trackers can't link what is done over the
    // VPN with what they already knew (each site's own cookies still work).
    bool CanSendCookie(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest> request,
                       const CefCookie &) override
    {
        return allowCookie(request);
    }

    bool CanSaveCookie(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest> request,
                       CefRefPtr<CefResponse>, const CefCookie &) override
    {
        return allowCookie(request);
    }

private:
    static bool allowCookie(CefRefPtr<CefRequest> request)
    {
        return !(Vpn::isProtecting() && thirdParty(request));
    }

    static bool thirdParty(CefRefPtr<CefRequest> request)
    {
        const QUrl page = urlFromCef(request->GetFirstPartyForCookies());
        if (page.isEmpty())
            return false;
        return AdBlock::isThirdParty(urlFromCef(request->GetURL()).host(QUrl::FullyEncoded).toLatin1().toLower(),
                                     page.host(QUrl::FullyEncoded).toLatin1().toLower());
    }

    IMPLEMENT_REFCOUNTING(Handler);
};

} // namespace

RequestInterceptor::RequestInterceptor()
    : m_handler(new Handler)
{
}

CefRefPtr<CefResourceRequestHandler> RequestInterceptor::GetResourceRequestHandler(
    CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest>, bool, bool, const CefString &, bool &)
{
    return m_handler;
}
