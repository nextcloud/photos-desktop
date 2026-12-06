// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// QML side of the photographer features (SPEC-2026-11-27 §7.1 rows §15.2, §15.5, §16.5): culling actions and marks,
// "Show Similar", Clean up's similar shots, Insights, and "Edit in…". Thin wrappers over the session's services
// (`core::CullService`, `SimilarService`, `InsightsService`, `CullEditors`).

#pragma once

#include "core/CullEditors.h"
#include "core/CullService.h"
#include "core/InsightsService.h"
#include "core/Session.h"
#include "core/SimilarService.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QVariant>

namespace ncp::ui {

/// Ratings and flags: marks for badges and the viewer, the culling keys, undo, "Delete Rejected…".
class CullActions : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// Bumped when any mark changed (bind to it to re-read `mark()`).
    Q_PROPERTY(int revision READ revision NOTIFY marksChanged)
    Q_PROPERTY(bool autoAdvance READ autoAdvance WRITE setAutoAdvance NOTIFY autoAdvanceChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY undoChanged)
    Q_PROPERTY(QString undoText READ undoText NOTIFY undoChanged)
    Q_PROPERTY(QString tagList READ tagList CONSTANT)

public:
    explicit CullActions(QObject *parent = nullptr);
    int revision() const { return m_service ? m_service->revision() : 0; }
    bool autoAdvance() const;
    void setAutoAdvance(bool value);
    bool canUndo() const { return m_service && m_service->canUndo(); }
    QString undoText() const;
    static QString tagList() { return core::CullService::tagList(); }

    /// {rating, flag ("pick", "reject", "none"), stars ("★★★"), empty}.
    Q_INVOKABLE QVariantMap mark(qint64 fileId) const;
    /// "P", "X", "U", "0"–"5" without modifiers (Shift allowed for the digits of some layouts).
    Q_INVOKABLE static bool isCullingKey(const QString &text, int modifiers);
    /// Applies a culling key to the files; false when the key is none.
    Q_INVOKABLE bool key(const QVariantList &fileIds, const QString &text);
    Q_INVOKABLE void rate(const QVariantList &fileIds, int stars);
    /// "pick", "reject" or "none".
    Q_INVOKABLE void flag(const QVariantList &fileIds, const QString &flag);
    /// Exactly these marks: [{fileId, rating, flag}] (Compare's "Keep This One").
    Q_INVOKABLE void setMarks(const QVariantList &marks);
    Q_INVOKABLE void undo();
    /// Rejected photos of the library (for "Delete Rejected…").
    Q_INVOKABLE QVariantList rejectedFiles();

    // The import window (SPEC §7.18).
    Q_INVOKABLE QString importKey(const QString &deviceId, const QString &relativePath, const QString &text);
    Q_INVOKABLE QString importMarkText(const QString &deviceId, const QString &relativePath) const;
    Q_INVOKABLE void applyPendingMarks();

    static QString markText(const domain::CullMark &mark);

Q_SIGNALS:
    void sessionChanged();
    void marksChanged();
    void autoAdvanceChanged();
    void undoChanged();
    void feedback(const QString &text);

private:
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAboutToChange() override;
    void sessionAssigned() override;
    void sessionBound() override;
    QPointer<core::CullService> m_service;
};

} // namespace ncp::ui
