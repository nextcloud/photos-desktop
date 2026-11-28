// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CollageModel.h"

#include "CollageImageLoader.h"
#include "CollageImageStore.h"
#include "domain/CollagePrint.h"
#include "media/CollagePdf.h"
#include "net/Uploader.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QLinearGradient>
#include <QLoggingCategory>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

#ifdef NCP_HAVE_PRINTSUPPORT
#include <QPrintDialog>
#include <QPrinter>
#endif

#include <algorithm>
#include <cmath>

Q_LOGGING_CATEGORY(lcCollage, "ncp.collage")

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
constexpr int previewBucket = 1024;
constexpr int exportBucket = 2048;
constexpr int previewLongEdge = 1400;
constexpr int maximumPhotos = 12;

/// A file name that is not taken in `folder`: "Collage 2026-11-28 10.15.03.jpg", then " (2)"…
QString freeName(const QString &folder, const QString &name)
{
    const QFileInfo info(name);
    QString candidate = name;
    for (int number = 2; QFileInfo::exists(QDir(folder).filePath(candidate)); ++number)
        candidate = info.completeBaseName() + u" (" + QString::number(number) + u")." + info.suffix();
    return QDir(folder).filePath(candidate);
}
} // namespace

CollageModel::CollageModel(QObject *parent)
    : QObject(parent)
{
    m_previewTimer.setSingleShot(true);
    m_previewTimer.setInterval(40);
    connect(&m_previewTimer, &QTimer::timeout, this, &CollageModel::renderPreview);
}

CollageModel::~CollageModel()
{
    CollageImageStore::remove(m_previewSource);
}

void CollageModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    CollageImageStore::installFor(this);
    Q_EMIT sessionChanged();
    if (!m_ids.isEmpty())
        setFileIds(fileIds());
}

QVariantList CollageModel::fileIds() const
{
    QVariantList list;
    for (const auto id : m_ids)
        list.append(id);
    return list;
}

void CollageModel::setFileIds(const QVariantList &ids)
{
    QList<qint64> list;
    for (const auto &id : ids) {
        const qint64 value = id.toLongLong();
        if (value > 0 && !list.contains(value))
            list.append(value);
    }
    m_ids = list;
    if (m_session) {
        const auto items = m_session->store().items(list);
        std::vector<MediaItem> photos;
        for (const auto &item : items) {
            if (item.kind == MediaKind::Image)
                photos.push_back(item);
            const int width = item.width.value_or(0);
            const int height = item.height.value_or(0);
            m_aspects.insert(item.fileId, width > 0 && height > 0 ? double(width) / height : 1.0);
        }
        // Videos are left out; more than 12 photos are narrowed down as for a memory.
        if (int(photos.size()) > maximumPhotos) {
            m_ids.clear();
            for (const auto &item : domain::CollagePicker::pick(photos, maximumPhotos))
                m_ids.append(item.fileId);
        } else {
            QSet<qint64> images;
            for (const auto &item : photos)
                images.insert(item.fileId);
            m_ids.removeIf([&](qint64 id) { return !images.contains(id); });
        }
    }
    relayout();
    loadImages();
}

void CollageModel::startFrom(const QVariantList &ids, const QString &title, const QString &subtitle)
{
    m_title = title;
    m_subtitle = subtitle;
    if (m_session) {
        // create-finish: always the picker (a memory or album of a few items may hold videos it leaves out).
        QList<qint64> list;
        for (const auto &id : ids)
            list.append(id.toLongLong());
        QVariantList picked;
        for (const auto &item : domain::CollagePicker::pick(m_session->store().items(list)))
            picked.append(item.fileId);
        if (!picked.isEmpty()) {
            setFileIds(picked);
            return;
        }
    }
    setFileIds(ids);
}

void CollageModel::setStyle(const QString &style)
{
    const auto value = domain::collageStyleFromName(style);
    if (value == m_style)
        return;
    m_style = value;
    relayout();
}

