// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Adjust Date & Time… and Adjust Location… for one or many photos (SPEC-2026-11-27 §7.1 row §16.4.2, Apple §7.16.3,
// §16.4.2): optimistic in the index, sent through the outbox (PROPPATCH of the metadata, Nextcloud 35+ `metadataEdit`),
// with Undo for the last change. Only the user's own files with write permission are changed.

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>

namespace ncp::ui {

class MetadataEditor : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool available READ available NOTIFY sessionChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY undoChanged)

public:
    explicit MetadataEditor(QObject *parent = nullptr);
    /// The server can edit metadata (Nextcloud 35+).
    bool available() const;
    bool canUndo() const { return !m_undo.isEmpty(); }

    /// What the dialogs show: count, editable, earliest and latest time, located count, first position.
    Q_INVOKABLE QVariantMap summary(const QVariantList &fileIds);
    /// Shifts by `shiftSeconds`, or (setFirst) sets the earliest photo to `firstTo` and keeps the intervals.
    Q_INVOKABLE int adjustDate(const QVariantList &fileIds, bool setFirst, double shiftSeconds, double firstTo);
    Q_INVOKABLE int setLocation(const QVariantList &fileIds, double latitude, double longitude, bool onlyWithoutLocation);
    Q_INVOKABLE int removeLocation(const QVariantList &fileIds);
    /// [latitude, longitude] from text, or null.
    Q_INVOKABLE QVariant parsePosition(const QString &text) const;
    /// Unix seconds of a local date ("2026-11-28") and time ("14:30"), or NaN.
    Q_INVOKABLE double parseDateTime(const QString &date, const QString &time) const;
    Q_INVOKABLE void undo();

Q_SIGNALS:
    void sessionChanged();
    void undoChanged();
    void changed(const QString &message);

private:
    struct Previous
    {
        FileId fileId;
        QString path;
        std::optional<double> capturedAt;
        std::optional<double> latitude, longitude;
        bool dateChanged = false, locationChanged = false;
    };
    std::vector<MediaItem> editable(const QVariantList &fileIds);
    void enqueue(const MediaItem &item, const QJsonObject &payload);

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAboutToChange() override;
    void sessionAssigned() override;
    void sessionBound() override;
    QList<Previous> m_undo;
};

} // namespace ncp::ui
