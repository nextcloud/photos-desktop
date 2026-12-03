// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosBackup/BackupMatcher.swift.

#include "BackupMatcher.h"
#include "BackupNaming.h"

#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::backup {

namespace {
const QList<std::pair<MatchReason, QString>> &reasonNames()
{
    static const QList<std::pair<MatchReason, QString>> names{{MatchReason::OwnUpload, u"ownUpload"_s},
                                                              {MatchReason::DesktopClient, u"desktopClient"_s},
                                                              {MatchReason::ServerHash, u"serverHash"_s},
                                                              {MatchReason::ServerTimeSize, u"serverTimeSize"_s},
                                                              {MatchReason::ServerTimeName, u"serverTimeName"_s},
                                                              {MatchReason::ServerDestination, u"serverDestination"_s},
                                                              {MatchReason::User, u"user"_s},
                                                              {MatchReason::ServerConverted, u"serverConverted"_s}};
    return names;
}
} // namespace

QString toString(MatchReason reason)
{
    for (const auto &[value, name] : reasonNames()) {
        if (value == reason)
            return name;
    }
    return {};
}

std::optional<MatchReason> matchReasonFromString(const QString &text)
{
    for (const auto &[value, name] : reasonNames()) {
        if (name == text)
            return value;
    }
    return std::nullopt;
}

