// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-shell: uploads handed over from outside in quick succession become one request (SPEC-2026-11-27 §8.4). Explorer
// starts the classic "Upload to Nextcloud Photos" verb once per selected file (`MultiSelectModel=Player` only lifts the
// limit of 15 items), so a selection of 40 photos arrives as 40 launches; without batching that would be 40 Upload
// dialogs. Paths with the same album and folder that arrive within a short quiet time (at most a few seconds in all)
// are collected and passed on together, in their order, without duplicates.

#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <vector>

namespace ncp::core {

class ShellUploadBatcher : public QObject
{
    Q_OBJECT
public:
    using Sink = std::function<void(const QStringList &paths, const QString &albumName, const QString &folder)>;

    /// `quietMs`: how long to wait for more after the last arrival; `maxWaitMs`: how long the first may wait at most.
    explicit ShellUploadBatcher(Sink sink, int quietMs = 400, int maxWaitMs = 2500, QObject *parent = nullptr);

    void add(const QStringList &paths, const QString &albumName = {}, const QString &folder = {});
    /// Passes everything collected on now.
    void flush();
    int pendingBatches() const { return int(m_batches.size()); }

private:
    struct Batch
    {
        QStringList paths;
        QString albumName;
        QString folder;
    };
    Sink m_sink;
    int m_quietMs;
    int m_maxWaitMs;
    std::vector<Batch> m_batches;
    QTimer m_timer;
    QElapsedTimer m_since;
};

} // namespace ncp::core
