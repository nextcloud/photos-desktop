// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PhotoGridAccessible.h"
#include "PhotoGrid.h"

#include <QAccessibleObject>
#include <QCoreApplication>
#include <QDateTime>
#include <QHash>
#include <QLocale>
#include <QPointer>
#include <QQuickWindow>

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {

QRect screenRect(const QQuickItem *item, const QRectF &local)
{
    if (!item || !item->window())
        return {};
    const QPointF topLeft = item->mapToGlobal(local.topLeft());
    return QRect(topLeft.toPoint(), local.size().toSize());
}

class GridInterface;

/// One tile on screen.
class TileInterface : public QAccessibleInterface, public QAccessibleActionInterface
{
public:
    TileInterface(PhotoGrid *grid, FileId fileId)
        : m_grid(grid)
        , m_fileId(fileId)
    {
    }

    int index() const
    {
        if (!m_grid || !m_grid->model())
            return -1;
        if (m_index >= 0 && m_grid->model()->fileIdAt(m_index) == m_fileId)
            return m_index;
        m_index = m_grid->model()->indexOf(m_fileId);
        return m_index;
    }

    bool isValid() const override { return index() >= 0; }
    QObject *object() const override { return nullptr; }
    QWindow *window() const override { return m_grid ? m_grid->window() : nullptr; }
    QList<std::pair<QAccessibleInterface *, QAccessible::Relation>> relations(QAccessible::Relation) const override { return {}; }
    QAccessibleInterface *focusChild() const override { return nullptr; }
    QAccessibleInterface *childAt(int, int) const override { return nullptr; }
    QAccessibleInterface *parent() const override { return m_grid ? QAccessible::queryAccessibleInterface(m_grid.data()) : nullptr; }
    QAccessibleInterface *child(int) const override { return nullptr; }
    int childCount() const override { return 0; }
    int indexOfChild(const QAccessibleInterface *) const override { return -1; }
    QString text(QAccessible::Text t) const override
    {
        if (t == QAccessible::Name)
            return PhotoGridAccessible::tileName(m_grid, index());
        if (t == QAccessible::Description)
            return QCoreApplication::translate("PhotoGridAccessible", "Press Enter to open, Space to select");
        return {};
    }
    void setText(QAccessible::Text, const QString &) override {}
    QRect rect() const override
    {
        const int i = index();
        if (i < 0)
            return {};
        return screenRect(m_grid, m_grid->itemRect(i));
    }
    QAccessible::Role role() const override { return QAccessible::ListItem; }
    QAccessible::State state() const override
    {
        QAccessible::State s;
        const int i = index();
        s.selectable = true;
        s.multiSelectable = true;
        s.focusable = true;
        if (i < 0) {
            s.invalid = true;
            return s;
        }
        s.selected = m_grid->isSelected(i);
        s.focused = m_grid->hasActiveFocus() && m_grid->currentIndex() == i;
        const QRectF r = m_grid->itemRect(i);
        s.offscreen = r.bottom() < 0 || r.top() > m_grid->height();
        return s;
    }
    void *interface_cast(QAccessible::InterfaceType type) override
    {
        return type == QAccessible::ActionInterface ? static_cast<QAccessibleActionInterface *>(this) : nullptr;
    }

    QStringList actionNames() const override { return {pressAction(), setFocusAction(), toggleAction()}; }
    void doAction(const QString &name) override
    {
        const int i = index();
        if (i < 0)
            return;
        if (name == pressAction()) {
            m_grid->setCurrentIndex(i);
            Q_EMIT m_grid->activated(i);
        } else if (name == setFocusAction()) {
            m_grid->forceActiveFocus(Qt::OtherFocusReason);
            m_grid->setCurrentIndex(i);
            m_grid->ensureVisible(i);
        } else if (name == toggleAction()) {
            m_grid->selectIndex(i, false, true);
        }
    }
    QStringList keyBindingsForAction(const QString &name) const override
    {
        if (name == pressAction())
            return {u"Return"_s};
        if (name == toggleAction())
            return {u"Space"_s};
        return {};
    }

private:
    QPointer<PhotoGrid> m_grid;
    FileId m_fileId;
    mutable int m_index = -1;
};

/// The grid: a list of the tiles in view.
class GridInterface : public QAccessibleObject
{
public:
    explicit GridInterface(PhotoGrid *grid)
        : QAccessibleObject(grid)
    {
    }
    ~GridInterface() override { dropTiles({}); }

    PhotoGrid *grid() const { return static_cast<PhotoGrid *>(object()); }

    QWindow *window() const override { return grid()->window(); }
    QAccessibleInterface *parent() const override
    {
        for (QQuickItem *item = grid()->parentItem(); item; item = item->parentItem()) {
            if (auto *iface = QAccessible::queryAccessibleInterface(item))
                return iface;
        }
        return grid()->window() ? QAccessible::queryAccessibleInterface(grid()->window()) : nullptr;
    }
    QList<FileId> visibleFiles() const
    {
        QList<FileId> result;
        const auto *model = grid()->model();
        if (!model)
            return result;
        const auto [lower, upper] = grid()->visibleRange();
        for (int i = lower; i < upper; ++i)
            result.append(model->fileIdAt(i));
        return result;
    }
    QAccessibleInterface *tile(FileId fileId) const
    {
        auto id = m_tiles.value(fileId);
        if (!id) {
            id = QAccessible::registerAccessibleInterface(new TileInterface(grid(), fileId));
            m_tiles.insert(fileId, id);
        }
        return QAccessible::accessibleInterface(id);
    }
    void dropTiles(const QList<FileId> &keep) const
    {
        for (auto it = m_tiles.begin(); it != m_tiles.end();) {
            if (keep.contains(it.key())) {
                ++it;
                continue;
            }
            QAccessible::deleteAccessibleInterface(it.value());
            it = m_tiles.erase(it);
        }
    }
    int childCount() const override
    {
        const auto files = visibleFiles();
        if (m_tiles.size() > files.size() + 200)
            dropTiles(files);
        return int(files.size());
    }
    QAccessibleInterface *child(int index) const override
    {
        const auto files = visibleFiles();
        return index >= 0 && index < files.size() ? tile(files.at(index)) : nullptr;
    }
    int indexOfChild(const QAccessibleInterface *child) const override
    {
        const auto files = visibleFiles();
        for (int i = 0; i < files.size(); ++i)
            if (m_tiles.value(files.at(i)) && QAccessible::accessibleInterface(m_tiles.value(files.at(i))) == child)
                return i;
        return -1;
    }
    QAccessibleInterface *focusChild() const override
    {
        const int current = grid()->currentIndex();
        if (current < 0 || !grid()->model())
            return nullptr;
        return tile(grid()->model()->fileIdAt(current));
    }
    QAccessibleInterface *childAt(int x, int y) const override
    {
        const QPointF local = grid()->mapFromGlobal(QPointF(x, y));
        const int index = grid()->indexAt(local.x(), local.y());
        return index >= 0 && grid()->model() ? tile(grid()->model()->fileIdAt(index)) : nullptr;
    }
    QString text(QAccessible::Text t) const override
    {
        if (t == QAccessible::Name) {
            return QCoreApplication::translate("PhotoGridAccessible", "Photos");
        }
        if (t == QAccessible::Description) {
            const int count = grid()->model() ? grid()->model()->count() : 0;
            return QCoreApplication::translate("PhotoGridAccessible", "%n item(s)", "", count);
        }
        return {};
    }
    QRect rect() const override { return screenRect(grid(), QRectF(0, 0, grid()->width(), grid()->height())); }
    QAccessible::Role role() const override { return QAccessible::List; }
    QAccessible::State state() const override
    {
        QAccessible::State s;
        s.focusable = true;
        s.focused = grid()->hasActiveFocus();
        s.multiSelectable = true;
        s.invisible = !grid()->isVisible();
        return s;
    }

private:
    mutable QHash<FileId, QAccessible::Id> m_tiles;
};

QAccessibleInterface *factory(const QString &, QObject *object)
{
    if (auto *grid = qobject_cast<PhotoGrid *>(object))
        return new GridInterface(grid);
    return nullptr;
}

} // namespace