namespace BackupMatcher {

namespace {
const QSet<QString> &rawExtensions()
{
    static const QSet<QString> extensions{u"dng"_s, u"cr2"_s, u"cr3"_s, u"crw"_s, u"nef"_s, u"nrw"_s, u"arw"_s, u"srf"_s,
                                          u"sr2"_s, u"raf"_s, u"orf"_s, u"rw2"_s, u"raw"_s, u"rwl"_s, u"pef"_s, u"srw"_s,
                                          u"x3f"_s, u"3fr"_s, u"erf"_s, u"kdc"_s, u"dcr"_s, u"mos"_s, u"mrw"_s, u"iiq"_s,
                                          u"gpr"_s};
    return extensions;
}

/// The hours rule 4 allows between a capture time read without its offset and the real one.
QList<int> shiftedHours()
{
    QList<int> hours;
    for (int h = -14; h <= 14; ++h) {
        if (h != 0)
            hours.append(h);
    }
    return hours;
}
} // namespace

QString baseName(const QString &name)
{
    // As NSString.deletingPathExtension: a leading dot is not an extension.
    const qsizetype dot = name.lastIndexOf(u'.');
    return dot > 0 ? name.left(dot) : name;
}

QString extension(const QString &name)
{
    const qsizetype dot = name.lastIndexOf(u'.');
    return dot > 0 ? name.mid(dot + 1) : QString();
}

bool isRawName(const QString &name)
{
    return rawExtensions().contains(extension(name).toLower());
}

bool isRaw(const LocalResource &resource)
{
    return resource.rendition == LocalResource::Rendition::Raw || isRawName(resource.originalName);
}

bool isEditedName(const QString &name)
{
    const QString base = baseName(name);
    if (base.contains(BackupNaming::editedSuffix, Qt::CaseInsensitive))
        return true;
    static const QRegularExpression apple(u"(^|[^A-Za-z])[A-Za-z]{3}_E\\d+"_s);
    return apple.match(base).hasMatch();
}

bool sameSecond(const RemoteCandidate &candidate, double time)
{
    if (candidate.capturedAt && std::abs(*candidate.capturedAt - time) < tolerance)
        return true;
    return std::abs(candidate.modifiedAt - time) < tolerance;
}

QStringList numbers(const QString &name)
{
    static const QRegularExpression digits(u"\\d+"_s);
    QStringList result;
    auto it = digits.globalMatch(baseName(name));
    while (it.hasNext())
        result.append(it.next().captured());
    return result;
}

QString stem(const QString &name)
{
    QString base = baseName(name);
    const qsizetype at = base.indexOf(BackupNaming::editedSuffix, 0, Qt::CaseInsensitive);
    if (at >= 0)
        base.remove(at, BackupNaming::editedSuffix.size());
    return base.toLower();
}

bool containsNumber(const QString &name, const QString &number)
{
    if (number.isEmpty())
        return false;
    const QString base = baseName(name);
    qsizetype from = 0;
    while (true) {
        const qsizetype at = base.indexOf(number, from);
        if (at < 0)
            return false;
        const qsizetype end = at + number.size();
        const bool digitBefore = at > 0 && base.at(at - 1).isDigit();
        const bool digitAfter = end < base.size() && base.at(end).isDigit();
        if (!digitBefore && !digitAfter)
            return true;
        from = end;
    }
}

bool namesAgree(const QString &local, const QString &server)
{
    if (stem(local) == stem(server))
        return true;
    const QStringList localNumbers = numbers(local);
    if (localNumbers.isEmpty())
        return false;
    return std::all_of(localNumbers.begin(), localNumbers.end(), [&](const QString &n) { return containsNumber(server, n); });
}

std::optional<Match> match(const LocalResource &resource, const std::vector<RemoteCandidate> &candidates,
                           const std::vector<LocalResource> &localSiblings)
{
    Index index(candidates, localSiblings);
    return index.match(resource);
}

// MARK: - Index

Index::Index(const std::vector<RemoteCandidate> &candidates, const std::vector<LocalResource> &locals, Claims *claimed)
    : m_claimed(claimed ? claimed : &m_ownClaims)
{
    m_candidates.reserve(candidates.size());
    for (int position = 0; position < int(candidates.size()); ++position) {
        const auto &candidate = candidates[position];
        const QString name = candidate.name();
        m_candidates.push_back({candidate, isRawName(name), isEditedName(name), stem(name)});
        const auto captured = candidate.capturedAt ? second(*candidate.capturedAt) : std::nullopt;
        if (captured) {
            m_candidatesBySecond[*captured].append(position);
            m_candidatesByCaptureSecond[*captured].append(position);
        }
        const auto modified = second(candidate.modifiedAt);
        if (modified && modified != captured)
            m_candidatesBySecond[*modified].append(position);
    }
    m_locals.reserve(locals.size());
    for (int position = 0; position < int(locals.size()); ++position) {
        const auto &local = locals[position];
        m_locals.push_back({local, isRaw(local), stem(local.originalName), numbers(local.originalName)});
        if (const auto s = second(local.createdAt))
            m_localsBySecond[*s].append(position);
    }
}

std::optional<qint64> Index::second(double time)
{
    const double seconds = std::floor(time);
    if (!std::isfinite(seconds) || std::abs(seconds) >= 1e15)
        return std::nullopt;
    return qint64(seconds);
}

QList<int> Index::positions(const QList<qint64> &keys, const QHash<qint64, QList<int>> &index)
{
    // Two times less than `tolerance` (1.5 s) apart have whole seconds at most 2 apart.
    QList<int> result;
    for (const qint64 key : keys) {
        for (int offset = -2; offset <= 2; ++offset) {
            const auto it = index.constFind(key + offset);
            if (it != index.constEnd())
                result.append(*it);
        }
    }
    if (result.size() <= 1)
        return result;
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

bool Index::namesAgree(const QString &localStem, const QStringList &localNumbers, const Candidate &candidate) const
{
    if (localStem == candidate.stem)
        return true;
    if (localNumbers.isEmpty())
        return false;
    const QString name = candidate.value.name();
    return std::all_of(localNumbers.begin(), localNumbers.end(), [&](const QString &n) { return containsNumber(name, n); });
}

bool Index::isAmbiguousName(const LocalResource &resource, const QString &stem, const QStringList &numbers, bool raw,
                            const std::vector<const Local *> &siblings) const
{
    return std::any_of(siblings.begin(), siblings.end(), [&](const Local *other) {
        if (other->value.localIdentifier == resource.localIdentifier || other->value.kind != resource.kind ||
            other->value.rendition != resource.rendition || other->isRaw != raw ||
            std::abs(other->value.createdAt - resource.createdAt) >= tolerance)
            return false;
        return other->stem == stem || other->numbers == numbers;
    });
}

QString Index::claimKey(const LocalResource &resource)
{
    return resource.contentHash.isEmpty() ? u"id:"_s + resource.localIdentifier
                                          : u"sha256:"_s + resource.contentHash.toLower();
}

bool Index::isAvailable(const Candidate &candidate, const QString &key) const
{
    const auto it = m_claimed->constFind(candidate.value.fileId);
    return it == m_claimed->constEnd() || *it == key;
}

std::optional<Match> Index::claim(const Candidate &candidate, MatchReason reason, const QString &key)
{
    m_claimed->insert(candidate.value.fileId, key);
    return Match{candidate.value, reason};
}

std::optional<Match> Index::match(const LocalResource &resource)
{
    const auto sec = second(resource.createdAt);
    if (!sec)
        return std::nullopt;
    const bool localIsRaw = isRaw(resource);
    const QString localStem = stem(resource.originalName);
    const QStringList localNumbers = numbers(resource.originalName);
    const bool isEdit = resource.rendition == LocalResource::Rendition::Edited;
    const QString key = claimKey(resource);

    // Everything that can share the file's second, in the order the server listed it; not what another local file
    // took already.
    const QList<int> near = positions({*sec}, m_candidatesBySecond);
    m_examined += near.size();
    std::vector<const Candidate *> sameKind;
    for (const int position : near) {
        const Candidate &candidate = m_candidates[position];
        if (candidate.value.kind == resource.kind && candidate.isRaw == localIsRaw && isAvailable(candidate, key))
            sameKind.push_back(&candidate);
    }
    // Names only say something when no other local file of that second would fit the same server file.
    std::vector<const Local *> siblings;
    for (const int position : positions({*sec}, m_localsBySecond))
        siblings.push_back(&m_locals[position]);
    m_examined += qsizetype(siblings.size());
    const bool byName = !isAmbiguousName(resource, localStem, localNumbers, localIsRaw, siblings);

    // Rule 1: exact copy — unless another local file of that second has the same size (a burst of equal sizes, two
    // edits): the size cannot tell which one the server has.
    const bool sizeIsAmbiguous =
        resource.byteSize && std::any_of(siblings.begin(), siblings.end(), [&](const Local *other) {
            return other->value.localIdentifier != resource.localIdentifier && other->value.kind == resource.kind &&
                   other->value.rendition == resource.rendition && other->isRaw == localIsRaw &&
                   other->value.byteSize == resource.byteSize &&
                   std::abs(other->value.createdAt - resource.createdAt) < tolerance &&
                   (resource.contentHash.isEmpty() ||
                    other->value.contentHash.compare(resource.contentHash, Qt::CaseInsensitive) != 0);
        });
    if (resource.byteSize && *resource.byteSize > 0 && !sizeIsAmbiguous) {
        for (const Candidate *candidate : sameKind) {
            if (candidate->value.size == *resource.byteSize && sameSecond(candidate->value, resource.createdAt))
                return claim(*candidate, MatchReason::ServerTimeSize, key);
        }
    }
    std::vector<const Candidate *> atSameSecond;
    for (const Candidate *candidate : sameKind) {
        if (candidate->isEdited == isEdit && sameSecond(candidate->value, resource.createdAt))
            atSameSecond.push_back(candidate);
    }
    // Rule 2: the names agree.
    if (byName) {
        for (const Candidate *candidate : atSameSecond) {
            if (namesAgree(localStem, localNumbers, *candidate))
                return claim(*candidate, MatchReason::ServerTimeName, key);
        }
    }
    // Rule 3: converted copy, only when it is the only one on both sides.
    if (resource.pixelWidth && resource.pixelHeight) {
        const int width = *resource.pixelWidth, height = *resource.pixelHeight;
        std::vector<const Candidate *> sameSize;
        for (const Candidate *candidate : atSameSecond) {
            if (!candidate->value.width || !candidate->value.height)
                continue;
            const int w = *candidate->value.width, h = *candidate->value.height;
            if ((w == width && h == height) || (w == height && h == width))
                sameSize.push_back(candidate);
        }
        // The other renditions of the same photo share its second; they are not burst siblings.
        const auto localAtSameSecond = std::count_if(siblings.begin(), siblings.end(), [&](const Local *other) {
            return other->value.kind == resource.kind && other->value.rendition == resource.rendition &&
                   other->isRaw == localIsRaw && std::abs(other->value.createdAt - resource.createdAt) < tolerance;
        });
        if (sameSize.size() == 1 && atSameSecond.size() == 1 && localAtSameSecond <= 1)
            return claim(*sameSize.front(), MatchReason::ServerConverted, key);
    }
    // Rule 4: captured whole hours before or after (EXIF time read without its offset), looked up at each of those
    // seconds.
    if (byName) {
        QList<qint64> keys;
        for (const int hours : shiftedHours())
            keys.append(*sec + qint64(hours) * 3600);
        const QList<int> shifted = positions(keys, m_candidatesByCaptureSecond);
        m_examined += shifted.size();
        for (const int position : shifted) {
            const Candidate &candidate = m_candidates[position];
            if (candidate.value.kind != resource.kind || candidate.isRaw != localIsRaw ||
                candidate.isEdited != isEdit || !candidate.value.capturedAt || !isAvailable(candidate, key) ||
                !namesAgree(localStem, localNumbers, candidate))
                continue;
            const double difference = *candidate.value.capturedAt - resource.createdAt;
            const double hours = std::round(difference / 3600);
            if (hours != 0 && std::abs(hours) <= 14 && std::abs(difference - hours * 3600) < tolerance)
                return claim(candidate, MatchReason::ServerTimeName, key);
        }
    }
    return std::nullopt;
}

} // namespace BackupMatcher

} // namespace ncp::backup