void CollageModel::setFormat(const QString &format)
{
    if (format == m_format)
        return;
    m_format = format;
    relayout();
}

void CollageModel::setTheme(const QString &theme)
{
    if (theme == m_theme)
        return;
    m_theme = theme;
    m_background = lookFor(theme).background;
    relayout();
}

void CollageModel::setSpacing(double value)
{
    value = std::clamp(value, 0.0, 6.0);
    if (qFuzzyCompare(value + 1, m_spacing + 1))
        return;
    m_spacing = value;
    relayout();
}

void CollageModel::setCornerRadius(double value)
{
    value = std::clamp(value, 0.0, 12.0);
    if (qFuzzyCompare(value + 1, m_cornerRadius + 1))
        return;
    m_cornerRadius = value;
    relayout();
}

void CollageModel::setBackground(const QColor &color)
{
    if (color == m_background)
        return;
    m_background = color;
    relayout();
}

void CollageModel::setTitle(const QString &title)
{
    if (title == m_title)
        return;
    m_title = title;
    relayout();
}

void CollageModel::setSubtitle(const QString &subtitle)
{
    if (subtitle == m_subtitle)
        return;
    m_subtitle = subtitle;
    relayout();
}

QSizeF CollageModel::canvasFor(const QString &format)
{
    if (format == u"portrait")
        return {1000, 1250};
    if (format == u"landscape")
        return {1500, 1000};
    if (format == u"story")
        return {1000, 1000 * 16.0 / 9.0};
    return {1000, 1000};
}

double CollageModel::aspect() const
{
    const QSizeF canvas = canvasFor(m_format);
    return canvas.width() / canvas.height();
}

CollageModel::Look CollageModel::lookFor(const QString &theme)
{
    if (theme == u"night")
        return {QColor(u"#15181c"), QColor(u"#ffffff"), QColor(u"#aab2bd"), {}, false};
    if (theme == u"paper")
        return {QColor(u"#f3ead8"), QColor(u"#3b2f22"), QColor(u"#7a6a55"), u"Georgia"_s, true};
    if (theme == u"ocean")
        return {QColor(u"#0082c9"), QColor(u"#ffffff"), QColor(u"#d6ecf8"), {}, false};
    return {QColor(u"#ffffff"), QColor(u"#1d1d1f"), QColor(u"#6e6e73"), {}, false};
}

void CollageModel::relayout()
{
    std::vector<domain::CollagePhoto> photos;
    for (const auto id : std::as_const(m_ids))
        photos.push_back(domain::CollagePhoto::make(id, m_aspects.value(id, 1.0)));
    const QSizeF canvas = canvasFor(m_format);
    const double side = std::min(canvas.width(), canvas.height());
    domain::CollageSpacing spacing;
    spacing.gutter = std::round(side * m_spacing / 100);
    spacing.margin = std::round(side * std::max(m_spacing, 0.5) * 0.04 / 0.015 / 100);
    m_layout = domain::CollageLayouts::layout(m_style, photos, canvas, !m_title.trimmed().isEmpty(), m_seed, spacing);
    m_cells.clear();
    for (const auto &cell : m_layout.cells) {
        m_cells.append(QVariantMap{{u"index"_s, cell.index},
                                   {u"fileId"_s, m_ids.value(cell.index)},
                                   {u"x"_s, cell.frame.x() / canvas.width()},
                                   {u"y"_s, cell.frame.y() / canvas.height()},
                                   {u"w"_s, cell.frame.width() / canvas.width()},
                                   {u"h"_s, cell.frame.height() / canvas.height()},
                                   {u"rotation"_s, cell.rotation}});
    }
    Q_EMIT layoutChanged();
    schedulePreview();
}

int CollageModel::cellAt(double x, double y) const
{
    const QSizeF canvas = m_layout.canvas;
    const QPointF point(x * canvas.width(), y * canvas.height());
    // Prints lie on top of each other: the last drawn wins.
    for (auto it = m_layout.cells.rbegin(); it != m_layout.cells.rend(); ++it) {
        if (it->frame.contains(point))
            return it->index;
    }
    return -1;
}

