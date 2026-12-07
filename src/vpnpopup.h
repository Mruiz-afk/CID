#pragma once

#include "bubble.h"

// Bubble that opens below the VPN button: switch, status (exit IP and country) and
// list of countries to choose where to exit. It's a panel inside the window (not a
// separate window): it never goes outside it and is placed the same on Wayland, X11 and Windows.
// Closes on click outside or Esc.
class VpnPopup : public Bubble
{
    Q_OBJECT
public:
    // window: the browser window; anchor: the button the tip points at.
    VpnPopup(QWidget *window, QWidget *anchor);

signals:
    void addRequested(); // "Añadir país…" (Add country…): import .conf files

private:
    void rebuild();
};
