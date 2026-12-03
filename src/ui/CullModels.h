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

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>
#include <QVariant>

namespace ncp::ui {

/// Ratings and flags: marks for badges and the viewer, the culling keys, undo, "Delete Rejected…".
class CullActions : public QObject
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
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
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
    QPointer<core::Session> m_session;
    QPointer<core::CullService> m_service;
};

/// "Show Similar" from one photo (Apple §15.5): the alike photos, most alike first, its moment and best shot.
class SimilarSearch : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(qint64 fileId READ fileId WRITE setFileId NOTIFY fileIdChanged)
    /// The results as a `MediaModel` key (source "ids"), most alike first.
    Q_PROPERTY(QString key READ key NOTIFY resultChanged)
    Q_PROPERTY(int count READ count NOTIFY resultChanged)
    Q_PROPERTY(int compared READ compared NOTIFY resultChanged)
    Q_PROPERTY(int total READ total NOTIFY resultChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY resultChanged)
    /// The moment's best shot and the other shots of the moment ("Keep Best…").
    Q_PROPERTY(qint64 best READ best NOTIFY resultChanged)
    Q_PROPERTY(QVariantList others READ others NOTIFY resultChanged)

public:
    explicit SimilarSearch(QObject *parent = nullptr);
    ~SimilarSearch() override;
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    qint64 fileId() const { return m_fileId; }
    void setFileId(qint64 fileId);
    QString key() const { return m_key; }
    int count() const { return int(m_result.ids.size()); }
    int compared() const { return m_result.compared; }
    int total() const { return m_result.total; }
    bool searching() const { return m_searching; }
    qint64 best() const { return m_result.best; }
    QVariantList others() const;
    Q_INVOKABLE void search();

Q_SIGNALS:
    void sessionChanged();
    void fileIdChanged();
    void resultChanged();

private:
    void attach();
    QPointer<core::Session> m_session;
    QPointer<core::SimilarService> m_service;
    qint64 m_fileId = 0;
    core::SimilarService::Result m_result;
    QString m_key;
    bool m_searching = false;
    QTimer m_again;
};

/// Clean up's "Similar shots" (Apple §19.3): series of one scene with the best shot to keep.
class SimilarShotsModel : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    /// [{id, shots, best, kept: [ids], others: [ids], bytes, reason, items: [{fileId, shot, name, size, canDelete,
    /// preview}]}], newest first.
    Q_PROPERTY(QVariantList groups READ groups NOTIFY changed)
    Q_PROPERTY(double bytes READ bytes NOTIFY changed)
    Q_PROPERTY(int analysed READ analysed NOTIFY progressChanged)
    Q_PROPERTY(int total READ total NOTIFY progressChanged)

public:
    explicit SimilarShotsModel(QObject *parent = nullptr);
    ~SimilarShotsModel() override;
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    bool loading() const { return m_loading; }
    QVariantList groups() const { return m_groups; }
    double bytes() const { return m_bytes; }
    int analysed() const { return m_service ? m_service->analysed() : 0; }
    int total() const { return m_service ? m_service->total() : 0; }
    Q_INVOKABLE void reload();
    /// Series listed at most (the bytes count all).
    static constexpr int maxGroups = 200;

Q_SIGNALS:
    void sessionChanged();
    void changed();
    void progressChanged();

private:
    QPointer<core::Session> m_session;
    QPointer<core::SimilarService> m_service;
    bool m_loading = false;
    QVariantList m_groups;
    double m_bytes = 0;
    int m_lastAnalysed = -1;
};

