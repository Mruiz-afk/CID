#pragma once

// The cid: scheme of the internal pages (see startpage.h). It must be registered the
// same way in every process, so this header has no Qt: the Windows entry DLL, which
// runs the subprocesses, uses it too.

#include "include/cef_scheme.h"

inline void registerCidScheme(CefRawPtr<CefSchemeRegistrar> registrar)
{
    // Path syntax (cid:inicio), secure like https. Not "local": Chromium wouldn't allow
    // navigating from it to any site. CORS and fetch() so internal pages can request their
    // data from cid:api/….
    registrar->AddCustomScheme("cid", CEF_SCHEME_OPTION_SECURE | CEF_SCHEME_OPTION_CORS_ENABLED
                                          | CEF_SCHEME_OPTION_FETCH_ENABLED);
}
