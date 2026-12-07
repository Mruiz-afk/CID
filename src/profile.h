#pragma once

#include "webprofile.h"

#include <QByteArray>

// Normal profile (cookies, cache and history on disk). Created the first time it's requested.
WebProfile *persistentProfile();
// The normal profile if already created, or nullptr.
WebProfile *existingPersistentProfile();
// Forced dark mode on all sites (Settings → Appearance).
bool forceDarkEnabled();
void setForceDark(bool on);
// Hardware acceleration (Settings → System). Without it, DRM videos (Netflix…)
// show when screen sharing on Discord and the like. Applied at startup.
bool hardwareAccelerationSetting();
void setHardwareAcceleration(bool on);
bool hardwareAccelerationActive(); // for this session
void applyHardwareAccelerationAtStartup(QByteArray &chromiumFlags); // in main(), before starting Chromium
// Chrome extensions (Settings → System): tabs in Chromium's Chrome style, which runs
// them, or in its lighter Alloy style, which can't. Applied at startup.
bool chromeStyleSetting();
void setChromeStyle(bool on);
bool chromeStyleActive(); // for this session
void applyChromeStyleAtStartup();
void destroyPersistentProfile();

// New private profile (all in memory). The caller frees it.
WebProfile *createPrivateProfile();