void CollageModel::swap(int first, int second)
{
    if (first < 0 || second < 0 || first >= m_ids.size() || second >= m_ids.size() || first == second)
        return;
    m_ids.swapItemsAt(first, second);
    relayout();
}

void CollageModel::removeAt(int index)
{
    if (index < 0 || index >= m_ids.size() || m_ids.size() <= 1)
        return;
    m_ids.removeAt(index);
    relayout();
}

void CollageModel::shuffle()
{
    // Prints get another turn; the other layouts another order (the large photo of a magazine stays).
    m_seed = QRandomGenerator::global()->generate64();
    if (m_style != domain::CollageStyle::Prints && m_ids.size() > 1) {
        const int first = m_style == domain::CollageStyle::Magazine ? 1 : 0;
        for (int i = int(m_ids.size()) - 1; i > first; --i)
            m_ids.swapItemsAt(i, first + int(QRandomGenerator::global()->bounded(i - first + 1)));
    }
    relayout();
}

void CollageModel::loadImages()
{
    QList<qint64> missing;
    for (const auto id : std::as_const(m_ids)) {
        if (!m_images.contains(id))
            missing.append(id);
    }
    if (missing.isEmpty() || !m_session) {
        schedulePreview();
        return;
    }
    m_loading = true;
    Q_EMIT previewChanged();
    QPointer<CollageModel> self(this);
    CollageImageLoader::load(m_session, missing, previewBucket, [self](const QHash<qint64, QImage> &images) {
        if (!self)
            return;
        self->m_images.insert(images);
        self->m_loading = false;
        Q_EMIT self->previewChanged();
        self->schedulePreview();
    });
}

void CollageModel::schedulePreview()
{
    m_previewTimer.start();
}

CollageModel::RenderInput CollageModel::input() const
{
    RenderInput input;
    input.layout = m_layout;
    input.images = m_images;
    input.order = m_ids;
    input.look = lookFor(m_theme);
    input.background = m_background;
    const QSizeF canvas = canvasFor(m_format);
    input.cornerRadius = std::min(canvas.width(), canvas.height()) * m_cornerRadius / 100;
    input.title = m_title.trimmed();
    input.subtitle = m_subtitle.trimmed();
    return input;
}

void CollageModel::renderPreview()
{
    const quint64 generation = ++m_renderGeneration;
    auto future = QtConcurrent::run([input = input()] { return render(input, previewLongEdge); });
    future.then(this, [this, generation](const QImage &image) {
        if (generation != m_renderGeneration)
            return;
        m_previewSource = CollageImageStore::put(image, u"collage"_s, m_previewSource);
        Q_EMIT previewChanged();
    });
}

QImage CollageModel::render(const RenderInput &input, int longEdge)
{
    const QSizeF canvas = input.layout.canvas.isEmpty() ? QSizeF(1000, 1000) : input.layout.canvas;
    const double scale = longEdge / std::max(canvas.width(), canvas.height());
    QImage image(QSize(int(std::round(canvas.width() * scale)), int(std::round(canvas.height() * scale))), QImage::Format_RGB32);
    image.fill(input.background);
    QPainter painter(&image);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
    paint(painter, input, QRectF(QPointF(0, 0), QSizeF(image.size())));
    painter.end();
    return image;
}