/// Utilities › Insights (Apple §16.5.1).
class InsightsModel : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool reading READ reading NOTIFY progressChanged)
    Q_PROPERTY(int read READ read NOTIFY progressChanged)
    Q_PROPERTY(int total READ total NOTIFY progressChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY summaryChanged)
    Q_PROPERTY(int analysed READ analysed NOTIFY summaryChanged)
    Q_PROPERTY(int withCameraData READ withCameraData NOTIFY summaryChanged)
    Q_PROPERTY(int reviewed READ reviewed NOTIFY summaryChanged)
    Q_PROPERTY(int keepers READ keepers NOTIFY summaryChanged)
    /// Each a list of bars: [{label, filter, count}].
    Q_PROPERTY(QVariantList cameras READ cameras NOTIFY summaryChanged)
    Q_PROPERTY(QVariantList lenses READ lenses NOTIFY summaryChanged)
    Q_PROPERTY(QVariantList focalLengths READ focalLengths NOTIFY summaryChanged)
    Q_PROPERTY(QVariantList apertures READ apertures NOTIFY summaryChanged)
    Q_PROPERTY(QVariantList isos READ isos NOTIFY summaryChanged)
    Q_PROPERTY(QVariantList shutterSpeeds READ shutterSpeeds NOTIFY summaryChanged)
    Q_PROPERTY(QVariantList hours READ hours NOTIFY summaryChanged)
    /// [{label, filter, count (keepers), total, rate}].
    Q_PROPERTY(QVariantList keeperRates READ keeperRates NOTIFY summaryChanged)

public:
    explicit InsightsModel(QObject *parent = nullptr);
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    bool reading() const { return m_service && m_service->reading(); }
    int read() const { return m_service ? m_service->read() : 0; }
    int total() const { return m_service ? m_service->total() : 0; }
    bool loaded() const { return m_loaded; }
    int analysed() const { return m_summary.analysed; }
    int withCameraData() const { return m_summary.withCameraData; }
    int reviewed() const { return m_summary.reviewed; }
    int keepers() const { return m_summary.keepers; }
    QVariantList cameras() const { return m_cameras; }
    QVariantList lenses() const { return m_lenses; }
    QVariantList focalLengths() const { return m_focal; }
    QVariantList apertures() const { return m_apertures; }
    QVariantList isos() const { return m_isos; }
    QVariantList shutterSpeeds() const { return m_shutter; }
    QVariantList hours() const { return m_hours; }
    QVariantList keeperRates() const { return m_rates; }

    Q_INVOKABLE void reload();
    /// Asks for the photos of a bar (answers with `photosReady`).
    Q_INVOKABLE void openPhotos(const QString &filter, const QString &title);

Q_SIGNALS:
    void sessionChanged();
    void progressChanged();
    void summaryChanged();
    /// `key` is a `MediaModel` key (source "ids").
    void photosReady(const QString &title, const QString &key, int count);

private:
    void apply(const domain::InsightsSummary &summary);
    QPointer<core::Session> m_session;
    QPointer<core::InsightsService> m_service;
    domain::InsightsSummary m_summary;
    bool m_loaded = false;
    QVariantList m_cameras, m_lenses, m_focal, m_apertures, m_isos, m_shutter, m_hours, m_rates;
    QHash<QString, QString> m_titles;
    QTimer m_refresh;
};

/// "Edit in…" (Apple §15.2).
class CullEditorsModel : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QVariantList editors READ editors NOTIFY sessionChanged)
    Q_PROPERTY(QVariantList sessions READ sessions NOTIFY sessionsChanged)
    Q_PROPERTY(bool saveAsCopy READ saveAsCopy WRITE setSaveAsCopy NOTIFY saveAsCopyChanged)

public:
    explicit CullEditorsModel(QObject *parent = nullptr);
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    QVariantList editors() const { return m_editors ? m_editors->editors() : QVariantList(); }
    QVariantList sessions() const { return m_editors ? m_editors->sessions() : QVariantList(); }
    bool saveAsCopy() const { return m_editors && m_editors->saveAsCopy(); }
    void setSaveAsCopy(bool copy);
    Q_INVOKABLE void edit(qint64 fileId, const QString &editorId);
    Q_INVOKABLE void done(qint64 fileId);
    Q_INVOKABLE QString localPath(qint64 fileId) const;

Q_SIGNALS:
    void sessionChanged();
    void sessionsChanged();
    void saveAsCopyChanged();
    void message(const QString &text);

private:
    QPointer<core::Session> m_session;
    QPointer<core::CullEditors> m_editors;
};

} // namespace ncp::ui
