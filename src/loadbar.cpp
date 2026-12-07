#include "loadbar.h"
#include "bubble.h"

#include <QPainter>

#include <algorithm>

namespace {
constexpr int kFrameMs = 16;
constexpr double kCreepLimit = 0.9; // without word from the server it stops here
}

LoadBar::LoadBar(QWidget *parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setFixedHeight(3);
    hide();
    m_timer.setInterval(kFrameMs);
    connect(&m_timer, &QTimer::timeout, this, &LoadBar::step);
}

void LoadBar::setState(bool loading, int progress)
{
    if (loading && !m_loading) { // a load starts: shown immediately
        m_shown = m_target = 0.08;
        m_opacity = 1;
        show();
        raise();
    }
    m_loading = loading;
    if (!isVisible())
        return;
    m_target = loading ? std::max(m_target, progress / 100.0) : 1.0;
    if (!m_timer.isActive())
        m_timer.start();
}

void LoadBar::reset()
{
    m_timer.stop();
    hide();
    m_loading = false;
    m_shown = m_target = 0;
}

void LoadBar::step()
{
    if (m_loading && m_target < kCreepLimit)
        m_target += (kCreepLimit - m_target) * 0.004; // slow creep while waiting
    m_shown += (m_target - m_shown) * (m_loading ? 0.12 : 0.3);
    if (!m_loading && m_shown > 0.99) {
        m_shown = 1;
        m_opacity -= 0.12; // fade out when done
        if (m_opacity <= 0) {
            m_timer.stop();
            hide();
            m_shown = m_target = 0;
            return;
        }
    }
    update();
}

void LoadBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setOpacity(m_opacity);
    p.fillRect(QRectF(0, 0, width() * m_shown, height()), Bubble::accent);
}