void CollageModel::paint(QPainter &painter, const RenderInput &input, const QRectF &target)
{
    const QSizeF canvas = input.layout.canvas.isEmpty() ? QSizeF(1000, 1000) : input.layout.canvas;
    painter.save();
    painter.fillRect(target, input.background);
    painter.translate(target.topLeft());
    painter.scale(target.width() / canvas.width(), target.height() / canvas.height());
    painter.setClipRect(QRectF(QPointF(0, 0), canvas));

    auto drawPhoto = [&](const QImage &photo, const QRectF &target, const QRectF &crop, double radius) {
        if (photo.isNull()) {
            painter.fillRect(target, QColor(127, 127, 127, 60));
            return;
        }
        const QRectF source(crop.x() * photo.width(), crop.y() * photo.height(), crop.width() * photo.width(),
                            crop.height() * photo.height());
        painter.save();
        if (radius > 0) {
            QPainterPath path;
            path.addRoundedRect(target, radius, radius);
            painter.setClipPath(path);
        }
        painter.drawImage(target, photo, source);
        painter.restore();
    };

    for (const auto &cell : input.layout.cells) {
        const QImage photo = input.images.value(input.order.value(cell.index));
        if (cell.isPrint) {
            painter.save();
            painter.translate(cell.frame.center());
            painter.rotate(cell.rotation);
            painter.translate(-cell.frame.center());
            // A soft shadow under the print, then the white print and the photo on it.
            for (int i = 4; i >= 1; --i) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(QColor(0, 0, 0, 14));
                painter.drawRoundedRect(cell.frame.translated(0, i * 1.5).adjusted(-i, -i, i, i), 2 + i, 2 + i);
            }
            painter.setBrush(QColor(u"#fbfbf8"));
            painter.drawRect(cell.frame);
            drawPhoto(photo, cell.photoFrame, cell.crop, 0);
            painter.restore();
        } else {
            drawPhoto(photo, cell.photoFrame, cell.crop, input.cornerRadius);
        }
    }

    if (!input.title.isEmpty() && !input.layout.titleFrame.isEmpty()) {
        const QRectF frame = input.layout.titleFrame;
        QColor titleColor = input.look.text;
        QColor subtitleColor = input.look.secondary;
        if (input.layout.titleOverPhoto) {
            QLinearGradient shade(frame.topLeft(), frame.bottomLeft());
            shade.setColorAt(0, QColor(0, 0, 0, 0));
            shade.setColorAt(1, QColor(0, 0, 0, 150));
            painter.save();
            if (input.cornerRadius > 0) {
                QPainterPath path;
                path.addRoundedRect(input.layout.cells.front().photoFrame, input.cornerRadius, input.cornerRadius);
                painter.setClipPath(path);
            }
            painter.fillRect(frame, shade);
            painter.restore();
            titleColor = Qt::white;
            subtitleColor = QColor(255, 255, 255, 210);
        }
        const bool hasSubtitle = !input.subtitle.isEmpty();
        QFont titleFont(input.look.fontFamily.isEmpty() ? QFont().family() : input.look.fontFamily);
        if (input.look.serif)
            titleFont.setStyleHint(QFont::Serif);
        titleFont.setWeight(input.look.serif ? QFont::Normal : QFont::DemiBold);
        titleFont.setPixelSize(std::max(8, int(frame.height() * (hasSubtitle ? 0.36 : 0.44))));
        QFont subtitleFont = titleFont;
        subtitleFont.setWeight(QFont::Normal);
        subtitleFont.setPixelSize(std::max(6, int(frame.height() * 0.2)));
        const double inset = input.layout.titleOverPhoto ? frame.height() * 0.18 : 0;
        const QRectF text = frame.adjusted(inset, 0, -inset, -inset * 0.6);
        const QFontMetricsF titleMetrics(titleFont);
        const QFontMetricsF subtitleMetrics(subtitleFont);
        const double block = titleMetrics.height() + (hasSubtitle ? subtitleMetrics.height() : 0);
        double y = input.layout.titleOverPhoto ? text.bottom() - block : text.center().y() - block / 2;
        const int align = input.layout.titleOverPhoto ? int(Qt::AlignLeft) : int(Qt::AlignHCenter);
        painter.setFont(titleFont);
        painter.setPen(titleColor);
        painter.drawText(QRectF(text.left(), y, text.width(), titleMetrics.height()), align | Qt::AlignVCenter,
                         titleMetrics.elidedText(input.title, Qt::ElideRight, text.width()));
        y += titleMetrics.height();
        if (hasSubtitle) {
            painter.setFont(subtitleFont);
            painter.setPen(subtitleColor);
            painter.drawText(QRectF(text.left(), y, text.width(), subtitleMetrics.height()), align | Qt::AlignVCenter,
                             subtitleMetrics.elidedText(input.subtitle, Qt::ElideRight, text.width()));
        }
    }
    painter.restore();
}

