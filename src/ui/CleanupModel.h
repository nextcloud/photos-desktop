// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Utilities › Clean up (SPEC §7.21, Apple §19.3; Apple §19.3): exact duplicates with the copy suggested to keep, large
// videos, screenshots and screen recordings, read from the index with narrow queries off the GUI thread. Deleting
// goes through the outbox like every delete (to the server's trash bin when it has one).

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QVariant>

namespace ncp::ui {

class CleanupModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    /// [{id, wasted, copies: [{fileId, name, folder, size, preview, isVideo, keep, reason}]}], most wasted first.
    Q_PROPERTY(QVariantList duplicates READ duplicates NOTIFY changed)
    Q_PROPERTY(QVariantList largeVideos READ largeVideos NOTIFY changed)
    /// Screenshots and screen recordings.
    Q_PROPERTY(QVariantList screenshots READ screenshots NOTIFY changed)
    Q_PROPERTY(double duplicateBytes READ duplicateBytes NOTIFY changed)
    Q_PROPERTY(int duplicateCopies READ duplicateCopies NOTIFY changed)
    Q_PROPERTY(double largeVideoBytes READ largeVideoBytes NOTIFY changed)
    Q_PROPERTY(double screenshotBytes READ screenshotBytes NOTIFY changed)
    /// "Up to X can be freed": every file counted once.
    Q_PROPERTY(double totalBytes READ totalBytes NOTIFY changed)

public:
    explicit CleanupModel(QObject *parent = nullptr);
    bool loading() const { return m_loading; }
    QVariantList duplicates() const { return m_duplicates; }
    QVariantList largeVideos() const { return m_largeVideos; }
    QVariantList screenshots() const { return m_screenshots; }
    double duplicateBytes() const { return m_duplicateBytes; }
    int duplicateCopies() const { return m_duplicateCopies; }
    double largeVideoBytes() const { return m_largeVideoBytes; }
    double screenshotBytes() const { return m_screenshotBytes; }
    double totalBytes() const { return m_totalBytes; }

    /// Items listed per section at most (the totals count all).
    static constexpr int maxListed = 300;

    Q_INVOKABLE void reload();
    /// Deletes these files (server trash bin when there is one); the sections are read again.
    Q_INVOKABLE void deleteFiles(const QVariantList &fileIds);

Q_SIGNALS:
    void sessionChanged();
    void changed();

private:
    struct Result;
    static Result compute(const QString &databasePath);

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    bool m_loading = false;
    bool m_again = false;
    QVariantList m_duplicates, m_largeVideos, m_screenshots;
    double m_duplicateBytes = 0, m_largeVideoBytes = 0, m_screenshotBytes = 0, m_totalBytes = 0;
    int m_duplicateCopies = 0;
};

} // namespace ncp::ui
