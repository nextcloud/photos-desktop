// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// "Show Similar" from one photo (Apple §15.5): the alike photos, most alike first, its moment and best shot.

#pragma once

#include "core/InsightsService.h"
#include "core/Session.h"
#include "core/SimilarService.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>
#include <QVariant>

namespace ncp::ui {

/// "Show Similar" from one photo (Apple §15.5): the alike photos, most alike first, its moment and best shot.
class SimilarSearch : public QObject, public SessionBound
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
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAboutToChange() override;
    void sessionAssigned() override;
    void sessionBound() override;
    QPointer<core::SimilarService> m_service;
    qint64 m_fileId = 0;
    core::SimilarService::Result m_result;
    QString m_key;
    bool m_searching = false;
    QTimer m_again;
};

} // namespace ncp::ui