void PhotoGridAccessible::install()
{
    static const bool installed = [] {
        QAccessible::installFactory(factory);
        return true;
    }();
    Q_UNUSED(installed);
}

void PhotoGridAccessible::notifyCurrentChanged(PhotoGrid *grid)
{
    if (!QAccessible::isActive() || !grid || !grid->hasActiveFocus())
        return;
    auto *gridInterface = QAccessible::queryAccessibleInterface(grid);
    auto *current = gridInterface ? gridInterface->focusChild() : nullptr;
    if (!current)
        return;
    QAccessibleEvent focus(current, QAccessible::Focus);
    QAccessible::updateAccessibility(&focus);
}

QString PhotoGridAccessible::tileName(PhotoGrid *grid, int index)
{
    if (!grid || !grid->model() || index < 0)
        return {};
    const QVariantMap item = grid->model()->get(index);
    QStringList parts;
    parts << (item.value(u"isVideo"_s).toBool() ? QCoreApplication::translate("PhotoGridAccessible", "Video") : item.value(u"isLivePhoto"_s).toBool() ? QCoreApplication::translate("PhotoGridAccessible", "Live Photo") : QCoreApplication::translate("PhotoGridAccessible", "Photo"));
    const double timestamp = item.value(u"timestamp"_s).toDouble();
    if (timestamp > 0)
        parts << QLocale().toString(QDateTime::fromSecsSinceEpoch(qint64(timestamp)).date(), QLocale::LongFormat);
    if (item.value(u"isVideo"_s).toBool() && item.value(u"duration"_s).toDouble() > 0) {
        const int s = int(item.value(u"duration"_s).toDouble() + 0.5);
        parts << QCoreApplication::translate("PhotoGridAccessible", "%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
    }
    if (item.value(u"isFavorite"_s).toBool())
        parts << QCoreApplication::translate("PhotoGridAccessible", "favorite");
    if (grid->isSelected(index))
        parts << QCoreApplication::translate("PhotoGridAccessible", "selected");
    parts << QCoreApplication::translate("PhotoGridAccessible", "%1 of %2").arg(index + 1).arg(grid->model()->count());
    return parts.join(u", "_s);
}

} // namespace ncp::ui
