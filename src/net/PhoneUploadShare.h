// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// "Add from Phone" on the wire (SPEC-2026-11-27 §8.9): a temporary upload-only public link ("file drop") on a folder
// with the stock sharing API (`files_sharing` OCS, `shareType=3`, `permissions=4`, an expiry date, download hidden),
// the folder's arrivals, and deleting the share again. Blocking; for worker threads.

#pragma once

#include "Client.h"

#include <QDateTime>

namespace ncp::net {

struct PhoneUploadLink
{
    QString id;
    QString token;
    QString url;
    QString path;
    QString expiration;
    int permissions = 0;
    bool hideDownload = false;
    bool operator==(const PhoneUploadLink &) const = default;
};

/// A file that arrived in the drop folder.
struct PhoneUploadArrival
{
    qint64 fileId = 0;
    QString path;
    QString name;
    QString mimeType;
    qint64 size = 0;
    bool operator==(const PhoneUploadArrival &) const = default;
};

namespace PhoneUploadShare {
/// `permissions=4`: create only (no listing, no download, no overwrite).
inline constexpr int createOnly = 4;

/// Creates the upload-only link on `folder` (a path in the user's files) that expires at `expires` (servers keep the
/// link until the end of that day; the app deletes it after an hour or when the dialog closes). No `publicUpload`
/// flag: with it the server widens the permissions to read and write.
PhoneUploadLink create(const OcsClient &ocs, const QString &folder, const QDateTime &expires, const QString &password = {});
/// Hides the download and sets the label (a second request: the create call ignores them on older servers).
void configure(const OcsClient &ocs, const QString &shareId, const QString &label);
void remove(const OcsClient &ocs, const QString &shareId);
/// The share of `data` (the OCS `data` object of a create or get).
PhoneUploadLink parse(const QJsonValue &data);
/// The files in the folder (Depth 1), without the folder itself and without sub-folders.
std::vector<PhoneUploadArrival> list(const DavClient &dav, const QString &folder);
std::vector<PhoneUploadArrival> parseListing(const std::vector<dav::Resource> &resources, const ServerConnection &connection,
                                             const QString &folder);
/// The folder for one session: `<base>/From phone/<yyyy-MM-dd>`.
QString folderFor(const QString &base, const QDate &date);
} // namespace PhoneUploadShare

} // namespace ncp::net
