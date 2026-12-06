// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The photo grid (SPEC §6.4): one QQuickItem that lays out sections from the domain code and draws only the visible
// tiles, headers and badges as scene-graph nodes from a texture cache, so 100 000+ items scroll at the display's rate.
// It sits inside a Flickable (which scrolls it and provides the scroll bar) and follows `contentY`.
// Selection, keyboard navigation and activation follow the platform's conventions.

#pragma once

#include "BlurHashCache.h"
#include "domain/Timeline.h"
#include "MediaModel.h"

#include <QColor>
#include <QElapsedTimer>
#include <QTimer>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QPointer>
#include <QQuickItem>
#include <QSet>

#include <atomic>

namespace ncp::ui {

class PhotoGrid : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::ui::MediaModel *model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(qreal contentY READ contentY WRITE setContentY NOTIFY contentYChanged)
    Q_PROPERTY(qreal contentHeight READ contentHeight NOTIFY layoutChanged)
    Q_PROPERTY(int zoomLevel READ zoomLevel WRITE setZoomLevel NOTIFY zoomLevelChanged)
    Q_PROPERTY(int columns READ columns NOTIFY layoutChanged)
    Q_PROPERTY(bool squareTiles READ squareTiles WRITE setSquareTiles NOTIFY appearanceChanged)
    Q_PROPERTY(bool sectionHeaders READ sectionHeaders WRITE setSectionHeaders NOTIFY appearanceChanged)
    Q_PROPERTY(qreal spacing READ spacing WRITE setSpacing NOTIFY appearanceChanged)
    Q_PROPERTY(qreal headerHeight READ headerHeight WRITE setHeaderHeight NOTIFY appearanceChanged)
    Q_PROPERTY(qreal topMargin READ topMargin WRITE setTopMargin NOTIFY appearanceChanged)
    Q_PROPERTY(QColor textColor MEMBER m_textColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor secondaryTextColor MEMBER m_secondaryTextColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor placeholderColor MEMBER m_placeholderColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor accentColor MEMBER m_accentColor NOTIFY appearanceChanged)
    Q_PROPERTY(QFont headerFont MEMBER m_headerFont NOTIFY appearanceChanged)
    Q_PROPERTY(int currentIndex READ currentIndex WRITE setCurrentIndex NOTIFY currentIndexChanged)
    Q_PROPERTY(int selectionCount READ selectionCount NOTIFY selectionChanged)
    Q_PROPERTY(bool singleClickOpens READ singleClickOpens WRITE setSingleClickOpens NOTIFY appearanceChanged)
    Q_PROPERTY(QString stickyTitle READ stickyTitle NOTIFY stickyChanged)
    Q_PROPERTY(QVariantList years READ years NOTIFY layoutChanged)

public:
    explicit PhotoGrid(QQuickItem *parent = nullptr);
    ~PhotoGrid() override;

    MediaModel *model() const { return m_model; }
    void setModel(MediaModel *model);
    qreal contentY() const { return m_contentY; }
    void setContentY(qreal y);
    qreal contentHeight() const { return m_layout.contentHeight() + m_topMargin + 16; }
    int zoomLevel() const { return m_zoomLevel; }
    void setZoomLevel(int level);
    int columns() const { return m_layout.columns(); }
    bool squareTiles() const { return m_squareTiles; }
    void setSquareTiles(bool value);
    bool sectionHeaders() const { return m_sectionHeaders; }
    void setSectionHeaders(bool value);
    qreal spacing() const { return m_spacing; }
    void setSpacing(qreal value);
    qreal headerHeight() const { return m_headerHeight; }
    void setHeaderHeight(qreal value);
    qreal topMargin() const { return m_topMargin; }
    void setTopMargin(qreal value);
    int currentIndex() const;
    void setCurrentIndex(int index);
    int selectionCount() const { return int(m_selected.size()); }
    bool singleClickOpens() const { return m_singleClickOpens; }
    void setSingleClickOpens(bool value);
    QString stickyTitle() const { return m_stickyTitle; }
    QVariantList years() const;

