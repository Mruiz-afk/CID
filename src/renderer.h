#pragma once

// CID in Chromium's other processes (renderers, GPU, network…): no Qt here.
//  - Registers the cid: scheme, as every process must.
//  - In renderers, element hiding: runs cosmetic.js in each page's main frame before
//    the page's scripts, and carries its questions to the browser process and the
//    answers back (CEF process messages; the browser side is in webview.cpp).

#include "include/cef_app.h"

CefRefPtr<CefApp> newSubprocessApp();

// Process message names: question from the page (string: JSON, int: the page, as the
// renderer numbers them) and answer to it (string: CSS, bool: no more questions,
// string: the host it is for, int: the page).
inline constexpr char kHideQuestion[] = "cid-hide";
inline constexpr char kHideAnswer[] = "cid-hide-css";
