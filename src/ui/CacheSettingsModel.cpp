// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CacheSettingsModel.h"
#include "media/ImagePipeline.h"

#include <QDirIterator>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

using namespace Qt::StringLiterals;

namespace ncp::ui {

CacheSettingsModel::CacheSettingsModel(QObject *parent)
    : QObject(parent)
{
}

void CacheSettingsModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    refresh();
}

qint64 CacheSettingsModel::limitBytes() const
{
    return m_session ? m_session->pipeline()->diskLimit() : 0;
}

qint64 CacheSettingsModel::memoryBytes() const
{
    return m_session ? m_session->pipeline()->memoryBytes() : 0;
}

qint64 CacheSettingsModel::setting() const
{
    return media::ImagePipeline::diskLimitSetting();
}

QVariantList CacheSettingsModel::choices() const
{
    constexpr qint64 gb = qint64(1024) * 1024 * 1024;
    QVariantList result{QVariantMap{{u"text"_s, tr("Automatic")}, {u"bytes"_s, qint64(0)}}};
    for (const qint64 size : {qint64(1), qint64(2), qint64(4), qint64(8), qint64(16), qint64(32), qint64(64), qint64(100)})
        result.append(QVariantMap{{u"text"_s, tr("%1 GB").arg(size)}, {u"bytes"_s, size * gb}});
    return result;
}

void CacheSettingsModel::setLimit(qint64 bytes)
{
    media::ImagePipeline::setDiskLimitSetting(bytes);
    if (m_session) {
        auto *pipeline = m_session->pipeline();
        pipeline->setDiskLimit(media::ImagePipeline::effectiveDiskLimit(pipeline->cacheDirectory()));
        pipeline->trimNow();
    }
    Q_EMIT changed();
    // The trim runs on the pipeline's thread; measure again when it is likely done.
    QTimer::singleShot(1500, this, &CacheSettingsModel::refresh);
}

void CacheSettingsModel::refresh()
{
    if (!m_session)
        return;
    const QString root = m_session->pipeline()->cacheDirectory() + u"/previews"_s;
    const int generation = ++m_generation;
    m_measuring = true;
    Q_EMIT changed();
    QtConcurrent::run([root] {
        qint64 total = 0;
        QDirIterator it(root, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            total += it.fileInfo().size();
        }
        return total;
    }).then(this, [this, generation](qint64 total) {
        if (generation != m_generation)
            return;
        m_usage = total;
        m_measuring = false;
        Q_EMIT changed();
    });
}

} // namespace ncp::ui
