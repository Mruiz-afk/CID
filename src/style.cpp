#include "style.h"
#include "bubble.h"

#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QStyleFactory>
#include <QStyleOptionTab>
#include <QWidget>

CidStyle::CidStyle()
    : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion")))
{
}

QColor CidStyle::stripColor(const QPalette &palette)
{
    const QColor window = palette.color(QPalette::Window);
    return window.lightness() < 128 ? window.darker(140) : window.darker(112);
}

void CidStyle::drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                            const QWidget *widget) const
{
    switch (element) {
    case PE_FrameTabBarBase:
        return; // no line under the tabs
    case PE_IndicatorTabClose: {
        // Thin "x"; background circle on mouse hover.
        const QRectF r = QRectF(option->rect);
        const QPointF c = r.center();
        QColor fg = option->palette.color(QPalette::WindowText);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        if (option->state & (State_MouseOver | State_Sunken)) {
            QColor bg = fg;
            bg.setAlpha(option->state & State_Sunken ? 60 : 35);
            painter->setPen(Qt::NoPen);
            painter->setBrush(bg);
            painter->drawEllipse(c, 8, 8);
        }
        if (!(option->state & (State_Selected | State_MouseOver)))
            fg.setAlpha(150);
        painter->setPen(QPen(fg, 1.2));
        const qreal h = 3.5;
        painter->drawLine(QPointF(c.x() - h, c.y() - h), QPointF(c.x() + h, c.y() + h));
        painter->drawLine(QPointF(c.x() - h, c.y() + h), QPointF(c.x() + h, c.y() - h));
        painter->restore();
        return;
    }
    case PE_PanelLineEdit:
        if (widget && widget->property("cidPill").toBool()) {
            const QRectF r = QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5);
            const bool focus = option->state & State_HasFocus;
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(focus ? QPen(option->palette.color(QPalette::Highlight), 1.5) : Qt::NoPen);
            painter->setBrush(stripColor(option->palette));
            painter->drawRoundedRect(r, r.height() / 2, r.height() / 2);
            painter->restore();
            return;
        }
        break;
    default:
        break;
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
}

void CidStyle::drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                          const QWidget *widget) const
{
    switch (element) {
    case CE_ToolBar:
        painter->fillRect(option->rect, option->palette.color(QPalette::Window));
        return;
    case CE_TabBarTabLabel:
        if (const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(option)) {
            // Icon as usual; title left-aligned (Fusion centers it).
            QStyleOptionTab iconOnly(*tab);
            iconOnly.text.clear();
            QProxyStyle::drawControl(element, &iconOnly, painter, widget);
            const QRect textRect = proxy()->subElementRect(SE_TabBarTabText, tab, widget);
            const QString text = painter->fontMetrics().elidedText(tab->text, Qt::ElideRight, textRect.width());
            proxy()->drawItemText(painter, textRect, Qt::AlignLeft | Qt::AlignVCenter, tab->palette,
                                  tab->state & State_Enabled, text, QPalette::WindowText);
            return;
        }
        break;
    case CE_TabBarTabShape:
        if (const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(option)) {
            const bool selected = tab->state & State_Selected;
            const bool hover = tab->state & State_MouseOver;
            if (!selected && !hover)
                return;
            const QRectF r = QRectF(tab->rect).adjusted(1, 4, -1, 0);
            const qreal rad = 8;
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(Qt::NoPen);
            if (selected) {
                // Active tab: same color as the navigation bar, joined to it.
                QPainterPath path;
                path.moveTo(r.bottomLeft());
                path.lineTo(r.left(), r.top() + rad);
                path.quadTo(r.topLeft(), QPointF(r.left() + rad, r.top()));
                path.lineTo(r.right() - rad, r.top());
                path.quadTo(r.topRight(), QPointF(r.right(), r.top() + rad));
                path.lineTo(r.bottomRight());
                path.closeSubpath();
                painter->setBrush(tab->palette.color(QPalette::Window));
                painter->drawPath(path);
            } else {
                QColor c = tab->palette.color(QPalette::Window);
                c.setAlpha(110);
                painter->setBrush(c);
                painter->drawRoundedRect(r.adjusted(2, 0, -2, -4), rad, rad);
            }
            painter->restore();
            return;
        }
        break;
    default:
        break;
    }
    QProxyStyle::drawControl(element, option, painter, widget);
}

void CidStyle::polish(QWidget *widget)
{
    QProxyStyle::polish(widget);
    auto *menu = qobject_cast<QMenu *>(widget);
    // The stylesheet re-polishes the menu: only the first time.
    if (!menu || menu->property("cidMenu").toBool())
        return;
    menu->setProperty("cidMenu", true);
    menu->setAttribute(Qt::WA_TranslucentBackground); // truly rounded corners
    menu->setWindowFlag(Qt::FramelessWindowHint);
    menu->setWindowFlag(Qt::NoDropShadowWindowHint);
    const QColor bg = Bubble::background(menu->palette());
    menu->setStyleSheet(QStringLiteral(
        "QMenu{background:%1; border:1px solid rgba(128,128,128,140); border-radius:10px; padding:6px;}"
        "QMenu::item{padding:6px 22px 6px 12px; border-radius:6px; background:transparent;}"
        "QMenu::item:selected{background:rgba(128,128,128,0.18);}"
        "QMenu::item:disabled{color:rgba(150,150,150,0.6);}"
        "QMenu::icon{padding-left:8px;}"
        "QMenu::separator{height:1px; background:rgba(128,128,128,0.35); margin:5px 8px;}"
        "QMenu::right-arrow{width:10px; height:10px;}").arg(bg.name()));
}

int CidStyle::pixelMetric(PixelMetric metric, const QStyleOption *option, const QWidget *widget) const
{
    switch (metric) {
    case PM_TabBarTabShiftVertical:
    case PM_TabBarTabShiftHorizontal:
    case PM_TabBarBaseOverlap:
    case PM_ToolBarFrameWidth:
    case PM_ToolBarHandleExtent:
        return 0;
    case PM_ToolBarItemSpacing:
        return 4;
    case PM_TabCloseIndicatorWidth:
    case PM_TabCloseIndicatorHeight:
        return 18;
    case PM_ToolBarIconSize:
    case PM_SmallIconSize:
        return 16;
    default:
        return QProxyStyle::pixelMetric(metric, option, widget);
    }
}
