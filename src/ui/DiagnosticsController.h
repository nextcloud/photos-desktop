// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// `Diagnostics` in QML (SPEC §4.5): the "Keep log across restarts" switch and "Export Diagnostics…", which writes one
// redacted text bundle: versions, platform, policy flags, the server's features (features.json) and the kept log.

#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QUrl>

namespace ncp::core {
class AppModel;
}

namespace ncp::ui {

class DiagnosticsController : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Diagnostics)
    QML_SINGLETON
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool keepLog READ keepLog WRITE setKeepLog NOTIFY keepLogChanged)
    Q_PROPERTY(QString suggestedFileName READ suggestedFileName CONSTANT)

public:
    explicit DiagnosticsController(core::AppModel *app, QObject *parent = nullptr);
    static DiagnosticsController *create(QQmlEngine *engine, QJSEngine *);

    /// False when the organisation turned logging off (policy `disable_log`).
    bool available() const;
    bool keepLog() const;
    void setKeepLog(bool keep);
    QString suggestedFileName() const;

    /// The bundle's text (for tests and the export).
    QString report() const;
    /// Writes the bundle to a local file or `file:` URL off the GUI thread; answers with `exported`.
    Q_INVOKABLE bool exportTo(const QString &fileOrUrl);

Q_SIGNALS:
    void keepLogChanged();
    void exported(bool ok, const QString &path);

private:
    /// Versions, platform, policy flags and features (GUI thread); the path of the session's features.json.
    QString header(QString *featuresPath) const;
    /// features.json and the kept log (any thread).
    static QString body(const QString &featuresPath, const QStringList &secrets);
    core::AppModel *m_app;
};

} // namespace ncp::ui
