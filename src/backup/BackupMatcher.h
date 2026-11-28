// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Server reconciliation by time (SPEC §8.1.4 layer 4 = Apple §7.18.4 layer 4, unchanged). Pure, so the rules are
// unit-tested. Ported from photos-apple: PhotosBackup/BackupMatcher.swift.

#pragma once

#include "model/Model.h"

#include <QHash>
#include <QString>
#include <QStringList>

#include <optional>
#include <vector>

namespace ncp::backup {

/// A local file that may be uploaded.
struct LocalResource
{
    /// Which rendition of a photo this is; an edit or a RAW is never "the same file" as the plain original.
    enum class Rendition { Original, Edited, Raw };

    /// Unique per local file (`<sourceId>/<relativePath>`).
    QString localIdentifier;
    MediaKind kind = MediaKind::Image;
    /// Capture time (Unix seconds).
    double createdAt = 0;
    QString originalName;
    /// Size of the data that would be uploaded, when known.
    std::optional<qint64> byteSize;
    /// Pixel size with orientation applied.
    std::optional<int> pixelWidth;
    std::optional<int> pixelHeight;
    Rendition rendition = Rendition::Original;
};

/// A media file on the server found by the reconciliation SEARCH.
struct RemoteCandidate
{
    FileId fileId = 0;
    QString path;
    MediaKind kind = MediaKind::Image;
    qint64 size = 0;
    std::optional<double> capturedAt;
    double modifiedAt = 0;
    std::optional<int> width;
    std::optional<int> height;

    QString name() const { return path.section(u'/', -1); }
};

/// Why a file was considered already on the server (`matchedBy`, SPEC §8.1.3; Apple's `filesLedger` is
/// `desktopClient` here).
enum class MatchReason { OwnUpload, DesktopClient, ServerHash, ServerTimeSize, ServerTimeName, ServerDestination, User };
QString toString(MatchReason reason);
std::optional<MatchReason> matchReasonFromString(const QString &text);

struct Match
{
    RemoteCandidate candidate;
    MatchReason reason = MatchReason::ServerTimeSize;
};

namespace BackupMatcher {

/// Seconds of tolerance when comparing capture times.
inline constexpr double tolerance = 1.5;

/// Returns the matching server file and the reason, or nothing when the file must be uploaded.
///
/// A candidate is only considered when it can be the same rendition: an edit is not matched by the original's file, a
/// RAW not by a JPEG/HEIC, and the other way round.
///
/// Rules, in order:
/// 1. same kind, capture second equal (capture time or mtime), same byte size → exact copy (whatever the name says,
///    except across RAW / non-RAW).
/// 2. same kind, capture second equal, and the names agree (`namesAgree`): the same name, or every number of the
///    original's name (`IMG_1234` → `1234`) appears in the server name → Files-app naming. Not when another local file
///    of that second has the same numbers (`isAmbiguousName`): the name cannot tell those apart.
/// 3. same kind, capture second equal, same pixel size, and it is the only candidate on both sides → converted copy
///    (not bursts).
/// 4. capture times differ by whole hours (≤ 14 h), minutes and seconds equal, and the names agree → EXIF read
///    without offset.
std::optional<Match> match(const LocalResource &resource, const std::vector<RemoteCandidate> &candidates,
                           const std::vector<LocalResource> &localSiblings);

/// The server candidates and the local files of one reconciliation batch, prepared once for all of its lookups: the
/// candidates are looked up by their second instead of being compared one by one with every file.
class Index
{
public:
    Index(const std::vector<RemoteCandidate> &candidates, const std::vector<LocalResource> &locals);
    std::optional<Match> match(const LocalResource &resource);
    /// How many candidates and local files the lookups looked at (tests: the work grows with the batch).
    qsizetype examined() const { return m_examined; }

private:
    struct Candidate
    {
        RemoteCandidate value;
        bool isRaw = false;
        bool isEdited = false;
        QString stem;
    };
    struct Local
    {
        LocalResource value;
        bool isRaw = false;
        QString stem;
        QStringList numbers;
    };

    static std::optional<qint64> second(double time);
    static QList<int> positions(const QList<qint64> &keys, const QHash<qint64, QList<int>> &index);
    bool namesAgree(const QString &localStem, const QStringList &localNumbers, const Candidate &candidate) const;
    bool isAmbiguousName(const LocalResource &resource, const QString &stem, const QStringList &numbers, bool raw,
                         const std::vector<const Local *> &siblings) const;

    std::vector<Candidate> m_candidates;
    QHash<qint64, QList<int>> m_candidatesBySecond;
    QHash<qint64, QList<int>> m_candidatesByCaptureSecond;
    std::vector<Local> m_locals;
    QHash<qint64, QList<int>> m_localsBySecond;
    qsizetype m_examined = 0;
};

// Renditions and names (public for tests)
bool isRawName(const QString &name);
bool isRaw(const LocalResource &resource);
/// Apple's `IMG_E1234`, or the ` (edited)` suffix, with any " (2)" conflict counter behind it.
bool isEditedName(const QString &name);
bool sameSecond(const RemoteCandidate &candidate, double time);
/// The digit runs of a file name without its extension: `PXL_20240501_123045123.jpg` → `20240501`, `123045123`.
QStringList numbers(const QString &name);
/// The name without extension, case and the marker of an edited version.
QString stem(const QString &name);
bool namesAgree(const QString &local, const QString &server);
/// The number must appear as a whole digit run (so `123` does not match `1234`).
bool containsNumber(const QString &name, const QString &number);
QString baseName(const QString &name);
QString extension(const QString &name);

} // namespace BackupMatcher

} // namespace ncp::backup
