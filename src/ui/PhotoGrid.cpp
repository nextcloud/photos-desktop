// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PhotoGrid.h"
#include "domain/TileDecode.h"
#include "PhotoGridAccessible.h" // d8-quality

#include "core/CullService.h" // photographer

#include "media/ImagePipeline.h"
#include "media/MemoryTrim.h"

#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QQuickWindow>
#include <QSGImageNode>
#include <QSGRectangleNode>
#include <QSGTexture>
#include <QStyleHints>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
/// The root node owns the textures of tiles, labels and badges (render thread).
class GridRootNode : public QSGNode
{
public:
    ~GridRootNode() override { qDeleteAll(textures); }

    QSGTexture *texture(QQuickWindow *window, const QString &key, const QImage &image, bool atlas)
    {
        auto it = textures.find(key);
        if (it == textures.end()) {
            if (image.isNull())
                return nullptr;
            auto *texture = window->createTextureFromImage(
                image, atlas ? QQuickWindow::TextureCanUseAtlas : QQuickWindow::CreateTextureOptions());
            texture->setFiltering(QSGTexture::Linear);
            texture->setMipmapFiltering(QSGTexture::None);
            it = textures.insert(key, texture);
            const QSize size = texture->textureSize();
            bytes += qint64(size.width()) * size.height() * 4;
        }
        used[key] = frame;
        return *it;
    }

    /// d8-quality: drops the least recently drawn textures beyond `keep` textures or `budget` bytes (SPEC §12: GPU
    /// textures < 512 MB). Was 900 textures whatever their size: at the 1024 px bucket that is up to 2.7 GB.
    void trim(int keep, qint64 budget)
    {
        if (textures.size() <= keep && bytes <= budget)
            return;
        std::vector<std::pair<quint64, QString>> order;
        order.reserve(size_t(textures.size()));
        for (auto it = used.cbegin(); it != used.cend(); ++it)
            order.emplace_back(it.value(), it.key());
        std::sort(order.begin(), order.end());
        for (const auto &[stamp, key] : order) {
            if ((textures.size() <= keep && bytes <= budget) || stamp == frame)
                break;
            if (QSGTexture *texture = textures.take(key)) {
                const QSize size = texture->textureSize();
                bytes -= qint64(size.width()) * size.height() * 4;
                delete texture;
            }
            used.remove(key);
        }
    }

    QHash<QString, QSGTexture *> textures;
    QHash<QString, quint64> used;
    qint64 bytes = 0;
    quint64 frame = 0;

    // memory-perf: the child nodes are reused from frame to frame (updated in place) instead of all deleted and made
    // again: the renderer then keeps its batches and buffers instead of making and freeing them 120 times a second.
    enum class Kind : quint8 { Image, Rectangle };
    std::vector<Kind> kinds; // of the children, in order
    QSGNode *cursor = nullptr;
    size_t index = 0;
    QQuickWindow *window = nullptr;

    void beginFrame(QQuickWindow *w)
    {
        window = w;
        cursor = firstChild();
        index = 0;
    }
    QSGNode *slot(Kind kind)
    {
        if (cursor && index < kinds.size() && kinds[index] == kind) {
            QSGNode *node = cursor;
            cursor = cursor->nextSibling();
            ++index;
            return node;
        }
        dropFrom(); // another kind here: what follows is made again
        QSGNode *node = kind == Kind::Image ? static_cast<QSGNode *>(window->createImageNode())
                                            : static_cast<QSGNode *>(window->createRectangleNode());
        appendChildNode(node);
        kinds.push_back(kind);
        ++index;
        return node;
    }
    QSGImageNode *image(QSGTexture *texture, const QRectF &rect, const QRectF &source = {})
    {
        auto *node = static_cast<QSGImageNode *>(slot(Kind::Image));
        node->setOwnsTexture(false);
        if (node->texture() != texture)
            node->setTexture(texture);
        node->setFiltering(QSGTexture::Linear);
        node->setSourceRect(source.isNull() ? QRectF(QPointF(), texture->textureSize()) : source);
        node->setRect(rect);
        return node;
    }
    QSGRectangleNode *rectangle(const QRectF &rect, const QColor &color)
    {
        auto *node = static_cast<QSGRectangleNode *>(slot(Kind::Rectangle));
        node->setRect(rect);
        node->setColor(color);
        return node;
    }
    /// Deletes the children from the cursor on (the end of a frame, or where the kinds stop matching).
    void dropFrom()
    {
        while (cursor) {
            QSGNode *next = cursor->nextSibling();
            removeChildNode(cursor);
            delete cursor;
            cursor = next;
        }
        kinds.resize(std::min(kinds.size(), index));
    }
};
} // namespace

