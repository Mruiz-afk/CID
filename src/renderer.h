#pragma once

// CID in Chromium's other processes (renderers, GPU, network…): no Qt here.
//  - Registers the cid: scheme, as every process must.
//  - In renderers, element hiding: runs cosmetic.js in each page's main frame before
//    the page's scripts, and carries its questions to the browser process and the
//    answers back (CEF process messages; the browser side is in webview.cpp).
//  - In renderers, uBlock's scriptlets: runs those for the site in each document, before
//    the page's scripts (see scriptlets.h).

#include "include/cef_app.h"

CefRefPtr<CefApp> newSubprocessApp();

// Process message names: question from the page (string: JSON, int: the page, as the
// renderer numbers them) and answer to it (string: CSS, bool: no more questions,
// string: the host it is for, int: the page).
inline constexpr char kHideQuestion[] = "cid-hide";
inline constexpr char kHideAnswer[] = "cid-hide-css";

// Linux: a link dragged out of the page. Chromium's own drag ends as soon as it starts
// inside CID's window, so the page reports the gesture itself (string: JSON with
// phase "move", "end" or "cancel", the link and the point in the page, in pixels).
inline constexpr char kLinkDrag[] = "cid-link-drag";

// uBlock's scriptlets (scriptlets.h), for renderers: with each browser (CreateBrowser's and
// OnBeforePopup's extra_info: binary kScriptlets, the pack, absent while the ad blocker is
// off; int kScriptletsVersion) and, when they change, as a message to the page (int: the
// version, binary: the pack, or null). A renderer keeps the newest it gets.
inline constexpr char kScriptlets[] = "cid-scriptlets";
inline constexpr char kScriptletsVersion[] = "cid-scriptlets-version";
