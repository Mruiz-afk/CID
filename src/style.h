#pragma once

#include <QProxyStyle>

// Custom style on top of Fusion: rounded tabs integrated into the title bar and
// pill-shaped address bar. Direct painting (no stylesheets, which are
// slower) using the system palette colors (light or dark).
class CidStyle : public QProxyStyle
{
public:
    CidStyle();

    void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                       const QWidget *widget = nullptr) const override;
    void drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                     const QWidget *widget = nullptr) const override;
    // Context menus (page, text field…) with the look of CID's bubbles.
    using QProxyStyle::polish;
    void polish(QWidget *widget) override;
    int pixelMetric(PixelMetric metric, const QStyleOption *option = nullptr,
                    const QWidget *widget = nullptr) const override;

    // Background color of the tab strip (slightly darker than the navigation bar).
    static QColor stripColor(const QPalette &palette);
};
