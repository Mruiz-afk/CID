#include "bookmarksbar.h"
#include "bubble.h"

#include <QActionEvent>
#include <QApplication>
#include <QDrag>
#include <QMimeData>
#include <QMouseEvent>
#include <QToolButton>

namespace {
const QString kMime = QStringLiteral("application/x-cid-bookmark");
}

BookmarksBar::BookmarksBar(QWidget *parent)
    : QToolBar(parent)
{
    setAcceptDrops(true);
    m_marker = new QWidget(this);
    m_marker->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_marker->setStyleSheet(QStringLiteral("background:%1; border-radius:1px;").arg(Bubble::accent.name()));
    m_marker->hide();
}

void BookmarksBar::actionEvent(QActionEvent *event)
{
    QToolBar::actionEvent(event);
    if (event->type() == QEvent::ActionAdded)
        if (QWidget *button = widgetForAction(event->action()))
            button->installEventFilter(this);
}

bool BookmarksBar::eventFilter(QObject *watched, QEvent *event)
{
    auto *button = qobject_cast<QToolButton *>(watched);
    if (!button)
        return false;
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        auto *e = static_cast<QMouseEvent *>(event);
        if (e->button() == Qt::MiddleButton)
            return true; // opens on release
        if (e->button() == Qt::LeftButton) {
            m_pressed = button;
            m_pressPos = e->position().toPoint();
        }
        break;
    }
    case QEvent::MouseMove: {
        auto *e = static_cast<QMouseEvent *>(event);
        if (m_pressed == button && (e->buttons() & Qt::LeftButton)
            && (e->position().toPoint() - m_pressPos).manhattanLength() >= QApplication::startDragDistance()) {
            startDrag(button);
            return true;
        }
        break;
    }
    case QEvent::MouseButtonRelease: {
        auto *e = static_cast<QMouseEvent *>(event);
        const bool ctrlClick = e->button() == Qt::LeftButton && (e->modifiers() & Qt::ControlModifier);
        m_pressed = nullptr;
        if ((ctrlClick || e->button() == Qt::MiddleButton) && button->rect().contains(e->position().toPoint())
            && button->defaultAction()) {
            button->setDown(false); // without also opening it in this tab
            emit openInNewTab(button->defaultAction(), e->modifiers() & Qt::ShiftModifier);
            return true;
        }
        break;
    }
    default:
        break;
    }
    return false;
}

void BookmarksBar::startDrag(QToolButton *button)
{
    m_pressed = nullptr;
    const int from = actions().indexOf(button->defaultAction());
    if (from < 0)
        return;
    button->setDown(false); // releasing outside must not open the bookmark

    auto *mime = new QMimeData;
    mime->setData(kMime, QByteArray::number(from));
    // Also as a link: so it can be dropped on the tab bar (new tab) or in another program.
    const QUrl url = button->defaultAction()->data().toUrl();
    if (url.isValid()) {
        mime->setUrls({url});
        mime->setText(url.toString());
    }
    auto *drag = new QDrag(button);
    drag->setMimeData(mime);
    const QPixmap image = button->grab();
    drag->setPixmap(image);
    drag->setHotSpot(m_pressPos);
    drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);
}

int BookmarksBar::dropIndex(const QPoint &pos) const
{
    const QList<QAction *> list = actions();
    for (int i = 0; i < list.size(); ++i) {
        const QWidget *w = widgetForAction(list[i]);
        if (w && w->isVisible() && pos.x() < w->geometry().center().x())
            return i;
    }
    return list.size();
}

void BookmarksBar::showMarker(int index)
{
    const QList<QAction *> list = actions();
    if (list.isEmpty())
        return;
    int x;
    QRect ref;
    if (index < list.size()) {
        ref = widgetForAction(list[index])->geometry();
        x = ref.left() - 2;
    } else {
        ref = widgetForAction(list.last())->geometry();
        x = ref.right() + 1;
    }
    m_marker->setGeometry(x, ref.top() + 3, 2, ref.height() - 6);
    m_marker->show();
    m_marker->raise();
}

void BookmarksBar::dragEnterEvent(QDragEnterEvent *event)
{
    dragMoveEvent(event); // QDragEnterEvent is a QDragMoveEvent
}

void BookmarksBar::dragMoveEvent(QDragMoveEvent *event)
{
    if (!event->mimeData()->hasFormat(kMime))
        return;
    event->acceptProposedAction();
    showMarker(dropIndex(event->position().toPoint()));
}

void BookmarksBar::dragLeaveEvent(QDragLeaveEvent *)
{
    m_marker->hide();
}

void BookmarksBar::dropEvent(QDropEvent *event)
{
    m_marker->hide();
    if (!event->mimeData()->hasFormat(kMime))
        return;
    bool ok = false;
    const int from = event->mimeData()->data(kMime).toInt(&ok);
    const int to = dropIndex(event->position().toPoint());
    if (!ok)
        return;
    event->acceptProposedAction();
    // After the drag ends: the bar is rebuilt and deletes the dragged button.
    QMetaObject::invokeMethod(this, [this, from, to] { emit moved(from, to); }, Qt::QueuedConnection);
}
