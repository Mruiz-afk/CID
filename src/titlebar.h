#pragma once

#include <QAbstractButton>
#include <QElapsedTimer>
#include <QPoint>
#include <QTabBar>
#include <QWidget>

#include <functional>

// Fixed-width tabs (narrowing when there are many), middle-click to close and
// clicks on empty area delegated to the title bar (to move the window).
class TabBar : public QTabBar
{
public:
    explicit TabBar(QWidget *parent = nullptr);
    // Called when a tab is dragged out of the bar (index, global position).
    std::function<void(int, QPoint)> onTearOff;

protected:
    QSize tabSizeHint(int index) const override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    bool m_pressedOnTab = false;
};

// Top strip: tabs + window controls. Dragging moves the window and double
// click maximizes it (the window has no system frame).
class TitleBar : public QWidget
{
public:
    explicit TitleBar(QWidget *parent = nullptr);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    QElapsedTimer m_lastPress;
    QPoint m_lastPressPos;
};

// Hand-drawn minimize / maximize / close buttons: same look on all
// systems and icon themes.
class WindowButton : public QAbstractButton
{
public:
    enum Kind { Minimize, Maximize, Restore, Close };
    WindowButton(Kind kind, QWidget *parent = nullptr);
    void setKind(Kind kind);
    QSize sizeHint() const override { return {46, 38}; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    Kind m_kind;
};