// MARK: create-finish — PDF and printing

QString CollageModel::printSize() const
{
    return domain::CollagePrint::pageLabel(m_format);
}

bool CollageModel::canPrint()
{
#ifdef NCP_HAVE_PRINTSUPPORT
    return true;
#else
    return false;
#endif
}

bool CollageModel::writePdf(const QString &path, const RenderInput &input, const QString &format, const QString &title)
{
    const QSizeF canvas = input.layout.canvas.isEmpty() ? QSizeF(1000, 1000) : input.layout.canvas;
    return media::CollagePdf::write(path, domain::CollagePrint::pageSize(format), title, [&](QPainter &painter, const QRectF &page) {
        paint(painter, input, domain::CollagePrint::placement(canvas, page));
    });
}

void CollageModel::exportPdf(const QUrl &folderUrl)
{
    if (!m_session || m_busy || m_ids.isEmpty())
        return;
    const QString folder = folderUrl.isLocalFile() ? folderUrl.toLocalFile() : folderUrl.toString();
    const QString name = fileName(u"pdf"_s);
    const QString format = m_format;
    const QString title = m_title.trimmed().isEmpty() ? QFileInfo(name).completeBaseName() : m_title.trimmed();
    m_busy = true;
    Q_EMIT busyChanged();
    QPointer<CollageModel> self(this);
    CollageImageLoader::load(m_session, m_ids, exportBucket, [self, folder, name, format, title](const QHash<qint64, QImage> &images) {
        if (!self)
            return;
        RenderInput input = self->input();
        input.images.insert(images);
        QtConcurrent::run([input, folder, name, format, title]() -> QString {
            const QString path = freeName(folder, name);
            return writePdf(path, input, format, title) ? path : QString();
        }).then(self, [self](const QString &path) {
            self->m_busy = false;
            Q_EMIT self->busyChanged();
            if (path.isEmpty())
                Q_EMIT self->failed(tr("The collage couldn't be saved."));
            else
                Q_EMIT self->exported(path);
        });
    });
}

void CollageModel::print()
{
#ifdef NCP_HAVE_PRINTSUPPORT
    if (!m_session || m_busy || m_ids.isEmpty())
        return;
    auto printer = std::make_shared<QPrinter>(QPrinter::HighResolution);
    printer->setDocName(m_title.trimmed().isEmpty() ? QFileInfo(fileName(u"pdf"_s)).completeBaseName() : m_title.trimmed());
    // The print size of the format as the paper offered first; the dialog may change it.
    printer->setPageSize(QPageSize(domain::CollagePrint::pageSize(m_format), QPageSize::Point, QString(), QPageSize::FuzzyMatch));
    printer->setPageMargins(QMarginsF(0, 0, 0, 0), QPageLayout::Point);
    QPrintDialog dialog(printer.get());
    dialog.setWindowTitle(tr("Print Collage"));
    if (dialog.exec() != QDialog::Accepted)
        return;
    m_busy = true;
    Q_EMIT busyChanged();
    QPointer<CollageModel> self(this);
    CollageImageLoader::load(m_session, m_ids, exportBucket, [self, printer](const QHash<qint64, QImage> &images) {
        if (!self)
            return;
        RenderInput input = self->input();
        input.images.insert(images);
        // On the GUI thread: the system's print engines are not all thread-safe.
        QPainter painter;
        bool ok = painter.begin(printer.get());
        if (ok) {
            painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
            const QRectF page = printer->pageLayout().paintRectPixels(printer->resolution());
            const QSizeF canvas = input.layout.canvas.isEmpty() ? QSizeF(1000, 1000) : input.layout.canvas;
            paint(painter, input, domain::CollagePrint::placement(canvas, QRectF(QPointF(0, 0), page.size())));
            ok = painter.end();
        }
        self->m_busy = false;
        Q_EMIT self->busyChanged();
        if (!ok)
            Q_EMIT self->failed(tr("The collage couldn't be printed."));
    });
#endif
}

