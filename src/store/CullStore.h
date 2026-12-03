// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The photographer's tables and queries on the account database (SPEC-2026-11-27 §7.1 rows §15.2, §15.5, §16.5):
// - ratings and flags as the index has them: the culling system tags (`domain::CullTags`) and their files, which
//   `LabelSync` copies from the server and the outbox's tag operations change at once;
// - culling marks given in the import window, waiting for their files to reach the server (`cullPendingMark`);
// - the fingerprints of "Show Similar" (`similarPrint`) and the EXIF facts of Insights (`insightsExif`), both kept
//   per photo version (ETag) and read again only after the sync saw the photo change.
// Ported from photos-apple: PhotosStore/Queries/CullingStore.swift, InsightsStore.swift; the similarity table is
// this app's own (classic fingerprints instead of Vision feature prints).

#pragma once

#include "AccountStore.h"
#include "domain/Culling.h"
#include "domain/Insights.h"
#include "domain/Similar.h"

#include <QHash>

namespace ncp::store {

/// A culling tag the index knows.
struct CullTag
{
    qint64 id = 0;
    QString name;
    bool isUserVisible = true;
    bool isUserAssignable = true;
    bool canAssign = true;
};

class CullStore
{
public:
    explicit CullStore(AccountStore &store)
        : m_db(store.db())
    {
    }

    /// Schema migration 6 (photographer): `cullPendingMark`, `similarPrint`, `insightsExif`.
    static void createSchema(Database &db);

    // MARK: Ratings and flags

    /// `tag.name COLLATE NOCASE IN (…)` for the names (NOCASE folds ASCII only: all "Pick" and "Rejected" need).
    static std::pair<QString, QList<SqlValue>> nameCondition(const QStringList &names, const QString &column = QStringLiteral("tag.name"));
    /// The condition on `<column>` (a file id) that keeps only the photos of `filter`, for the grid queries; empty for
    /// `All`. The same rules as `CullFilter::matches` (Pick wins over Rejected, the highest rating counts).
    static std::pair<QString, QList<SqlValue>> condition(const domain::CullFilter &filter, const QString &column = QStringLiteral("m.fileId"));

    /// Every rated or flagged file (small: only files someone rated or flagged).
    QHash<FileId, domain::CullMark> marks();
    /// The culling tags each file has now, as named on the server (files without any are missing), with their ids.
    QHash<FileId, QList<std::pair<qint64, QString>>> cullingTags(const QList<FileId> &fileIds);
    /// The culling tags the index knows, by name of their meaning (`CullTags::name`); of two tags of one meaning
    /// (another case) the one with the lower id.
    QHash<QString, CullTag> knownTags();
    /// The indexed photos and videos of a filter, newest first (archived and Live Photo motion parts left out).
    QList<FileId> items(const domain::CullFilter &filter);

    // MARK: Marks from the import window

    struct PendingMark
    {
        QString sourceId;
        QString relativePath;
        domain::CullMark mark;
    };
    void setPendingMark(const QString &sourceId, const QString &relativePath, const domain::CullMark &mark);
    std::vector<PendingMark> pendingMarks();
    /// The server file a device file went to (from the backup ledger, else by its server path in the index).
    std::optional<FileId> uploadedFile(const QString &sourceId, const QString &relativePath);
    void removePendingMark(const QString &sourceId, const QString &relativePath);
    /// Marks older than this many days whose files never arrived are dropped.
    void prunePendingMarks(double olderThan);

    // MARK: Similar photos

    struct PrintRow
    {
        FileId id = 0;
        double date = 0;
        domain::SimilarPrint print;
        bool isFavorite = false;
        qint64 size = 0;
        QString name;
        QString path;
        bool canDelete = true;
    };
    /// Photos of the timeline whose fingerprint is missing or older than their version: (fileId, etag, mime), newest
    /// first, at most `limit`.
    struct Pending
    {
        FileId id = 0;
        QString etag;
        QString mimeType;
        bool hasPreview = true;
    };
    std::vector<Pending> photosWithoutPrint(int limit);
    /// A missing print (`nullopt`) marks a photo that could not be analysed.
    void savePrint(FileId fileId, const QString &etag, const std::optional<domain::SimilarPrint> &print);
    std::optional<domain::SimilarPrint> print(FileId fileId);
    /// Every analysed timeline photo with its print (current versions only), in time order.
    std::vector<PrintRow> prints();
    /// (analysed, all photos of the timeline).
    std::pair<int, int> printProgress();
    /// Removes rows of photos that are no longer in the index.
    void prunePrints();

    // MARK: Insights

    struct ExifPending
    {
        FileId id = 0;
        QString etag;
    };
    /// Library photos (no videos, not archived) without facts for their version, newest first.
    std::vector<ExifPending> photosWithoutExif(int limit);
    /// Facts read from the server; empty facts mark a photo the server returned nothing for.
    void saveExif(FileId fileId, const QString &etag, const domain::ExifFacts &facts);
    std::optional<domain::ExifFacts> exif(FileId fileId);
    /// Every library photo with current facts, with its culling mark.
    std::vector<std::pair<FileId, domain::InsightsRow>> insightsRows();
    /// (read, all library photos).
    std::pair<int, int> exifProgress();
    /// Removes rows of photos that are no longer in the index.
    void pruneExif();

private:
    Database &m_db;
};

} // namespace ncp::store