PhotoGrid::PhotoGrid(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
    setFlag(ItemIsFocusScope, false);
    setActiveFocusOnTab(true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptTouchEvents(false);
    m_singleClickOpens = QGuiApplication::styleHints()->singleClickActivation();
    m_headerFont = QGuiApplication::font();
    m_headerFont.setPointSizeF(m_headerFont.pointSizeF() * 1.15);
    m_headerFont.setWeight(QFont::DemiBold);
    connect(&m_blurHashes, &BlurHashCache::ready, this, &QQuickItem::polish);
    // d8-quality: tiles for screen readers (SPEC §6.5, §11).
    PhotoGridAccessible::install();
    connect(this, &PhotoGrid::currentIndexChanged, this, [this] { PhotoGridAccessible::notifyCurrentChanged(this); });
}

PhotoGrid::~PhotoGrid() = default;

void PhotoGrid::setModel(MediaModel *model)
{
    if (m_model == model)
        return;
    if (m_model)
        disconnect(m_model, nullptr, this, nullptr);
    m_model = model;
    if (m_model) {
        connect(m_model, &MediaModel::itemsReplaced, this, &PhotoGrid::onItemsReplaced);
        connect(m_model, &MediaModel::sessionChanged, this, &PhotoGrid::connectPipeline);
    }
    connectPipeline();
    onItemsReplaced();
    Q_EMIT modelChanged();
}

void PhotoGrid::connectPipeline()
{
    if (m_pipelineConnection)
        disconnect(m_pipelineConnection);
    m_pipelineObject = nullptr;
    if (m_model && m_model->session()) {
        auto *pipeline = m_model->session()->pipeline();
        m_pipelineObject = pipeline;
        m_pipelineConnection = connect(pipeline, &media::ImagePipeline::loaded, this, &PhotoGrid::onImageLoaded);
    }
    // share-offline: badges follow the offline files.
    if (m_offlineConnection)
        disconnect(m_offlineConnection);
    if (m_model && m_model->session())
        m_offlineConnection = connect(m_model->session()->offline(), &core::OfflineFiles::filesChanged, this, [this] { polish(); });
    // photographer: rating and flag badges follow the culling marks.
    if (m_cullConnection)
        disconnect(m_cullConnection);
    if (m_model && m_model->session())
        m_cullConnection = connect(core::CullService::of(m_model->session()), &core::CullService::marksChanged, this, [this] { polish(); });
    polish();
}

void PhotoGrid::onImageLoaded(const QString &, FileId fileId, int)
{
    if (m_visibleFiles.contains(fileId))
        polish();
}

void PhotoGrid::setContentY(qreal y)
{
    if (qFuzzyCompare(m_contentY, y))
        return;
    // memory-perf: how fast it scrolls (smoothed over a few events).
    if (m_scrollClock.isValid()) {
        const qint64 ms = std::max<qint64>(1, m_scrollClock.restart());
        const qreal speed = ms > 250 ? 0 : std::abs(y - m_contentY) * 1000.0 / qreal(ms);
        m_scrollSpeed = 0.7 * m_scrollSpeed + 0.3 * speed;
    } else {
        m_scrollClock.start();
    }
    const bool fast = height() > 0 && m_scrollSpeed > 2 * height();
    if (fast != m_fastScroll && (fast || !m_settleTimer || !m_settleTimer->isActive()))
        m_fastScroll = fast;
    if (!m_settleTimer) {
        m_settleTimer = new QTimer(this);
        m_settleTimer->setSingleShot(true);
        m_settleTimer->setInterval(150);
        connect(m_settleTimer, &QTimer::timeout, this, [this] {
            m_scrollSpeed = 0;
            media::MemoryTrim::soon(); // the decodes scrolling freed
            if (m_fastScroll) {
                m_fastScroll = false;
                polish(); // the tiles in view get their full size
            }
        });
    }
    m_settleTimer->start();
    if (m_fastScroll)
        media::MemoryTrim::soon(); // memory-perf: at most every two seconds, on a worker thread
    m_contentY = y;
    Q_EMIT contentYChanged();
    updateSticky();
    polish();
}

void PhotoGrid::setZoomLevel(int level)
{
    level = std::clamp(level, 0, int(domain::LibraryZoom::tileSizes().size()) - 1);
    if (level == m_zoomLevel)
        return;
    const auto oldGranularity = domain::LibraryZoom::granularity(m_zoomLevel);
    m_zoomLevel = level;
    if (domain::LibraryZoom::granularity(level) != oldGranularity)
        rebuildSections();
    relayout(true);
    Q_EMIT zoomLevelChanged();
}

void PhotoGrid::zoomIn()
{
    setZoomLevel(m_zoomLevel - 1);
}

void PhotoGrid::zoomOut()
{
    setZoomLevel(m_zoomLevel + 1);
}

void PhotoGrid::setSquareTiles(bool value)
{
    if (m_squareTiles == value)
        return;
    m_squareTiles = value;
    Q_EMIT appearanceChanged();
    polish();
}

void PhotoGrid::setSectionHeaders(bool value)
{
    if (m_sectionHeaders == value)
        return;
    m_sectionHeaders = value;
    rebuildSections();
    relayout(true);
    Q_EMIT appearanceChanged();
}

void PhotoGrid::setSpacing(qreal value)
{
    if (qFuzzyCompare(m_spacing, value))
        return;
    m_spacing = value;
    relayout(true);
    Q_EMIT appearanceChanged();
}

void PhotoGrid::setHeaderHeight(qreal value)
{
    if (qFuzzyCompare(m_headerHeight, value))
        return;
    m_headerHeight = value;
    relayout(true);
    Q_EMIT appearanceChanged();
}

void PhotoGrid::setTopMargin(qreal value)
{
    if (qFuzzyCompare(m_topMargin, value))
        return;
    m_topMargin = value;
    relayout(false);
    Q_EMIT appearanceChanged();
}

void PhotoGrid::setSingleClickOpens(bool value)
{
    if (m_singleClickOpens == value)
        return;
    m_singleClickOpens = value;
    Q_EMIT appearanceChanged();
}

int PhotoGrid::currentIndex() const
{
    return m_model ? m_model->indexOf(m_current) : -1;
}

void PhotoGrid::setCurrentIndex(int index)
{
    const FileId id = m_model ? m_model->fileIdAt(index) : 0;
    if (id == m_current)
        return;
    m_current = id;
    Q_EMIT currentIndexChanged();
    polish();
}

QVariantList PhotoGrid::years() const
{
    QVariantList result;
    const double total = std::max(1.0, m_layout.contentHeight());
    for (const auto &year : domain::Timeline::years(m_months)) {
        const QRectF rect = m_layout.rectForItem(year.firstIndex);
        result.append(QVariantMap{{u"year"_s, year.year}, {u"fraction"_s, rect.top() / total}});
    }
    return result;
}

void PhotoGrid::onItemsReplaced()
{
    // Keep the item at the top where it is when rows arrive (sync) or change.
    FileId anchor = 0;
    double anchorOffset = 0;
    if (m_items && !m_items->empty() && m_contentY > m_topMargin) {
        const auto range = m_layout.itemsIn(viewportTop(), viewportTop() + 1);
        if (range.count() > 0) {
            anchor = (*m_items)[size_t(range.lower)].fileId;
            anchorOffset = m_layout.rectForItem(range.lower).top() - viewportTop();
        }
    }
    m_items = m_model ? m_model->items() : nullptr;
    // Drop selected items that are gone.
    if (m_items && !m_selected.isEmpty()) {
        QSet<FileId> present;
        for (const auto &item : *m_items) {
            if (m_selected.contains(item.fileId))
                present.insert(item.fileId);
        }
        if (present.size() != m_selected.size()) {
            m_selected = present;
            Q_EMIT selectionChanged();
        }
    }
    rebuildSections();
    relayout(false);
    if (anchor && m_model) {
        const int index = m_model->indexOf(anchor);
        if (index >= 0)
            Q_EMIT scrollRequested(m_layout.rectForItem(index).top() - anchorOffset + m_topMargin);
    }
    Q_EMIT currentIndexChanged();
}

void PhotoGrid::rebuildSections()
{
    m_months.clear();
    if (!m_items || m_items->empty())
        return;
    if (!m_sectionHeaders)
        return;
    std::vector<double> stamps;
    stamps.reserve(m_items->size());
    for (const auto &item : *m_items)
        stamps.push_back(item.timestamp);
    m_months = domain::Timeline::group(stamps);
}

void PhotoGrid::relayout(bool keepAnchor)
{
    FileId anchor = 0;
    double anchorOffset = 0;
    if (keepAnchor && m_items && !m_items->empty()) {
        const auto range = m_layout.itemsIn(viewportTop() + height() / 2, viewportTop() + height() / 2 + 1);
        if (range.count() > 0) {
            anchor = (*m_items)[size_t(range.lower)].fileId;
            anchorOffset = m_layout.rectForItem(range.lower).top() - viewportTop();
        }
    }
    const double w = std::max(1.0, width());
    const int columns = domain::LibraryZoom::columns(m_zoomLevel, w);
    std::vector<domain::TimelineSection> sections;
    if (m_sectionHeaders)
        sections = domain::Timeline::sections(m_months, domain::LibraryZoom::granularity(m_zoomLevel));
    const double header = m_sectionHeaders ? m_headerHeight : 0;
    m_layout.update(sections, m_items ? int(m_items->size()) : 0, w, columns, m_spacing, header, m_sectionHeaders);
    Q_EMIT layoutChanged();
    if (anchor && m_model) {
        const int index = m_model->indexOf(anchor);
        if (index >= 0)
            Q_EMIT scrollRequested(std::max(0.0, m_layout.rectForItem(index).top() - anchorOffset + m_topMargin));
    }
    updateSticky();
    polish();
}

void PhotoGrid::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (!qFuzzyCompare(newGeometry.width(), oldGeometry.width()))
        relayout(true);
    else
        polish();
}

