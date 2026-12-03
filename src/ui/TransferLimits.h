// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// media-finish: Settings › Backup / Uploads › Bandwidth (SPEC §7.17.2). The user's choice per direction — no limit,
// automatic (limited only on a metered connection), or a limit in KB/s — kept in QSettings and applied to the app-wide
// limiters of `net::Bandwidth` (uploads through `net::Uploader`, manual and backup; file downloads). Created at start
// (main.cpp) so the limits apply before the settings are ever opened.

#pragma once

#include "net/Bandwidth.h"

#include <QObject>
#include <QQmlEngine>

namespace ncp::ui {

class TransferLimits : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(TransferLimits)
    QML_SINGLETON
    /// "none", "automatic", "limit".
    Q_PROPERTY(QString uploadMode READ uploadMode WRITE setUploadMode NOTIFY changed)
    Q_PROPERTY(int uploadLimit READ uploadLimit WRITE setUploadLimit NOTIFY changed)
    Q_PROPERTY(QString downloadMode READ downloadMode WRITE setDownloadMode NOTIFY changed)
    Q_PROPERTY(int downloadLimit READ downloadLimit WRITE setDownloadLimit NOTIFY changed)
    Q_PROPERTY(bool metered READ metered NOTIFY changed)
    /// What applies now, e.g. "Uploads: 500 KB/s (metered connection) · Downloads: no limit".
    Q_PROPERTY(QString summary READ summary NOTIFY changed)
    Q_PROPERTY(int automaticUploadLimit READ automaticUploadLimit CONSTANT)
    Q_PROPERTY(int automaticDownloadLimit READ automaticDownloadLimit CONSTANT)

public:
    static TransferLimits *instance();
    static TransferLimits *create(QQmlEngine *, QJSEngine *);

    QString uploadMode() const { return net::Bandwidth::toString(m_uploadMode); }
    void setUploadMode(const QString &mode);
    int uploadLimit() const { return m_uploadLimit; }
    void setUploadLimit(int kbps);
    QString downloadMode() const { return net::Bandwidth::toString(m_downloadMode); }
    void setDownloadMode(const QString &mode);
    int downloadLimit() const { return m_downloadLimit; }
    void setDownloadLimit(int kbps);
    bool metered() const { return m_metered; }
    QString summary() const;
    int automaticUploadLimit() const { return net::Bandwidth::automaticUploadKBps; }
    int automaticDownloadLimit() const { return net::Bandwidth::automaticDownloadKBps; }

    /// Automation: pretend a metered connection (`-1`: the system's answer again).
    Q_INVOKABLE void simulateMetered(int metered);

Q_SIGNALS:
    void changed();

private:
    explicit TransferLimits(QObject *parent = nullptr);
    void save();
    void apply();
    QString describe(net::Bandwidth::Mode mode, int limit, bool upload) const;

    net::Bandwidth::Mode m_uploadMode = net::Bandwidth::Mode::None;
    net::Bandwidth::Mode m_downloadMode = net::Bandwidth::Mode::None;
    int m_uploadLimit = 1000;
    int m_downloadLimit = 5000;
    bool m_systemMetered = false;
    int m_simulated = -1;
    bool m_metered = false;
};

} // namespace ncp::ui
