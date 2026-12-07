# How CID is built

CID is a Qt application for the window, tabs, toolbar, bubbles and internal pages, with
Chromium (through CEF, the Chromium Embedded Framework) for the pages themselves.

## Processes

- `cid` is also CEF's subprocess: renderer, GPU and utility processes start the same
  program, and `CefExecuteProcess` runs before Qt starts, so they never load Qt.
- On Windows, pages run in Chromium's sandbox through CEF's bootstrap:
  - `cid.exe`: CEF's `bootstrap.exe`, renamed and given CID's icon and name.
  - `cid.dll`: small and Qt-free (`entry_win.cpp`). It runs `CefExecuteProcess` with the
    render-process handler (`renderer.cpp`) and, in the browser process only, loads
    `cid_ui.dll`.
  - `cid_ui.dll`: the Qt application.
- Chromium's message loop runs from Qt (`external_message_pump`, `engine.cpp`).

## Tabs

- Each tab (`WebView`) is a CEF browser created as a native child of a Qt widget.
  Off-screen rendering is avoided: copying frames into Qt costs CPU.
- A tab's browser is created the first time the tab is shown, so tabs restored or
  opened in the background cost nothing until then.
- Hidden tabs are frozen (`Page.setWebLifecycleState`), because in windowed mode
  Chromium keeps rendering a hidden browser.
- CID's page scripts (`youtube.js`, `cosmetic.js` and the translator's `translate.js`)
  go in through each page's DevTools protocol (`Page.addScriptToEvaluateOnNewDocument`),
  some in an isolated world of their own. The render-process handler (`renderer.cpp`)
  applies element hiding in each page.

## Browser style and Chrome extensions

- Tabs are Chrome-style browsers by default, the only ones that run Chrome extensions.
  The setting Settings → System → "Chrome extensions" (`browser/chromeStyle`, applied on
  restart) makes them Alloy-style: about 10% less CPU, no extensions.
- Chromium's own extension system does the work: the Chrome Web Store installs, and
  `chrome://extensions` manages. `Extensions` reads the profile folder to show them in
  the extensions page and the toolbar.
- To Chromium each tab is a window of type "popup", without a toolbar. `extcompat.js`
  makes the `tabs` and `windows` APIs treat those windows as normal ones. CID injects it
  into extension service workers through a browser-wide DevTools connection over a pipe
  (`DevToolsPipe`, `--remote-debugging-pipe`, no open port), and into extension popups.
- An extension's popup (`ExtensionPopup`) is an Alloy-style browser in a bubble. It keeps
  the extension APIs but doesn't take the focus from the tab, so the extension sees that
  tab as the current one.
- Windows Chromium opens by itself, such as the "extension added" bubble or an
  extension's welcome page, reach `GetDefaultClient`. They are hidden and closed, and
  the page they show, if any, opens as a CID tab. `OnChromeCommand` drops Chrome's own
  window and tab commands.
- Once a Chrome-style browser has closed, Chromium sends `WM_CLOSE` to its top-level
  window. To keep CID's window open, a tab's or DevTools' window first moves to a hidden
  window of its own (`park` in `webview.cpp`).

## Requests

- Ad blocking and HTTPS upgrade with the VPN run in `OnBeforeResourceLoad`
  (`interceptor.cpp`) on Chromium's IO thread. `AdBlock` is thread-safe.
- Element hiding: `cosmetic.js`, with the lists' rules for each site.
- `cid:` pages (`cidscheme.h`, `schemejob.cpp`, `startpage.cpp`) are served from Qt
  resources, and their JSON endpoints are answered by `StartPage`.
- The VPN (`vpn.cpp`) is for the browser only: Tor, or wireproxy for WireGuard servers.
  Chromium always uses one fixed proxy, a local SOCKS relay (`relay.cpp`), because it
  doesn't apply live proxy changes reliably. The relay sends each connection straight
  to the site, through the tunnel, or nowhere when the tunnel is down.

## Performance

Benchmark (`tools/bench`): seven sites opened one after another, three rounds, fresh
profiles, on Windows:

| | Load time | Private memory | CPU |
|---|---|---|---|
| Brave | 9.5 s | 1608 MB | 32.5 s |
| CID, with Chrome extensions | 9.0 s | 1179 MB (−27%) | 23.6 s (−27%) |
| CID, extensions turned off | 9.2 s | 1190 MB (−26%) | 20.5 s (−37%) |

The sites are the benchmark's default ones except elpais.com, whose bot protection
answers repeated automated loads with a captcha that never finishes loading.
