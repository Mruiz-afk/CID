#pragma once

#include <QPoint>
#include <QPointer>
#include <QToolBar>

class QToolButton;

// Bookmarks bar below the address bar. Bookmarks can be dragged
// to reorder them: a line in CID's color marks where they will land.
class BookmarksBar : public QToolBar
{
    Q_OBJECT
public:
    explicit BookmarksBar(QWidget *parent = nullptr);

signals:
    void moved(int from, int to); // to: gap from 0 to the number of bookmarks
    // Ctrl+click or middle click: open in a new tab (foreground with Shift, as in Brave).
    void openInNewTab(QAction *action, bool foreground);

protected:
    void actionEvent(QActionEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    int dropIndex(const QPoint &pos) const;
    void showMarker(int index);
    void startDrag(QToolButton *button);

    QWidget *m_marker;
    QPointer<QToolButton> m_pressed;
    QPoint m_pressPos;
};