QString CollageModel::fileName(const QString &extension) const
{
    return QCoreApplication::translate("CollageModel", "Collage %1", "File name of an exported collage; %1 is the date and time")
               .arg(QDateTime::currentDateTime().toString(u"yyyy-MM-dd HH.mm.ss"_s)) +
           u'.' + extension;
}

bool CollageModel::renderToFile(const QString &path, int longEdge)
{
    return render(input(), longEdge).save(path);
}

void CollageModel::exportTo(const QUrl &folderUrl, const QString &imageFormat)
{
    if (!m_session || m_busy || m_ids.isEmpty())
        return;
    const QString folder = folderUrl.isLocalFile() ? folderUrl.toLocalFile() : folderUrl.toString();
    const bool png = imageFormat.compare(u"png"_s, Qt::CaseInsensitive) == 0;
    const QString name = fileName(png ? u"png"_s : u"jpg"_s);
    m_busy = true;
    Q_EMIT busyChanged();
    QPointer<CollageModel> self(this);
    CollageImageLoader::load(m_session, m_ids, exportBucket, [self, folder, name, png](const QHash<qint64, QImage> &images) {
        if (!self)
            return;
        RenderInput input = self->input();
        input.images.insert(images);
        QtConcurrent::run([input, folder, name, png]() -> QString {
            const QString path = freeName(folder, name);
            const QImage image = render(input, 3000);
            return image.save(path, png ? "PNG" : "JPG", png ? -1 : 92) ? path : QString();
        }).then(self, [self](const QString &path) {
            self->m_busy = false;
            Q_EMIT self->busyChanged();
            if (path.isEmpty())
                Q_EMIT self->failed(tr("The collage couldn't be saved."));
            else
                Q_EMIT self->exported(path);
        });
    });
}

void CollageModel::saveToNextcloud()
{
    if (!m_session || m_busy || m_ids.isEmpty())
        return;
    m_busy = true;
    Q_EMIT busyChanged();
    const QString name = fileName(u"jpg"_s);
    const QString folder = m_session->features().userConfig.photosLocation;
    const auto connection = m_session->connection();
    QPointer<CollageModel> self(this);
    CollageImageLoader::load(m_session, m_ids, exportBucket, [self, name, folder, connection](const QHash<qint64, QImage> &images) {
        if (!self)
            return;
        RenderInput input = self->input();
        input.images.insert(images);
        QtConcurrent::run([input, name, folder, connection]() -> std::pair<QString, QString> {
            QTemporaryDir dir;
            const QString local = dir.filePath(u"collage.jpg"_s);
            if (!render(input, 3000).save(local, "JPG", 92))
                return {{}, QCoreApplication::translate("CollageModel", "The collage couldn't be drawn.")};
            try {
                net::Uploader uploader(connection);
                const auto uploaded = uploader.upload(local, folder.isEmpty() ? u"/Photos"_s : folder, name,
                                                      QDateTime::currentSecsSinceEpoch());
                return {uploaded.path, {}};
            } catch (const net::NetworkError &error) {
                return {{}, error.description()};
            }
        }).then(self, [self](const std::pair<QString, QString> &result) {
            self->m_busy = false;
            Q_EMIT self->busyChanged();
            if (result.first.isEmpty()) {
                Q_EMIT self->failed(result.second);
                return;
            }
            if (self->m_session)
                self->m_session->syncNow();
            Q_EMIT self->uploaded(result.first);
        });
    });
}

} // namespace ncp::ui
