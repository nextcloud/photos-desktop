// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MetadataEditor.h"

#include "domain/MetadataEdit.h"
#include "store/Outbox.h"

#include <QDateTime>
#include <QLoggingCategory>

#include <cmath>
#include <limits>

Q_LOGGING_CATEGORY(lcMetadata, "ncp.metadata")

using namespace Qt::StringLiterals;

namespace ncp::ui {

MetadataEditor::MetadataEditor(QObject *parent)
    : QObject(parent)
{
}

void MetadataEditor::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_session)
        disconnect(m_session, nullptr, this, nullptr);
    m_session = session;
    if (m_session)
        connect(m_session, &core::Session::featuresChanged, this, &MetadataEditor::sessionChanged);
    m_undo.clear();
    Q_EMIT sessionChanged();
    Q_EMIT undoChanged();
}

bool MetadataEditor::available() const
{
    return m_session && m_session->features().has(ServerFeature::MetadataEdit);
}

std::vector<MediaItem> MetadataEditor::editable(const QVariantList &fileIds)
{
    std::vector<MediaItem> result;
    if (!m_session)
        return result;
    QList<FileId> ids;
    for (const auto &id : fileIds)
        ids.append(id.toLongLong());
    try {
        for (auto &item : m_session->store().items(ids)) {
            // Own files the user may change; the motion part of a Live Photo is never shown, its still is.
            if (item.isOwnStorage() && item.permissions.canWrite() && !item.isLivePhotoVideo)
                result.push_back(std::move(item));
        }
    } catch (const store::SqlError &error) {
        qCWarning(lcMetadata) << error.message();
    }
    return result;
}

QVariantMap MetadataEditor::summary(const QVariantList &fileIds)
{
    const auto items = editable(fileIds);
    QVariantMap map{{u"count"_s, fileIds.size()}, {u"editable"_s, int(items.size())}};
    double first = std::numeric_limits<double>::max(), last = 0;
    int located = 0;
    for (const auto &item : items) {
        first = std::min(first, item.timestamp());
        last = std::max(last, item.timestamp());
        if (item.hasLocation()) {
            if (located == 0) {
                map.insert(u"latitude"_s, *item.latitude);
                map.insert(u"longitude"_s, *item.longitude);
            }
            ++located;
        }
    }
    if (!items.empty()) {
        map.insert(u"first"_s, first);
        map.insert(u"last"_s, last);
        const QDateTime local = QDateTime::fromSecsSinceEpoch(qint64(first));
        map.insert(u"firstDate"_s, local.date().toString(Qt::ISODate));
        map.insert(u"firstTime"_s, local.time().toString(u"HH:mm"_s));
    }
    map.insert(u"located"_s, located);
    return map;
}

void MetadataEditor::enqueue(const MediaItem &item, const QJsonObject &payload)
{
    store::PendingOperation op;
    op.kind = store::PendingOperation::Kind::Metadata;
    op.fileId = item.fileId;
    op.path = item.path;
    op.etag = item.etag;
    op.payload = payload;
    store::OutboxQueue::enqueue(m_session->store(), op);
}

int MetadataEditor::adjustDate(const QVariantList &fileIds, bool setFirst, double shiftSeconds, double firstTo)
{
    const auto items = editable(fileIds);
    if (items.empty() || !available())
        return 0;
    QList<domain::MetadataEdit::Dated> dated;
    for (const auto &item : items)
        dated.append({item.fileId, item.timestamp()});
    domain::MetadataEdit::DateChange change;
    change.mode = setFirst ? domain::MetadataEdit::DateChange::Mode::SetFirst : domain::MetadataEdit::DateChange::Mode::Shift;
    change.shift = shiftSeconds;
    change.firstTo = firstTo;
    const auto times = domain::MetadataEdit::newTimes(dated, change);
    QList<Previous> previous;
    try {
        for (const auto &item : items) {
            const double time = times.value(item.fileId);
            if (std::abs(time - item.timestamp()) < 1)
                continue;
            enqueue(item, {{u"capturedAt"_s, time}});
            previous.append({item.fileId, item.path, item.capturedAt, item.latitude, item.longitude, true, false});
        }
    } catch (const store::SqlError &error) {
        Q_EMIT changed(error.message());
    }
    if (!previous.isEmpty()) {
        m_undo = previous;
        Q_EMIT undoChanged();
        Q_EMIT m_session->outboxRunRequested();
        Q_EMIT changed(tr("Changed the date of %n item(s).", nullptr, int(previous.size())));
    }
    return int(previous.size());
}

