#include "titlebar.h"
#include "style.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QStyleHints>
#include <QWindow>

TabBar::TabBar(QWidget *parent)
    : QTabBar(parent)
{
    setDocumentMode(true);
    setTabsClosable(true);
    setMovable(true);
    setExpanding(false);
    setElideMode(Qt::ElideRight);
    setUsesScrollButtons(true);
    setAttribute(Qt::WA_Hover);
    setSelectionBehaviorOnRemove(QTabBar::SelectRightTab);
}

QSize TabBar::tabSizeHint(int index) const
{
    QSize size = QTabBar::tabSizeHint(index);
    // Like Brave/Chrome: up to 240 px, narrower the more tabs there are.
    const int available = window()->width() - 280;
    size.setWidth(qBound(72, available / qMax(1, count()), 240));
    size.setHeight(qMax(size.height(), 38));
    return size;
}

void TabBar::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && tabAt(event->position().toPoint()) < 0) {
        event->ignore(); // empty area: let the title bar handle it
        return;
    }
    m_pressedOnTab = event->button() == Qt::LeftButton;
    QTabBar::mousePressEvent(event);
}

void TabBar::mouseMoveEvent(QMouseEvent *event)
{
    // As in Brave: pulling a tab away from the bar (up or down) detaches it into a window.
    const int y = event->position().toPoint().y();
    if (m_pressedOnTab && onTearOff && (event->buttons() & Qt::LeftButton) && (y < -30 || y > height() + 30)) {
        m_pressedOnTab = false;
        // End QTabBar's internal drag before removing the tab.
        QMouseEvent release(QEvent::MouseButtonRelease, event->position(), event->globalPosition(),
                            Qt::LeftButton, Qt::NoButton, event->modifiers());
        QTabBar::mouseReleaseEvent(&release);
        onTearOff(currentIndex(), event->globalPosition().toPoint());
        return;
    }
    QTabBar::mouseMoveEvent(event);
}

void TabBar::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
        m_pressedOnTab = false;
    if (event->button() == Qt::MiddleButton) {
        const int index = tabAt(event->position().toPoint());
        if (index >= 0) {
            emit tabCloseRequested(index);
            return;
        }
    }
    QTabBar::mouseReleaseEvent(event);
}

TitleBar::TitleBar(QWidget *parent)
    : QWidget(parent)
{
}

void TitleBar::mousePressEvent(QMouseEvent *event)
{
    QWidget *win = window();
    if (event->button() != Qt::LeftButton || !win->windowHandle()) {
        QWidget::mousePressEvent(event);
        return;
    }
    // Double click detected by hand: after startSystemMove() the compositor grabs the mouse
    // and the double-click event doesn't always arrive.
    const QPoint pos = event->globalPosition().toPoint();
    const bool doubleClick = m_lastPress.isValid()
        && m_lastPress.elapsed() < QApplication::styleHints()->mouseDoubleClickInterval()
        && (pos - m_lastPressPos).manhattanLength() < 8;
    m_lastPress.start();
    m_lastPressPos = pos;

    if (doubleClick) {
        m_lastPress.invalidate();
        win->isMaximized() ? win->showNormal() : win->showMaximized();
    } else {
        win->windowHandle()->startSystemMove();
    }
}

void TitleBar::paintEvent(QPaintEvent *)
{
    QPainter(this).fillRect(rect(), CidStyle::stripColor(palette()));
}

WindowButton::WindowButton(Kind kind, QWidget *parent)
    : QAbstractButton(parent)
    , m_kind(kind)
{
    setAttribute(Qt::WA_Hover);
    setFocusPolicy(Qt::NoFocus);
    setFixedSize(sizeHint());
}

void WindowButton::setKind(Kind kind)
{
    m_kind = kind;
    update();
}

void WindowButton::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const bool hover = underMouse();
    QColor fg = palette().color(QPalette::WindowText);
    if (hover) {
        if (m_kind == Close) {
            p.fillRect(rect(), QColor(0xe8, 0x11, 0x23));
            fg = Qt::white;
        } else {
            QColor bg = fg;
            bg.setAlpha(isDown() ? 50 : 28);
            p.fillRect(rect(), bg);
        }
    }
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(fg, 1.1));
    p.setBrush(Qt::NoBrush);
    const QPointF c = QRectF(rect()).center();
    const qreal h = 5; // half the glyph size (10 px)
    switch (m_kind) {
    case Minimize:
        p.drawLine(QPointF(c.x() - h, c.y()), QPointF(c.x() + h, c.y()));
        break;
    case Maximize:
        p.drawRect(QRectF(c.x() - h, c.y() - h, 2 * h, 2 * h));
        break;
    case Restore:
        p.drawRect(QRectF(c.x() - h, c.y() - h + 2, 2 * h - 2, 2 * h - 2));
        p.drawPolyline(QList<QPointF>{{c.x() - h + 2, c.y() - h}, {c.x() + h, c.y() - h}, {c.x() + h, c.y() + h - 2}});
        break;
    case Close:
        p.drawLine(QPointF(c.x() - h, c.y() - h), QPointF(c.x() + h, c.y() + h));
        p.drawLine(QPointF(c.x() - h, c.y() + h), QPointF(c.x() + h, c.y() - h));
        break;
    }
}