    Q_INVOKABLE QVariantList selectedIndices() const;
    Q_INVOKABLE QVariantList selectedFileIds() const;
    Q_INVOKABLE bool isSelected(int index) const;
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void selectIndex(int index, bool extend = false, bool toggle = false);
    Q_INVOKABLE qreal yForIndex(int index) const;
    /// The item under a point in this item's coordinates (-1 for none).
    Q_INVOKABLE int indexAt(qreal x, qreal y) const;
    /// Viewport rectangle of an item (for zoom transitions into the viewer).
    Q_INVOKABLE QRectF itemRect(int index) const;
    Q_INVOKABLE void ensureVisible(int index);
    Q_INVOKABLE void zoomIn();
    Q_INVOKABLE void zoomOut();
    Q_INVOKABLE void scrollToFraction(double fraction);
    /// d8-quality: the items in view, [first, last) (accessibility).
    std::pair<int, int> visibleRange() const;
    /// d8-quality: tiles in view and how many of them show their preview (performance probe).
    std::pair<int, int> tileCounts() const;
    /// memory-perf: the bytes and number of the grid's textures (written by the render thread).
    Q_INVOKABLE QVariantMap memoryStats() const;

Q_SIGNALS:
    void modelChanged();
    void contentYChanged();
    void layoutChanged();
    void zoomLevelChanged();
    void appearanceChanged();
    void currentIndexChanged();
    void selectionChanged();
    void stickyChanged();
    /// The grid wants the Flickable at this content position (anchoring, keyboard navigation).
    void scrollRequested(qreal y);
    void activated(int index);
    void quickLookRequested(int index);
    void deleteRequested();
    void contextMenuRequested(int index, qreal x, qreal y);
    /// The selected photos are being dragged out (feat/qt-upload: PhotoDrag starts the drag).
    void dragRequested();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void updatePolish() override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;
    void releaseResources() override;

private:
    struct Tile
    {
        QRectF rect;
        QString key;
        QImage image;
        bool exact = false;
        bool selected = false;
        bool current = false;
        bool favorite = false;
        bool live = false;
        bool offline = false; // share-offline: kept on this computer (SPEC §7.19)
        int cullRating = 0;   // photographer: stars and flag (0 none, 1 pick, 2 rejected), Apple §15.2
        int cullFlag = 0;
        store::GridItem::Backup backup = store::GridItem::Backup::None; // capture: not backed up yet (SPEC §7.17.5)
        QString duration;
        int width = 0, height = 0;
    };
    struct Label
    {
        QRectF rect;
        QString key;
        QImage image;
    };

    void relayout(bool keepAnchor);
    void rebuildSections();
    void onItemsReplaced();
    void onImageLoaded(const QString &key, FileId fileId, int bucket);
    void connectPipeline();
    int bucket() const;
    QImage labelImage(const QString &text, const QFont &font, const QColor &color, QString *key);
    QImage badgeImage(const QString &name);
    void updateSticky();
    void moveCurrent(int index, Qt::KeyboardModifiers modifiers);
    double viewportTop() const { return m_contentY - m_topMargin; }

    QPointer<MediaModel> m_model;
    std::shared_ptr<const MediaModel::Items> m_items;
    std::vector<domain::TimelineMonth> m_months;
    domain::GridLayout m_layout;
    qreal m_contentY = 0;
    int m_zoomLevel = domain::LibraryZoom::defaultLevel();
    bool m_squareTiles = true;
    bool m_sectionHeaders = true;
    qreal m_spacing = 2;
    qreal m_headerHeight = 44;
    qreal m_topMargin = 0;
    QColor m_textColor = Qt::black;
    QColor m_secondaryTextColor = Qt::gray;
    QColor m_placeholderColor = QColor(0, 0, 0, 20);
    QColor m_accentColor = QColor(0x00, 0x82, 0xc9);
    QFont m_headerFont;
    bool m_singleClickOpens = false;

    QSet<FileId> m_selected;
    FileId m_current = 0;
    FileId m_anchor = 0;
    bool m_showFocus = false;
    QString m_stickyTitle;

    // Rubber band
    bool m_banding = false;
    QPointF m_bandStart, m_bandEnd;
    QSet<FileId> m_bandBase;
    int m_pressIndex = -1;
    QPointF m_pressPos; // drag out (feat/qt-upload)
    Qt::KeyboardModifiers m_pressModifiers;

    // Frame for the render thread.
    std::vector<Tile> m_tiles;
    std::vector<Label> m_labels;
    QHash<QString, QImage> m_labelCache;
    QHash<QString, QImage> m_badgeCache;
    QRectF m_band;
    QHash<FileId, int> m_visibleFiles;
    int m_lastFirstVisible = -1;
    QMetaObject::Connection m_pipelineConnection;
    QMetaObject::Connection m_offlineConnection; // share-offline
    QMetaObject::Connection m_cullConnection;    // photographer
    QPointer<QObject> m_pipelineObject;
    // core-finish: BlurHash placeholders while previews load.
    BlurHashCache m_blurHashes;
    // memory-perf: while the grid scrolls fast (more than two screens a second) tiles are decoded and uploaded at half
    // their size from the smaller bucket; when it slows down they get their full size. Most of the memory scrolling
    // takes is the graphics driver's for textures made and freed; a quarter of the bytes is a quarter of that.
    QElapsedTimer m_scrollClock;
    qreal m_scrollSpeed = 0; // px/s, smoothed
    bool m_fastScroll = false;
    QTimer *m_settleTimer = nullptr;
    std::atomic<qint64> m_textureBytes{0};
    std::atomic<int> m_textureCount{0};
};

} // namespace ncp::ui
