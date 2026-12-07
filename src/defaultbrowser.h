#pragma once

class QWidget;

// System default browser.
//  - Windows: CID registers itself as a browser (in HKCU, for the current user)
//    and Windows Settings opens, because since Windows 10 an app can't make
//    itself the default on its own: the user has to confirm it.
//  - Linux: xdg-settings (the same one Chrome and Firefox use).
//  - Flatpak: not possible from the sandbox; chosen in the system settings.
namespace DefaultBrowser {

enum class Support {
    Direct,         // changed directly (Linux)
    SystemSettings, // must be confirmed in the system settings (Windows)
    None,           // not possible from CID (Flatpak, Linux without xdg-settings)
};

Support support();
bool isDefault();
// Makes CID the default (or opens the system settings to do so).
// Returns false if it couldn't.
bool makeDefault();

// In main(): if CID was already registered (Windows), updates the executable path in
// case CID has moved to another folder.
void refreshRegistration();

// Prompt shown the first time CID opens: «¿Hacer de CID tu navegador predeterminado?».
// Shown only once (whatever the user decides) and never if already default or not possible.
void askOnFirstRun(QWidget *window);

} // namespace DefaultBrowser
