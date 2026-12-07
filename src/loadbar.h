#pragma once

#include <QTimer>
#include <QWidget>

// Thin progress bar along the top edge of the page (like Chrome or Safari).
// Moves smoothly toward the real progress and, while the server is slow to respond, keeps
// creeping forward so it's clear the browser is working.
class LoadBar : public QWidget
{
public:
    explicit LoadBar(QWidget *parent);

    // loading = true: shown (or kept) with the given progress (0-100).
    // loading = false: completes and disappears.
    void setState(bool loading, int progress);
    // Hides the bar immediately (e.g. when switching tabs).
    void reset();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void step();

    QTimer m_timer;     // only active while the bar is visible
    double m_shown = 0; // what is painted, 0-1
    double m_target = 0;
    double m_opacity = 1;
    bool m_loading = false;
};
