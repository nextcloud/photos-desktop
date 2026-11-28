// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The trash bin (SPEC §7.14, Apple §7.14): `PROPFIND trashbin/<uid>/trash` with the trashbin properties (only media),
// restore (`MOVE` to `trashbin/<uid>/restore/<name>`), delete for good, empty; previews from files_trashbin. Blocking,
// for worker threads.

#pragma once

#include "Client.h"
#include "model/Model.h"

namespace ncp::net {

struct TrashItem
{
    FileId fileId = 0;
    /// The name in the trash (`<name>.d<time>`), the last part of its href.
    QString trashName;
    /// The name it had.
    QString name;
    /// Where it was, relative to the user's files (`Photos/2026`).
    QString originalLocation;
    double deletedAt = 0;
    QString mimeType;
    qint64 size = 0;
    bool hasPreview = true;
    bool isVideo() const { return mimeType.startsWith(u"video/"); }
};

class Trashbin
{
public:
    explicit Trashbin(ServerConnection connection, CancelTokenPtr cancel = {});

    /// Media in the trash, newest deletion first.
    std::vector<TrashItem> list() const;
    void restore(const TrashItem &item) const;
    void remove(const TrashItem &item) const;
    void empty() const;

    QUrl previewUrl(FileId fileId, int size) const;
    static QList<dav::QName> properties();
    /// The media items of a PROPFIND answer (folders and other files left out), newest deletion first.
    static std::vector<TrashItem> parse(const std::vector<dav::Resource> &resources);

private:
    QString trashPath() const;
    DavClient m_dav;
};

} // namespace ncp::net