void PhotoGrid::updateSticky()
{
    QString title;
    if (m_sectionHeaders && !m_layout.sections().empty() && viewportTop() > 0) {
        const int section = m_layout.sectionAt(viewportTop());
        if (section >= 0) {
            const auto &s = m_layout.sections()[size_t(section)];
            title = s.granularity == domain::Granularity::Year ? domain::HeaderLabel::year(s.year)
                                                                : domain::HeaderLabel::month(s.date);
        }
    }
    if (title != m_stickyTitle) {
        m_stickyTitle = title;
        Q_EMIT stickyChanged();
    }
}

int PhotoGrid::bucket() const
{
    const double dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    return domain::previewBucket(m_layout.cellSize() * std::min(dpr, 2.0));
}

QImage PhotoGrid::labelImage(const QString &text, const QFont &font, const QColor &color, QString *key)
{
    const double dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    *key = u"label:"_s + text + u'|' + font.toString() + u'|' + color.name(QColor::HexArgb) + u'|' + QString::number(dpr);
    auto it = m_labelCache.constFind(*key);
    if (it != m_labelCache.cend())
        return *it;
    const QFontMetricsF metrics(font);
    const QSizeF size(std::ceil(metrics.horizontalAdvance(text)) + 2, std::ceil(metrics.height()) + 2);
    QImage image((size * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setFont(font);
    painter.setPen(color);
    painter.drawText(QPointF(1, 1 + metrics.ascent()), text);
    painter.end();
    if (m_labelCache.size() > 400)
        m_labelCache.clear();
    m_labelCache.insert(*key, image);
    return image;
}

QImage PhotoGrid::badgeImage(const QString &name)
{
    const double dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    const QString key = name + u'|' + QString::number(dpr) + u'|' + m_accentColor.name();
    auto it = m_badgeCache.constFind(key);
    if (it != m_badgeCache.cend())
        return *it;
    QImage image;
    auto canvas = [&](double w, double h) {
        image = QImage(QSize(int(std::ceil(w * dpr)), int(std::ceil(h * dpr))), QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(dpr);
        image.fill(Qt::transparent);
    };
    if (name == u"heart") {
        canvas(18, 18);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath heart;
        heart.moveTo(9, 15.5);
        heart.cubicTo(9, 15.5, 2, 11, 2, 6.5);
        heart.cubicTo(2, 4, 4, 2.5, 6, 2.5);
        heart.cubicTo(7.5, 2.5, 8.5, 3.5, 9, 4.5);
        heart.cubicTo(9.5, 3.5, 10.5, 2.5, 12, 2.5);
        heart.cubicTo(14, 2.5, 16, 4, 16, 6.5);
        heart.cubicTo(16, 11, 9, 15.5, 9, 15.5);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 70));
        p.drawPath(heart.translated(0, 0.7));
        p.setBrush(Qt::white);
        p.drawPath(heart);
    } else if (name == u"check") {
        canvas(24, 24);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(Qt::white, 1.5));
        p.setBrush(m_accentColor);
        p.drawEllipse(QRectF(2, 2, 20, 20));
        QPainterPath tick;
        tick.moveTo(7, 12.5);
        tick.lineTo(10.5, 16);
        tick.lineTo(17, 9);
        p.setPen(QPen(Qt::white, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(tick);
    } else if (name == u"live") {
        // d8-quality: on a dark disc, so the white rings stay visible on bright photos (snow, sky, white walls).
        canvas(18, 18);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 115));
        p.drawEllipse(QRectF(0.5, 0.5, 17, 17));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::white, 1.4, Qt::DotLine));
        p.drawEllipse(QRectF(2.5, 2.5, 13, 13));
        p.setPen(QPen(Qt::white, 1.4));
        p.drawEllipse(QRectF(5.5, 5.5, 7, 7));
        p.setBrush(Qt::white);
        p.drawEllipse(QRectF(7.5, 7.5, 3, 3));
    } else if (name == u"offline") {
        // share-offline: an arrow into a tray in a circle, white with a soft shadow like the other badges.
        canvas(18, 18);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 90));
        p.drawEllipse(QRectF(1, 1.7, 16, 16));
        p.setPen(QPen(Qt::white, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QRectF(1.5, 1.5, 15, 15));
        p.drawLine(QPointF(9, 5), QPointF(9, 11.5));
        QPainterPath arrow;
        arrow.moveTo(6.2, 9.2);
        arrow.lineTo(9, 12);
        arrow.lineTo(11.8, 9.2);
        p.drawPath(arrow);
    } else if (name.startsWith(u"cull:")) {
        // photographer: the flag and the stars in a dark pill (Apple §15.2: top leading corner, stars hidden on small
        // tiles). "cull:<flag>:<rating>:<withStars>".
        const auto parts = name.split(u':');
        const int flag = parts.value(1).toInt();
        const int rating = parts.value(3) == u"1" ? parts.value(2).toInt() : 0;
        QFont font = QGuiApplication::font();
        font.setPointSizeF(font.pointSizeF() * 0.8);
        font.setWeight(QFont::DemiBold);
        const QFontMetricsF metrics(font);
        const QString stars = rating > 0 ? QString(rating, QChar(0x2605)) : QString();
        const double flagWidth = flag ? 14 : 0;
        const double starsWidth = stars.isEmpty() ? 0 : metrics.horizontalAdvance(stars) + (flag ? 3 : 0);
        canvas(flagWidth + starsWidth + 10, 18);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 120));
        p.drawRoundedRect(QRectF(0, 0, image.width() / dpr, 18), 9, 9);
        double x = 5;
        if (flag == 1) {
            p.setBrush(QColor(0x34, 0xc7, 0x59));
            p.drawEllipse(QRectF(x, 2, 14, 14));
            QPainterPath tick;
            tick.moveTo(x + 3.8, 9.2);
            tick.lineTo(x + 6.2, 11.6);
            tick.lineTo(x + 10.4, 6.6);
            p.setPen(QPen(Qt::white, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPath(tick);
        } else if (flag == 2) {
            p.setBrush(QColor(0xff, 0x45, 0x3a));
            p.drawEllipse(QRectF(x, 2, 14, 14));
            p.setPen(QPen(Qt::white, 1.7, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(x + 4.5, 6.5), QPointF(x + 9.5, 11.5));
            p.drawLine(QPointF(x + 9.5, 6.5), QPointF(x + 4.5, 11.5));
        }
        x += flagWidth + (flag ? 3 : 0);
        if (!stars.isEmpty()) {
            p.setFont(font);
            p.setPen(QColor(0xff, 0xcc, 0x00));
            p.drawText(QPointF(x, 9 + (metrics.ascent() - metrics.descent()) / 2), stars);
        }
    } else if (name.startsWith(u"backup-")) {
        // capture: a cloud in a dark disc — slashed (not backed up), with an arrow (uploading), with "!" (failed).
        canvas(20, 20);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(name == u"backup-failed" ? QColor(196, 43, 28, 230) : QColor(0, 0, 0, 120));
        p.drawEllipse(QRectF(1, 1, 18, 18));
        QPainterPath cloud;
        cloud.addEllipse(QRectF(4.6, 8.2, 5.2, 5.2));
        cloud.addEllipse(QRectF(7.2, 5.6, 6.4, 6.4));
        cloud.addEllipse(QRectF(10.6, 8.0, 5.0, 5.0));
        cloud.addRect(QRectF(7.2, 10.4, 6.0, 3.0));
        p.setPen(QPen(Qt::white, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(cloud.simplified());
        if (name == u"backup-none") {
            p.setPen(QPen(QColor(0, 0, 0, 120), 2.6, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(5, 5), QPointF(15, 15));
            p.setPen(QPen(Qt::white, 1.3, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(5, 5), QPointF(15, 15));
        } else if (name == u"backup-uploading") {
            p.setPen(QPen(Qt::white, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawLine(QPointF(10.2, 15.6), QPointF(10.2, 9.8));
            p.drawLine(QPointF(8.4, 11.6), QPointF(10.2, 9.8));
            p.drawLine(QPointF(12.0, 11.6), QPointF(10.2, 9.8));
        } else {
            p.setPen(QPen(Qt::white, 1.4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(10.2, 15.0), QPointF(10.2, 15.1));
        }
    } else if (name.startsWith(u"duration:")) {
        const QString text = name.mid(9);
        QFont font = QGuiApplication::font();
        font.setPointSizeF(font.pointSizeF() * 0.85);
        font.setWeight(QFont::DemiBold);
        const QFontMetricsF metrics(font);
        canvas(metrics.horizontalAdvance(text) + 4, metrics.height() + 3);
        QPainter p(&image);
        p.setRenderHint(QPainter::TextAntialiasing);
        p.setFont(font);
        p.setPen(QColor(0, 0, 0, 110));
        p.drawText(QPointF(2, 2.8 + metrics.ascent()), text);
        p.setPen(Qt::white);
        p.drawText(QPointF(2, 2 + metrics.ascent()), text);
    }
    m_badgeCache.insert(key, image);
    return image;
}

void PhotoGrid::updatePolish()
{
    m_tiles.clear();
    m_labels.clear();
    m_visibleFiles.clear();
    if (!m_items || m_items->empty() || !m_model || !m_model->session() || width() <= 0) {
        update();
        return;
    }
    auto *pipeline = m_model->session()->pipeline();
    const auto *offline = m_model->session()->offline();
    const auto *cull = core::CullService::of(m_model->session()); // photographer
    const double top = viewportTop();
    const double bottom = top + height();
    const int b = bucket();
    // memory-perf: previews are decoded to the tile's size in device pixels (bucketed), not to the bucket's.
    const double dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    const int side = domain::TileDecode::step(m_layout.cellSize() * dpr);
    // memory-perf: scrolling fast, half the size from the bucket that has it.
    const int fastSide = domain::TileDecode::step(m_layout.cellSize() * dpr / 2);
    const int fastBucket = std::min(b, domain::previewBucket(fastSide));
    const auto visible = m_layout.itemsIn(top - 4, bottom + 4);
    // Prefetch one screen above and below.
    const auto prefetch = m_layout.itemsIn(top - height(), bottom + height());

    QSet<QString> keep;
    QHash<FileId, QSize> blurHashesWanted;
    const auto keyFor = [&](const store::GridItem &item) {
        media::ImageKey key;
        key.fileId = item.fileId;
        key.etag = item.etag;
        key.bucket = b;
        key.mimeType = item.mimeType;
        key.hasPreview = item.hasPreview;
        key.path = item.collectionPath;
        key.edit = pipeline->renditionTag(item.fileId); // Editing (D5): edited renditions
        key.side = side;                                // memory-perf
        key.fill = m_squareTiles;
        return key;
    };

    for (int i = visible.lower; i < visible.upper; ++i) {
        const auto &item = (*m_items)[size_t(i)];
        Tile tile;
        tile.rect = m_layout.rectForItem(i).translated(0, -top);
        const auto key = keyFor(item);
        tile.image = pipeline->cached(key, &tile.key); // memory-perf: the key of the decode found (maybe a larger one)
        tile.exact = !tile.image.isNull();
        if (!tile.exact)
            tile.key = key.cacheKey();
        if (!tile.exact && m_fastScroll && fastSide < side) {
            // memory-perf: scrolling fast: the half-size tile, requested instead of the full one.
            auto small = key;
            small.bucket = fastBucket;
            small.side = fastSide;
            QString usedKey;
            const QImage image = pipeline->cached(small, &usedKey);
            if (!image.isNull()) {
                tile.image = image;
                tile.key = usedKey;
            } else {
                pipeline->request(small, 1);
                tile.image = pipeline->bestCached(item.fileId, item.etag, b);
                if (!tile.image.isNull())
                    tile.key = u"best:"_s + QString::number(item.fileId) + u'/' + QString::number(tile.image.width());
            }
            keep.insert(small.cacheKey());
            if (tile.image.isNull()) {
                tile.image = m_blurHashes.image(item.fileId);
                if (!tile.image.isNull())
                    tile.key = u"blur:"_s + QString::number(item.fileId);
                else if (item.fileId > 0 && m_blurHashes.shouldFetch(item.fileId))
                    blurHashesWanted.insert(item.fileId, QSize(item.width, item.height));
            }
        }
        const bool fastTile = !tile.exact && m_fastScroll && fastSide < side;
        if (tile.image.isNull() && !fastTile) {
            tile.image = pipeline->bestCached(item.fileId, item.etag, b);
            if (!tile.image.isNull()) {
                tile.key = u"best:"_s + QString::number(item.fileId) + u'/' + QString::number(tile.image.width());
            } else {
                // The BlurHash while the preview loads.
                tile.image = m_blurHashes.image(item.fileId);
                if (!tile.image.isNull())
                    tile.key = u"blur:"_s + QString::number(item.fileId);
                else if (item.fileId > 0 && m_blurHashes.shouldFetch(item.fileId)) // capture: local items have none
                    blurHashesWanted.insert(item.fileId, QSize(item.width, item.height));
            }
            pipeline->request(key, 1);
        }
        keep.insert(key.cacheKey());
        tile.selected = m_selected.contains(item.fileId);
        tile.current = m_showFocus && hasActiveFocus() && item.fileId == m_current;
        tile.favorite = item.isFavorite;
        tile.live = item.isLivePhoto;
        tile.offline = offline && offline->contains(item.fileId);
        if (cull) { // photographer
            const auto mark = cull->mark(item.fileId);
            tile.cullRating = mark.rating;
            tile.cullFlag = mark.flag == domain::CullFlag::Pick ? 1 : mark.flag == domain::CullFlag::Reject ? 2 : 0;
        }
        tile.backup = item.backup; // capture
        if (item.isVideo && item.duration > 0) {
            const int s = int(std::round(item.duration));
            tile.duration = s >= 3600 ? u"%1:%2:%3"_s.arg(s / 3600).arg((s / 60) % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'))
                                      : u"%1:%2"_s.arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
        } else if (item.isVideo) {
            tile.duration = u"▶"_s;
        }
        tile.width = item.width;
        tile.height = item.height;
        m_visibleFiles.insert(item.fileId, i);
        m_tiles.push_back(std::move(tile));
    }
    for (int i = prefetch.lower; i < prefetch.upper; ++i) {
        if (visible.contains(i))
            continue;
        auto key = keyFor((*m_items)[size_t(i)]);
        if (m_fastScroll && fastSide < side) { // memory-perf: ahead of a fast scroll, the half-size tiles
            key.bucket = fastBucket;
            key.side = fastSide;
        }
        keep.insert(key.cacheKey());
        pipeline->request(key, 0);
    }
    m_blurHashes.fetch(m_model->session()->databasePath(), blurHashesWanted);
    if (visible.lower != m_lastFirstVisible) {
        m_lastFirstVisible = visible.lower;
        pipeline->retainOnly(keep);
    }

    // Section headers.
    if (m_sectionHeaders) {
        const QDate today = QDate::currentDate();
        for (const auto &header : m_layout.headersIn(top, bottom)) {
            const auto &section = m_layout.sections()[size_t(header.section)];
            QString title, subtitle;
            switch (section.granularity) {
            case domain::Granularity::Day:
                title = domain::HeaderLabel::day(section.date, today);
                if (section.startsMonth && section.date.daysTo(today) >= 7)
                    subtitle.clear();
                break;
            case domain::Granularity::Month:
                title = domain::HeaderLabel::month(section.date);
                break;
            case domain::Granularity::Year:
                title = domain::HeaderLabel::year(section.year);
                break;
            }
            QString key;
            const QImage image = labelImage(title, m_headerFont, m_textColor, &key);
            const double labelHeight = image.height() / image.devicePixelRatio();
            const QRectF rect(4, header.y - top + (header.height - labelHeight) / 2 + 2,
                              image.width() / image.devicePixelRatio(), labelHeight);
            m_labels.push_back({rect, key, image});
        }
    }
    // Rubber band in viewport coordinates.
    m_band = m_banding ? QRectF(m_bandStart, m_bandEnd).normalized().translated(0, -top) : QRectF();
    update();
}

QSGNode *PhotoGrid::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    auto *root = static_cast<GridRootNode *>(old);
    if (!root)
        root = new GridRootNode;
    ++root->frame;
    QQuickWindow *win = window();
    if (!win) {
        root->beginFrame(nullptr);
        root->dropFrom();
        return root;
    }
    // memory-perf: the child nodes are updated in place (textures are kept in the root's cache).
    root->beginFrame(win);
    const QRectF clip(0, 0, width(), height());

    for (const auto &tile : m_tiles) {
        if (!tile.rect.intersects(clip))
            continue;
        if (tile.image.isNull()) {
            root->rectangle(tile.rect, m_placeholderColor);
        } else if (auto *texture = root->texture(win, tile.key, tile.image, false)) {
            const QSizeF size = texture->textureSize();
            if (m_squareTiles) {
                // Centre crop to a square.
                const double side = std::min(size.width(), size.height());
                root->image(texture, tile.rect, QRectF((size.width() - side) / 2, (size.height() - side) / 2, side, side));
            } else {
                // Fit the whole photo into its square cell (letterboxed, as Apple Photos' aspect grid).
                const double scale = std::min(tile.rect.width() / size.width(), tile.rect.height() / size.height());
                const QSizeF fitted(size.width() * scale, size.height() * scale);
                const QPointF origin(tile.rect.x() + (tile.rect.width() - fitted.width()) / 2,
                                     tile.rect.y() + (tile.rect.height() - fitted.height()) / 2);
                root->image(texture, QRectF(origin, fitted));
            }
        }
        auto addBadge = [&](const QString &name, const QPointF &pos) {
            const QImage image = badgeImage(name);
            if (image.isNull())
                return;
            if (auto *texture = root->texture(win, u"badge:"_s + name + QString::number(image.devicePixelRatio()), image, true))
                root->image(texture, QRectF(pos, image.size() / image.devicePixelRatio()));
        };
        // photographer: rejected tiles are dimmed (Apple §15.2).
        if (tile.cullFlag == 2)
            root->rectangle(tile.rect, QColor(0, 0, 0, 110));
        const bool small = tile.rect.width() < 60;
        const bool culled = tile.cullFlag != 0 || (tile.cullRating > 0 && tile.rect.width() >= 56);
        if (culled) // photographer: flag and stars in the top leading corner
            addBadge(u"cull:%1:%2:%3"_s.arg(tile.cullFlag).arg(tile.cullRating).arg(tile.rect.width() >= 56 ? 1 : 0),
                     tile.rect.topLeft() + QPointF(5, 5));
        if (!small) {
            if (tile.favorite)
                addBadge(u"heart"_s, tile.rect.bottomLeft() + QPointF(5, -22));
            if (!tile.duration.isEmpty()) {
                const QImage image = badgeImage(u"duration:"_s + tile.duration);
                addBadge(u"duration:"_s + tile.duration,
                         tile.rect.bottomRight() - QPointF(image.width() / image.devicePixelRatio() + 5,
                                                           image.height() / image.devicePixelRatio() + 3));
            }
            if (tile.live)
                addBadge(u"live"_s, tile.rect.topLeft() + QPointF(5, culled ? 26 : 5));
            if (tile.offline && !tile.selected)
                addBadge(u"offline"_s, tile.rect.topRight() + QPointF(-23, 5));
            // capture: local photos not backed up yet (SPEC §8.1.5, Apple §21.1.1), top trailing corner.
            if (tile.backup != store::GridItem::Backup::None && !tile.selected) {
                const QString name = tile.backup == store::GridItem::Backup::Uploading ? u"backup-uploading"_s
                                     : tile.backup == store::GridItem::Backup::Failed  ? u"backup-failed"_s
                                                                                       : u"backup-none"_s;
                addBadge(name, tile.rect.topRight() + QPointF(-25, 5));
            }
        }
        if (tile.selected) {
            // Dim slightly, outline in the accent colour, check mark.
            root->rectangle(tile.rect, QColor(255, 255, 255, 50));
            const double w = 3;
            for (const QRectF &edge : {QRectF(tile.rect.left(), tile.rect.top(), tile.rect.width(), w),
                                       QRectF(tile.rect.left(), tile.rect.bottom() - w, tile.rect.width(), w),
                                       QRectF(tile.rect.left(), tile.rect.top(), w, tile.rect.height()),
                                       QRectF(tile.rect.right() - w, tile.rect.top(), w, tile.rect.height())}) {
                root->rectangle(edge, m_accentColor);
            }
            if (!small)
                addBadge(u"check"_s, tile.rect.topRight() + QPointF(-27, 3));
        }
        if (tile.current) {
            QColor ring = m_accentColor;
            ring.setAlpha(220);
            const double w = 2;
            const QRectF r = tile.rect.adjusted(-1, -1, 1, 1);
            for (const QRectF &edge : {QRectF(r.left(), r.top(), r.width(), w), QRectF(r.left(), r.bottom() - w, r.width(), w),
                                       QRectF(r.left(), r.top(), w, r.height()), QRectF(r.right() - w, r.top(), w, r.height())}) {
                root->rectangle(edge, ring);
            }
        }
    }
    for (const auto &label : m_labels) {
        if (auto *texture = root->texture(win, label.key, label.image, true))
            root->image(texture, label.rect);
    }
    if (!m_band.isNull()) {
        QColor fill = m_accentColor;
        fill.setAlpha(45);
        root->rectangle(m_band, fill);
        QColor edge = m_accentColor;
        edge.setAlpha(180);
        for (const QRectF &e : {QRectF(m_band.left(), m_band.top(), m_band.width(), 1),
                                QRectF(m_band.left(), m_band.bottom() - 1, m_band.width(), 1),
                                QRectF(m_band.left(), m_band.top(), 1, m_band.height()),
                                QRectF(m_band.right() - 1, m_band.top(), 1, m_band.height())}) {
            root->rectangle(e, edge);
        }
    }
    root->dropFrom(); // the nodes this frame did not need
    // d8-quality: a byte budget for the textures of one grid. memory-perf: 64 MB (was 160): with tile-sized textures
    // that is still two screens and more at every zoom level; the textures of the frame being drawn always stay.
    root->trim(900, qint64(64) * 1024 * 1024);
    // memory-perf: what the textures take (automation, `memory-stats`).
    m_textureBytes.store(root->bytes, std::memory_order_relaxed);
    m_textureCount.store(int(root->textures.size()), std::memory_order_relaxed);
    return root;
}

QVariantMap PhotoGrid::memoryStats() const
{
    return {{u"textureBytes"_s, qint64(m_textureBytes.load())}, {u"textures"_s, m_textureCount.load()}};
}

void PhotoGrid::releaseResources()
{
    m_labelCache.clear();
    m_badgeCache.clear();
}

void PhotoGrid::itemChange(ItemChange change, const ItemChangeData &value)
{
    if (change == ItemActiveFocusHasChanged || change == ItemDevicePixelRatioHasChanged) {
        if (change == ItemDevicePixelRatioHasChanged) {
            m_labelCache.clear();
            m_badgeCache.clear();
        }
        polish();
    }
    QQuickItem::itemChange(change, value);
}

// MARK: - Geometry helpers

qreal PhotoGrid::yForIndex(int index) const
{
    return m_layout.rectForItem(index).top() + m_topMargin;
}

int PhotoGrid::indexAt(qreal x, qreal y) const
{
    return m_layout.itemAt(x, y + viewportTop());
}

std::pair<int, int> PhotoGrid::tileCounts() const
{
    const int exact = int(std::count_if(m_tiles.begin(), m_tiles.end(), [](const Tile &tile) { return tile.exact; }));
    return {int(m_tiles.size()), exact};
}

std::pair<int, int> PhotoGrid::visibleRange() const
{
    if (!m_items || m_items->empty())
        return {0, 0};
    const auto range = m_layout.itemsIn(viewportTop(), viewportTop() + height());
    return {range.lower, range.upper};
}

QRectF PhotoGrid::itemRect(int index) const
{
    return m_layout.rectForItem(index).translated(0, -viewportTop());
}

void PhotoGrid::ensureVisible(int index)
{
    const QRectF rect = m_layout.rectForItem(index);
    if (rect.isNull())
        return;
    const double top = viewportTop();
    const double header = m_sectionHeaders ? m_headerHeight : 0;
    if (rect.top() - header < top)
        Q_EMIT scrollRequested(std::max(0.0, rect.top() - header + m_topMargin - 8));
    else if (rect.bottom() > top + height())
        Q_EMIT scrollRequested(rect.bottom() - height() + m_topMargin + 8);
}

void PhotoGrid::scrollToFraction(double fraction)
{
    Q_EMIT scrollRequested(std::clamp(fraction, 0.0, 1.0) * std::max(0.0, contentHeight() - height()));
}

// MARK: - Selection

QVariantList PhotoGrid::selectedIndices() const
{
    QVariantList result;
    if (!m_model)
        return result;
    QList<int> indices;
    for (const auto id : m_selected) {
        const int index = m_model->indexOf(id);
        if (index >= 0)
            indices.append(index);
    }
    std::sort(indices.begin(), indices.end());
    for (const int i : indices)
        result.append(i);
    return result;
}

QVariantList PhotoGrid::selectedFileIds() const
{
    QVariantList result;
    for (const auto &index : selectedIndices())
        result.append(m_model->fileIdAt(index.toInt()));
    return result;
}

bool PhotoGrid::isSelected(int index) const
{
    return m_model && m_selected.contains(m_model->fileIdAt(index));
}

void PhotoGrid::selectAll()
{
    if (!m_items)
        return;
    m_selected.clear();
    for (const auto &item : *m_items)
        m_selected.insert(item.fileId);
    Q_EMIT selectionChanged();
    polish();
}

void PhotoGrid::clearSelection()
{
    if (m_selected.isEmpty())
        return;
    m_selected.clear();
    Q_EMIT selectionChanged();
    polish();
}

void PhotoGrid::selectIndex(int index, bool extend, bool toggle)
{
    if (!m_model || index < 0)
        return;
    const FileId id = m_model->fileIdAt(index);
    if (extend && m_anchor) {
        const int anchor = m_model->indexOf(m_anchor);
        if (anchor >= 0) {
            if (!toggle)
                m_selected.clear();
            for (int i = std::min(anchor, index); i <= std::max(anchor, index); ++i)
                m_selected.insert(m_model->fileIdAt(i));
        }
    } else if (toggle) {
        if (m_selected.contains(id))
            m_selected.remove(id);
        else
            m_selected.insert(id);
        m_anchor = id;
    } else {
        m_selected = {id};
        m_anchor = id;
    }
    m_current = id;
    Q_EMIT selectionChanged();
    Q_EMIT currentIndexChanged();
    polish();
}

// MARK: - Input

static bool toggleModifier(Qt::KeyboardModifiers modifiers)
{
    // Ctrl on Windows/Linux, ⌘ on the Mac (Qt maps ⌘ to ControlModifier).
    return modifiers & Qt::ControlModifier;
}

void PhotoGrid::mousePressEvent(QMouseEvent *event)
{
    forceActiveFocus(Qt::MouseFocusReason);
    m_showFocus = false;
    // Keep the press: the Flickable must not turn a mouse drag into scrolling (desktop: drag selects).
    setKeepMouseGrab(true);
    const QPointF pos = event->position();
    m_pressIndex = indexAt(pos.x(), pos.y());
    m_pressPos = pos;
    m_pressModifiers = event->modifiers();
    if (event->button() == Qt::RightButton) {
        if (m_pressIndex >= 0 && !isSelected(m_pressIndex))
            selectIndex(m_pressIndex);
        Q_EMIT contextMenuRequested(m_pressIndex, pos.x(), pos.y());
        event->accept();
        return;
    }
    if (m_pressIndex < 0) {
        // Start a rubber band on empty space.
        m_banding = true;
        m_bandStart = m_bandEnd = QPointF(pos.x(), pos.y() + viewportTop());
        m_bandBase = toggleModifier(event->modifiers()) || (event->modifiers() & Qt::ShiftModifier) ? m_selected : QSet<FileId>();
        if (m_bandBase.isEmpty() && !m_selected.isEmpty()) {
            m_selected.clear();
            Q_EMIT selectionChanged();
        }
        polish();
    } else {
        const bool shift = event->modifiers() & Qt::ShiftModifier;
        const bool toggle = toggleModifier(event->modifiers());
        if (shift || toggle || !isSelected(m_pressIndex))
            selectIndex(m_pressIndex, shift, toggle);
    }
    event->accept();
}

void PhotoGrid::mouseMoveEvent(QMouseEvent *event)
{
    // Pressing on a selected photo and moving drags the selection out as files (SPEC §8.7; feat/qt-upload).
    if (!m_banding && m_pressIndex >= 0 && (event->buttons() & Qt::LeftButton) && isSelected(m_pressIndex) &&
        (event->position() - m_pressPos).manhattanLength() >= QGuiApplication::styleHints()->startDragDistance()) {
        m_pressIndex = -1;
        setKeepMouseGrab(false);
        ungrabMouse();
        Q_EMIT dragRequested();
        return;
    }
    if (!m_banding || !m_items)
        return;
    const QPointF pos = event->position();
    m_bandEnd = QPointF(std::clamp(pos.x(), 0.0, width()), pos.y() + viewportTop());
    const QRectF band = QRectF(m_bandStart, m_bandEnd).normalized();
    QSet<FileId> selected = m_bandBase;
    const auto range = m_layout.itemsIn(band.top(), band.bottom());
    for (int i = range.lower; i < range.upper; ++i) {
        if (m_layout.rectForItem(i).intersects(band))
            selected.insert((*m_items)[size_t(i)].fileId);
    }
    if (selected != m_selected) {
        m_selected = selected;
        Q_EMIT selectionChanged();
    }
    // Scroll while dragging near the edges.
    if (pos.y() < 20)
        Q_EMIT scrollRequested(std::max(0.0, m_contentY - 20));
    else if (pos.y() > height() - 20)
        Q_EMIT scrollRequested(std::min(contentHeight() - height(), m_contentY + 20));
    polish();
}

void PhotoGrid::mouseReleaseEvent(QMouseEvent *event)
{
    setKeepMouseGrab(false);
    if (m_banding) {
        m_banding = false;
        polish();
        return;
    }
    const QPointF pos = event->position();
    const int index = indexAt(pos.x(), pos.y());
    if (event->button() == Qt::LeftButton && index >= 0 && index == m_pressIndex) {
        const bool modified = m_pressModifiers & (Qt::ShiftModifier | Qt::ControlModifier);
        if (!modified) {
            // A plain click on one of several selected items selects only it.
            if (m_selected.size() > 1)
                selectIndex(index);
            if (m_singleClickOpens)
                Q_EMIT activated(index);
        }
    }
}

void PhotoGrid::mouseDoubleClickEvent(QMouseEvent *event)
{
    const QPointF pos = event->position();
    const int index = indexAt(pos.x(), pos.y());
    if (event->button() == Qt::LeftButton && index >= 0 && !m_singleClickOpens)
        Q_EMIT activated(index);
}

void PhotoGrid::wheelEvent(QWheelEvent *event)
{
    if (event->modifiers() & Qt::ControlModifier) {
        // Ctrl+wheel (and precision-touchpad pinch on Windows) zooms.
        const int delta = event->angleDelta().y();
        if (delta > 0)
            zoomIn();
        else if (delta < 0)
            zoomOut();
        event->accept();
        return;
    }
    event->ignore(); // the Flickable scrolls
}

void PhotoGrid::moveCurrent(int index, Qt::KeyboardModifiers modifiers)
{
    if (!m_items || m_items->empty())
        return;
    index = std::clamp(index, 0, int(m_items->size()) - 1);
    m_showFocus = true;
    if (modifiers & Qt::ShiftModifier) {
        selectIndex(index, true, false);
    } else if (modifiers & Qt::ControlModifier) {
        m_current = m_model->fileIdAt(index);
        Q_EMIT currentIndexChanged();
    } else {
        selectIndex(index);
    }
    ensureVisible(index);
    polish();
}

void PhotoGrid::keyPressEvent(QKeyEvent *event)
{
    if (!m_items || m_items->empty()) {
        event->ignore();
        return;
    }
    const int current = std::max(0, currentIndex());
    const auto modifiers = event->modifiers();
    const int perPage = std::max(1, int(height() / std::max(1.0, m_layout.cellSize() + m_spacing))) * m_layout.columns();
    switch (event->key()) {
    case Qt::Key_Left:
        moveCurrent(current - 1, modifiers);
        break;
    case Qt::Key_Right:
        moveCurrent(currentIndex() < 0 ? 0 : current + 1, modifiers);
        break;
    case Qt::Key_Up:
        moveCurrent(m_layout.itemAbove(current), modifiers);
        break;
    case Qt::Key_Down:
        moveCurrent(currentIndex() < 0 ? 0 : m_layout.itemBelow(current), modifiers);
        break;
    case Qt::Key_Home:
        moveCurrent(0, modifiers);
        break;
    case Qt::Key_End:
        moveCurrent(int(m_items->size()) - 1, modifiers);
        break;
    case Qt::Key_PageUp:
        moveCurrent(current - perPage, modifiers);
        break;
    case Qt::Key_PageDown:
        moveCurrent(current + perPage, modifiers);
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (currentIndex() >= 0)
            Q_EMIT activated(current);
        break;
    case Qt::Key_Space:
        if (currentIndex() >= 0)
            Q_EMIT quickLookRequested(current);
        break;
    case Qt::Key_Escape:
        if (m_selected.isEmpty()) {
            event->ignore();
            return;
        }
        clearSelection();
        break;
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
        if (!m_selected.isEmpty())
            Q_EMIT deleteRequested();
        break;
    default:
        if (event->matches(QKeySequence::SelectAll)) {
            selectAll();
            break;
        }
        event->ignore();
        return;
    }
    event->accept();
}

} // namespace ncp::ui
