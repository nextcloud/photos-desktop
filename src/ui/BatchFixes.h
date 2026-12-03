// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Batch fixes of a selection (SPEC-2026-11-27 §7.1 row §16.4.2, Apple §16.4.2) beyond date and time (core-finish's
// `MetadataEditor`): Rename… with a pattern (preview, then MOVE per file through the outbox, with the ETag; a Live
// Photo's video gets the same name; Undo moves back), and the photos to take a position from for Set Location from
// Photo… (the selection's located photos first, then the library's latest).

#pragma once

#include "core/Session.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QVariantList>

namespace ncp::ui {

class BatchFixes : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool canUndoRename READ canUndoRename NOTIFY undoChanged)
    Q_PROPERTY(QStringList tokens READ tokens CONSTANT)

public:
    explicit BatchFixes(QObject *parent = nullptr);
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    bool canUndoRename() const { return !m_undo.isEmpty(); }
    QStringList tokens() const;

    /// [{fileId, oldName, newName, changed}] in the selection's order; only own files that may be renamed.
    Q_INVOKABLE QVariantList renamePreview(const QVariantList &fileIds, const QString &pattern, int start);
    /// Queues the renames; returns how many files get a new name.
    Q_INVOKABLE int rename(const QVariantList &fileIds, const QString &pattern, int start);
    Q_INVOKABLE void undoRename();
    /// [{fileId, name, latitude, longitude, place, inSelection}]: located photos of the selection, then the latest of
    /// the library (up to `limit` in all).
    Q_INVOKABLE QVariantList placeCandidates(const QVariantList &fileIds, int limit = 60);

Q_SIGNALS:
    void sessionChanged();
    void undoChanged();
    void changed(const QString &message);

private:
    struct Planned
    {
        MediaItem item;
        QString newName;
    };
    std::vector<Planned> plan(const QVariantList &fileIds, const QString &pattern, int start);
    void move(const MediaItem &item, const QString &destination);

    QPointer<core::Session> m_session;
    /// fileId → previous path.
    QList<std::pair<FileId, QString>> m_undo;
};

} // namespace ncp::ui