int MetadataEditor::setLocation(const QVariantList &fileIds, double latitude, double longitude, bool onlyWithoutLocation)
{
    if (!domain::MetadataEdit::isValidPosition(latitude, longitude) || !available())
        return 0;
    QList<Previous> previous;
    try {
        for (const auto &item : editable(fileIds)) {
            if (onlyWithoutLocation && item.hasLocation())
                continue;
            enqueue(item, {{u"latitude"_s, latitude}, {u"longitude"_s, longitude}});
            previous.append({item.fileId, item.path, item.capturedAt, item.latitude, item.longitude, false, true});
        }
    } catch (const store::SqlError &error) {
        Q_EMIT changed(error.message());
    }
    if (!previous.isEmpty()) {
        m_undo = previous;
        Q_EMIT undoChanged();
        Q_EMIT m_session->outboxRunRequested();
        Q_EMIT changed(tr("Changed the location of %n item(s).", nullptr, int(previous.size())));
    }
    return int(previous.size());
}

int MetadataEditor::removeLocation(const QVariantList &fileIds)
{
    if (!available())
        return 0;
    QList<Previous> previous;
    try {
        for (const auto &item : editable(fileIds)) {
            if (!item.hasLocation())
                continue;
            enqueue(item, {{u"removeLocation"_s, true}});
            previous.append({item.fileId, item.path, item.capturedAt, item.latitude, item.longitude, false, true});
        }
    } catch (const store::SqlError &error) {
        Q_EMIT changed(error.message());
    }
    if (!previous.isEmpty()) {
        m_undo = previous;
        Q_EMIT undoChanged();
        Q_EMIT m_session->outboxRunRequested();
        Q_EMIT changed(tr("Removed the location of %n item(s).", nullptr, int(previous.size())));
    }
    return int(previous.size());
}

void MetadataEditor::undo()
{
    if (!m_session || m_undo.isEmpty())
        return;
    const auto undo = m_undo;
    m_undo.clear();
    Q_EMIT undoChanged();
    try {
        for (const auto &previous : undo) {
            const auto item = m_session->store().item(previous.fileId);
            if (!item)
                continue;
            QJsonObject payload;
            if (previous.dateChanged) {
                // No capture time before: back to what the server reads from the file.
                if (previous.capturedAt)
                    payload[u"capturedAt"_s] = *previous.capturedAt;
                else
                    payload[u"resetDate"_s] = true;
            }
            if (previous.locationChanged) {
                if (previous.latitude && previous.longitude) {
                    payload[u"latitude"_s] = *previous.latitude;
                    payload[u"longitude"_s] = *previous.longitude;
                } else {
                    payload[u"removeLocation"_s] = true;
                }
            }
            enqueue(*item, payload);
        }
    } catch (const store::SqlError &error) {
        Q_EMIT changed(error.message());
        return;
    }
    Q_EMIT m_session->outboxRunRequested();
    Q_EMIT changed(tr("Undone."));
}

QVariant MetadataEditor::parsePosition(const QString &text) const
{
    const auto position = domain::MetadataEdit::parsePosition(text);
    if (!position)
        return {};
    return QVariantList{position->first, position->second};
}

double MetadataEditor::parseDateTime(const QString &date, const QString &time) const
{
    const QDate d = QDate::fromString(date.trimmed(), Qt::ISODate);
    QTime t = QTime::fromString(time.trimmed(), u"H:mm"_s);
    if (!t.isValid())
        t = QTime::fromString(time.trimmed(), u"H:mm:ss"_s);
    if (!d.isValid() || !t.isValid())
        return std::numeric_limits<double>::quiet_NaN();
    return double(QDateTime(d, t).toSecsSinceEpoch());
}

} // namespace ncp::ui
