#pragma once

#include <QSize>

// Linux: Chromium's page windows are X11 windows inside CID's (Wayland has no way to put
// one program's window inside another's, so on a Wayland desktop both run on XWayland).
// What Windows does with HWNDs in webview.cpp, here with X11 window ids.
namespace X11Window {

bool available(); // Qt runs on X11
unsigned long firstChild(unsigned long window);
void fit(unsigned long window, QSize size); // size in device pixels
void setVisible(unsigned long window, bool visible);
void reparent(unsigned long window, unsigned long parent);

} // namespace X11Window
