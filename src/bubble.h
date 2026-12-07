#pragma once

#include <QColor>
#include <QPointer>
#include <QWidget>

#include <functional>

class QFrame;
class QIcon;
class QLabel;
class QVBoxLayout;

// Bubble below a toolbar button: a panel inside the window (not a separate
// window), with a tip pointing at the button. Never leaves the window and is placed
// the same on Wayland, X11 and Windows. Closes on click outside, on Esc or when the
// window loses focus. It is the base of all CID menus.
class Bubble : public QWidget
{
    Q_OBJECT
public:
    Bubble(QWidget *window, QWidget *anchor, int width);

    void popup();
    QWidget *anchor() const { return m_anchor; }
    int bubbleWidth() const { return m_width; }

    // Shared colors (also for context menus, see CidStyle).
    static const QColor accent;           // the icon's orange-red
    static const QColor error;            // failures (VPN, translation)
    static QColor background(const QPalette &palette);
    static QString rowStyle();            // clickable rows: borderless, highlighted on hover

protected:
    // New content (the old one is deleted later: the call may come from its click).
    QWidget *newContent();
    void place();
    void setBubbleWidth(int width); // content that sizes itself (extension popups)
    // Pieces shared by the bubbles' content.
    static QLabel *smallLabel(const QString &text, QWidget *parent); // smaller, word-wrapped
    enum class Tone { Muted, Accent, Error };
    static QLabel *statusLabel(const QString &text, Tone tone, QWidget *parent); // a smallLabel in that color
    static QFrame *separator(QWidget *parent, const QString &extraStyle = QString());
    static QLabel *checkMark(QWidget *parent); // the ✓ of the current option
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QPointer<QWidget> m_anchor;
    QWidget *m_content = nullptr;
    int m_width;
    int m_arrowX = 0;
};

// Bubble-shaped menu: rows with icon, text and shortcut, separators and titles.
class MenuBubble : public Bubble
{
    Q_OBJECT
public:
    MenuBubble(QWidget *window, QWidget *anchor, int width = 270);

    // current: marked (bold and ✓). On click the menu closes and fn runs.
    void addItem(const QIcon &icon, const QString &text, std::function<void()> fn,
                 const QString &hint = QString(), bool current = false, bool enabled = true);
    void addSeparator();
    void addCaption(const QString &text);

private:
    QVBoxLayout *m_box;
};
