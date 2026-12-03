// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The sticker book (Apple §15.8.2, Apple §15.8.2): the stickers made in the app, per account, on this device — a folder
// of transparent PNGs with a JSON list, in the same format as the Apple app's book (`stickers.json`, `<UUID>.png`),
// so a book copied from a Mac or iPhone can be imported as it is. Stickers are not uploaded (as in the Apple app).
//
// Making a sticker: the platform's subject segmentation where there is one (Windows AI, `StickerSegmenter`), else the
// desktop's manual cut-out — lasso shapes and brush strokes that add to or erase from a mask — then a style (Cut-out,
// Outline, Shadow, Comic) on a picture of at most 1024 px. Ported in spirit from photos-apple:
// PhotosCore/StickerBook.swift, PhotosMedia/StickerMaker.swift.

#pragma once

#include <QDateTime>
#include <QImage>
#include <QJsonArray>
#include <QList>
#include <QPolygonF>
#include <QString>
#include <QUuid>

#include <optional>
#include <vector>

namespace ncp::core {

struct Sticker
{
    QUuid id;
    QDateTime createdAt;
    /// The photo it was made from.
    std::optional<qint64> sourceFileId;
    /// The person's name when it belongs to a person's sticker pack.
    QString pack;
    /// `cutout`, `outline`, `shadow`, `comic` (the Apple app's StickerStyle raw values).
    QString style;
    int width = 0;
    int height = 0;

    /// `<UUID>.png`, upper case as Foundation writes it.
    QString fileName() const;
    QJsonObject toJson() const;
    static std::optional<Sticker> fromJson(const QJsonObject &json);
};

/// One step of a manual cut-out, in the photo's unit coordinates (0…1).
struct StickerStroke
{
    enum class Kind { Lasso, Brush, Erase };
    Kind kind = Kind::Lasso;
    QPolygonF points;
    /// Brush width as a share of the photo's short side.
    double width = 0.04;
};

namespace StickerCutout {
/// The mask the strokes draw on a picture of `size` (white = kept).
QImage mask(const QSize &size, const std::vector<StickerStroke> &strokes);
/// The sticker: `photo` through `mask`, cropped to what is kept, in a style, at most `maximumSide` px. Null when the
/// mask keeps nothing.
QImage make(const QImage &photo, const QImage &mask, const QString &style, int maximumSide = 1024);
/// Strokes from JSON: `[{kind: "lasso"|"brush"|"erase", width, points: [[x, y], …]}]`.
std::vector<StickerStroke> strokesFromJson(const QJsonArray &array);
QStringList styles();
} // namespace StickerCutout

/// Subject segmentation by the system (SPEC-2026-11-27 §9): the Windows App SDK's image object extractor on Copilot+
/// PCs. This build has no Windows App SDK, so it is never available and "Make Sticker" uses the manual cut-out
/// everywhere.
namespace StickerSegmenter {
bool isAvailable();
/// Why it is not available, for the UI.
QString unavailableReason();
/// The subject mask of a picture (white = subject); null when segmentation is not available or found nothing.
QImage segment(const QImage &picture);
} // namespace StickerSegmenter

class StickerBook
{
public:
    explicit StickerBook(QString directory);

    QString directory() const { return m_directory; }
    QString path(const Sticker &sticker) const;
    /// Newest first; entries whose file is gone are dropped.
    QList<Sticker> load();
    /// Adds a sticker (newest first) and returns it.
    std::optional<Sticker> add(const QImage &image, std::optional<qint64> source, const QString &pack, const QString &style);
    void remove(const QList<QUuid> &ids);
    /// Imports transparent PNGs, or a sticker book folder of the Apple app (`stickers.json` with its PNGs). Returns how
    /// many stickers were added; files already in the book (same id) are skipped.
    int importPaths(const QStringList &paths);
    /// The names of the people with a sticker pack, in the order their newest sticker was made.
    QStringList packs();

private:
    bool save(const QList<Sticker> &stickers);
    QString listFile() const;
    QString m_directory;
};

} // namespace ncp::core
