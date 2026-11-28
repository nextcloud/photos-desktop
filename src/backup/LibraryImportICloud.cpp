// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LibraryImportICloud.h"

#include <QDateTime>
#include <QLocale>
#include <QMap>
#include <QRegularExpression>
#include <QTimeZone>

#include <cmath>
#include <limits>

using namespace Qt::StringLiterals;

namespace ncp::backup::LibraryImportICloud {

namespace {

/// Album lists that are not albums of their own (favourites are imported as favourites).
const QSet<QString> &favoriteLists()
{
    static const QSet<QString> lists{u"favorites"_s, u"favourites"_s, u"favoriten"_s, u"favoris"_s,
                                     u"favoritos"_s, u"preferiti"_s,  u"favorieten"_s};
    return lists;
}

struct Row
{
    QString name;
    bool favorite = false;
    bool hidden = false;
    bool deleted = false;
    double created = std::numeric_limits<double>::quiet_NaN();
};

std::optional<Row> row(const QStringList &fields, const QStringList &header, qsizetype dateColumn)
{
    const QString name = fields.value(0).trimmed();
    if (name.isEmpty())
        return std::nullopt;
    auto flag = [&](const QString &column) {
        const qsizetype index = header.indexOf(column);
        return index >= 0 && index < fields.size() && fields[index].trimmed().compare(u"yes"_s, Qt::CaseInsensitive) == 0;
    };
    Row result;
    result.name = name;
    result.favorite = flag(u"favorite"_s);
    result.hidden = flag(u"hidden"_s);
    result.deleted = flag(u"deleted"_s);
    if (dateColumn < fields.size())
        result.created = parseDate(fields[dateColumn]);
    return result;
}

bool anyComponent(const QString &path, bool (*test)(const QString &))
{
    for (const auto &part : path.split(u'/', Qt::SkipEmptyParts)) {
        if (test(part))
            return true;
    }
    return false;
}

/// The row of a file; a Live Photo's video renamed for a name clash (`IMG_0861-1.MOV`) may be listed under its first name.
std::optional<Row> rowFor(const QString &name, const QHash<QString, Row> &rows)
{
    const auto it = rows.constFind(name.toLower());
    if (it != rows.constEnd())
        return *it;
    const qsizetype dot = name.lastIndexOf(u'.');
    if (dot <= 0)
        return std::nullopt;
    static const QRegularExpression renamed(u"^(.+)-\\d$"_s);
    const auto match = renamed.match(name.left(dot));
    if (!match.hasMatch())
        return std::nullopt;
    const auto original = rows.constFind((match.captured(1) + name.mid(dot)).toLower());
    if (original != rows.constEnd())
        return *original;
    return std::nullopt;
}

} // namespace

QList<QStringList> parseCsv(const QString &text)
{
    QList<QStringList> rows;
    QStringList current;
    QString field;
    bool quoted = false;
    bool fieldStarted = false;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (quoted) {
            if (c == u'"') {
                if (i + 1 < text.size() && text[i + 1] == u'"') {
                    field.append(u'"');
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                field.append(c);
            }
            continue;
        }
        if (c == u'"' && field.isEmpty() && !fieldStarted) {
            quoted = true;
            fieldStarted = true;
        } else if (c == u',') {
            current.append(field);
            field.clear();
            fieldStarted = false;
        } else if (c == u'\r') {
            continue;
        } else if (c == u'\n') {
            current.append(field);
            field.clear();
            fieldStarted = false;
            if (current != QStringList{QString()})
                rows.append(current);
            current.clear();
        } else if (c == QChar(0xFEFF) && field.isEmpty() && current.isEmpty() && rows.isEmpty()) {
            continue;
        } else {
            field.append(c);
            fieldStarted = true;
        }
    }
    if (!field.isEmpty() || !current.isEmpty()) {
        current.append(field);
        rows.append(current);
    }
    return rows;
}

double parseDate(const QString &text)
{
    QString trimmed = text.trimmed();
    trimmed.replace(QChar(0x202F), u' ');
    // The zone is always GMT/UTC in these exports.
    static const QRegularExpression zone(u"\\s+(GMT|UTC|Z)$"_s, QRegularExpression::CaseInsensitiveOption);
    trimmed.remove(zone);
    const QLocale c = QLocale::c();
    for (const auto &format : {u"dddd MMMM d,yyyy h:mm AP"_s, u"dddd MMMM d, yyyy h:mm AP"_s, u"MMMM d,yyyy h:mm AP"_s,
                               u"MMMM d, yyyy h:mm AP"_s, u"dddd MMMM d,yyyy H:mm"_s}) {
        QDateTime date = c.toDateTime(trimmed, format);
        if (date.isValid()) {
            date.setTimeZone(QTimeZone::UTC);
            return double(date.toSecsSinceEpoch());
        }
    }
    return std::numeric_limits<double>::quiet_NaN();
}

bool isPartFolder(const QString &name)
{
    static const QRegularExpression numbers(u"^.*\\D(\\d+)\\D+(\\d+)$"_s);
    return name.toLower().startsWith(u"icloud"_s) && numbers.match(name).hasMatch();
}

bool isSharedAlbumsFolder(const QString &name)
{
    return name.toLower().startsWith(u"icloud shared albums"_s);
}

LibraryImportFindings read(const LibraryImportFiles &files, const QList<int> &unclaimed, const std::atomic<bool> *cancel)
{
    LibraryImportFindings found;
    const auto &all = files.files();
    QHash<QString, QList<Row>> detailsByFolder;
    QList<std::pair<QString, QStringList>> albumLists;
    QSet<QString> appleFolders;
    // The CSV files first: they say which folders are Apple's.
    for (const int position : unclaimed) {
        if (cancel && cancel->load())
            return found;
        const auto &file = all[size_t(position)];
        const bool isApple = anyComponent(file.path, isPartFolder) || anyComponent(file.path, isSharedAlbumsFolder);
        if (file.extension() != u"csv" || file.size > (64u << 20)) {
            if (isApple)
                appleFolders.insert(file.directory());
            continue;
        }
        const QByteArray data = files.data(file, 64u << 20);
        const auto rows = parseCsv(QString::fromUtf8(data));
        if (rows.isEmpty()) {
            if (isApple)
                found.claimed.insert(position);
            continue;
        }
        QStringList header;
        for (const auto &column : rows.first())
            header.append(column.trimmed().toLower());
        const QString folderName = file.directory().section(u'/', -1).toLower();
        const qsizetype dateColumn = header.indexOf(u"originalcreationdate"_s);
        if (header.value(0) == u"imgname" && dateColumn >= 0) {
            found.claimed.insert(position);
            appleFolders.insert(file.directory());
            auto &list = detailsByFolder[file.directory()];
            for (qsizetype i = 1; i < rows.size(); ++i) {
                if (const auto r = row(rows[i], header, dateColumn))
                    list.append(*r);
            }
        } else if (header.value(0) == u"imgname" || (isApple && header.size() <= 2)) {
            // `Shared Library Details.csv`, album and memory lists.
            found.claimed.insert(position);
            if (folderName == u"albums") {
                const QString title = file.name().left(file.name().size() - 4);
                QStringList names;
                for (qsizetype i = 1; i < rows.size(); ++i) {
                    const QString name = rows[i].value(0).trimmed();
                    if (!name.isEmpty())
                        names.append(name);
                }
                albumLists.append({title, names});
            }
        }
    }
    if (appleFolders.isEmpty())
        return found;
    // The media: every photo or video in an Apple folder, with its row of the details of that folder.
    QHash<QString, int> seen;
    QHash<QString, QList<int>> byName;
    QMap<QString, QList<int>> unclaimedByFolder;
    for (const int position : unclaimed) {
        if (!found.claimed.contains(position))
            unclaimedByFolder[all[size_t(position)].directory()].append(position);
    }
    for (auto folderIt = unclaimedByFolder.cbegin(); folderIt != unclaimedByFolder.cend(); ++folderIt) {
        const QString &folder = folderIt.key();
        const bool inPart = anyComponent(folder, isPartFolder) || anyComponent(folder, isSharedAlbumsFolder);
        if (!appleFolders.contains(folder) && !inPart)
            continue;
        QList<int> positions = folderIt.value();
        const QString folderName = folder.section(u'/', -1);
        const bool deletedFolder = folderName.compare(u"recently deleted"_s, Qt::CaseInsensitive) == 0;
        const QString sharedAlbum = anyComponent(folder, isSharedAlbumsFolder) ? folderName : QString();
        QHash<QString, Row> rows;
        for (const auto &r : detailsByFolder.value(folder)) {
            if (!rows.contains(r.name.toLower()))
                rows.insert(r.name.toLower(), r);
        }
        QSet<QString> matched;
        std::sort(positions.begin(), positions.end(), [&](int a, int b) { return all[size_t(a)].name() < all[size_t(b)].name(); });
        for (const int position : positions) {
            const auto &file = all[size_t(position)];
            found.claimed.insert(position);
            const auto kind = LibraryImportFiles::kindOf(file.name());
            if (!kind) {
                if (!LibraryImportFiles::isDocumentExtension(file.extension()))
                    found.skip(LibraryImportSkip::UnsupportedType, file.name());
                continue;
            }
            if (deletedFolder) {
                found.skip(LibraryImportSkip::Deleted, file.name());
                continue;
            }
            const auto r = rowFor(file.name(), rows);
            if (r)
                matched.insert(r->name.toLower());
            if (r && r->deleted) {
                found.skip(LibraryImportSkip::Deleted, file.name());
                continue;
            }
            LibraryImportItem item;
            item.file = position;
            item.name = file.name();
            item.size = file.size;
            item.kind = *kind;
            item.source = LibraryImportSource::ICloudPhotos;
            if (r) {
                if (std::isfinite(r->created))
                    item.metadata.takenAt = r->created;
                item.metadata.timeSource = LibraryImportMetadata::TimeSource::CaptureMinute;
                item.metadata.favorite = r->favorite;
                item.metadata.hidden = r->hidden;
            }
            if (!sharedAlbum.isEmpty()) {
                found.addAlbum(sharedAlbum, item.source);
                item.albums = {sharedAlbum};
            }
            // Camera counters repeat across parts: the path identifies the file.
            item.id = LibraryImportItem::key(item.source, file.path, item.size, std::nullopt);
            if (found.add(item, seen)) {
                if (!r)
                    ++found.withoutDetails;
                byName[file.name().toLower()].append(int(found.items.size()) - 1);
            }
        }
        // Rows without a file: with Advanced Data Protection on, the export lists the photos but leaves them out.
        for (const auto &r : detailsByFolder.value(folder)) {
            if (!r.deleted && !matched.contains(r.name.toLower()))
                found.skip(LibraryImportSkip::ListedWithoutFile, r.name);
        }
    }
    // Rows of a details file whose folder has no media at all.
    for (auto it = detailsByFolder.cbegin(); it != detailsByFolder.cend(); ++it) {
        if (unclaimedByFolder.contains(it.key()))
            continue;
        for (const auto &r : it.value()) {
            if (!r.deleted)
                found.skip(LibraryImportSkip::ListedWithoutFile, r.name);
        }
    }
    // Albums: the lists name files, possibly of other parts.
    for (const auto &[title, names] : albumLists) {
        if (favoriteLists().contains(title.toLower()))
            continue;
        bool any = false;
        for (const auto &name : names) {
            for (const int index : byName.value(name.toLower())) {
                auto &albums = found.items[size_t(index)].albums;
                if (!albums.contains(title)) {
                    albums.append(title);
                    any = true;
                }
            }
        }
        if (any)
            found.addAlbum(title, LibraryImportSource::ICloudPhotos);
    }
    return found;
}

} // namespace ncp::backup::LibraryImportICloud
