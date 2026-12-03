// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Culling of one account (SPEC-2026-11-27 §7.1 row §15.2; Apple §15.2): the ratings and flags of the library (read from
// the culling tags of the index and kept in memory for the grid's badges), rating and flagging through the outbox's tag
// operations (the tags `★` … `★★★★★`, `Pick`, `Rejected` are created on the server on first use), undo, "Delete
// Rejected…", and the marks given in the import window that wait for their files to reach the server. One per
// session, created on first use as its child.
// Ported in spirit from photos-apple: PhotosCore/SessionModel+Culling.swift.

#pragma once

#include "Session.h"
#include "domain/Culling.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>

#include <deque>
#include <utility>

namespace ncp::core {

class CullService : public QObject
{
    Q_OBJECT

public:
    static CullService *of(Session *session);

    /// The mark of a file (what the server has, or what was just set and is on its way).
    domain::CullMark mark(FileId fileId) const;
    /// Bumped whenever a mark changes (bindings in QML follow it).
    int revision() const { return m_revision; }

    /// Applies a key or menu command to the files: each gets its own mark with the command applied.
    void apply(const QList<FileId> &fileIds, const domain::CullCommand &command);
    /// Gives each file exactly this mark.
    void setMarks(const QHash<FileId, domain::CullMark> &marks, bool undoable = true);
    bool canUndo() const { return !m_undo.empty(); }
    /// "Undo Rating" / "Undo Flag" (Apple: Edit ▸ Undo Rating).
    QString undoText() const;
    void undo();

    /// Rejected photos of the library the user may delete (Pick wins over Rejected).
    QList<FileId> rejectedFiles();

    // The import window (SPEC §7.18): marks of device files, applied once their files are on the server.
    void setImportMark(const QString &deviceId, const QString &relativePath, const domain::CullMark &mark);
    domain::CullMark importMark(const QString &deviceId, const QString &relativePath) const;
    void applyPendingMarks();

    /// The names of the tags, for messages.
    static QString tagList();

Q_SIGNALS:
    void marksChanged();
    void undoChanged();
    /// A short confirmation to show in the middle ("★★★ 3 Stars", "Pick").
    void feedback(const QString &text);

private:
    explicit CullService(Session *session);
    void reload();
    void processQueue();
    /// Import-window marks a request carries (source id, relative path): removed from the store once its tag
    /// operations are in the outbox, kept for another try when they could not be queued.
    using PendingKeys = QList<std::pair<QString, QString>>;
    bool queueMarks(const QHash<FileId, domain::CullMark> &marks, bool undoable, const PendingKeys &pending);
    /// Enqueues the tag operations of one request (all tags it needs are known); false when the store failed.
    bool enqueue(const QHash<FileId, domain::CullMark> &marks);
    void requestDone(const PendingKeys &pending, bool queued);
    static QString importSource(const QString &deviceId);

    QPointer<Session> m_session;
    QHash<FileId, domain::CullMark> m_marks;
    /// Marks set here that the index does not show yet.
    QHash<FileId, domain::CullMark> m_overlay;
    int m_revision = 0;
    QTimer m_reloadTimer;
    QTimer m_pendingTimer;
    bool m_loading = false;
    bool m_loadAgain = false;
    /// Requests in order; the first may wait for tags being created on the server.
    struct Request
    {
        QHash<FileId, domain::CullMark> marks;
        PendingKeys pending;
    };
    std::deque<Request> m_queue;
    /// Import-window marks in `m_queue`, so the timer does not queue them twice.
    QSet<std::pair<QString, QString>> m_pendingQueued;
    bool m_pendingFailureShown = false;
    bool m_creatingTags = false;
    struct UndoStep
    {
        QHash<FileId, domain::CullMark> before;
        bool flag = false;
    };
    std::vector<UndoStep> m_undo;
    QHash<QString, domain::CullMark> m_importMarks;
};

} // namespace ncp::core
