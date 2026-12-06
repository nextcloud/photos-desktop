// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PreviewUrl.h"

#include <QUrlQuery>

using namespace Qt::StringLiterals;

namespace ncp::ui {

QString previewUrl(FileId fileId, const QString &etag, int bucket, const QString &mimeType,
                   const QString &collectionPath, bool hasPreview, const QString &edit)
{
    QUrlQuery query;
    query.addQueryItem(u"etag"_s, etag);
    if (!mimeType.isEmpty())
        query.addQueryItem(u"mime"_s, mimeType);
    if (!collectionPath.isEmpty())
        query.addQueryItem(u"path"_s, collectionPath);
    if (!hasPreview)
        query.addQueryItem(u"nopreview"_s, u"1"_s);
    if (!edit.isEmpty()) // Editing (D5): the edited rendition
        query.addQueryItem(u"edit"_s, edit);
    return u"image://photos/"_s + QString::number(fileId) + u'/' + QString::number(bucket) + u'?' +
           query.toString(QUrl::FullyEncoded);
}

} // namespace ncp::ui
