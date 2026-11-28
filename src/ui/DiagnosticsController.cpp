// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DiagnosticsController.h"

#include "core/AppModel.h"
#include "core/Diagnostics.h"
#include "domain/Redaction.h"

#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSysInfo>
#include <QtConcurrent/QtConcurrentRun>

using namespace Qt::StringLiterals;

namespace ncp::ui {

DiagnosticsController::DiagnosticsController(core::AppModel *app, QObject *parent)
    : QObject(parent)
    , m_app(app)
{
}

DiagnosticsController *DiagnosticsController::create(QQmlEngine *engine, QJSEngine *)
{
    auto *app = engine->singletonInstance<core::AppModel *>(u"Nextcloud.Photos.Core"_s, u"App"_s);
    auto *controller = new DiagnosticsController(app);
    QJSEngine::setObjectOwnership(controller, QJSEngine::CppOwnership);
    return controller;
}

bool DiagnosticsController::available() const
{
    return !core::Diagnostics::isDisabled();
}

bool DiagnosticsController::keepLog() const
{
    return core::Diagnostics::keepAcrossRestarts();
}

void DiagnosticsController::setKeepLog(bool keep)
{
    if (keep == keepLog())
        return;
    core::Diagnostics::setKeepAcrossRestarts(keep);
    Q_EMIT keepLogChanged();
}

QString DiagnosticsController::suggestedFileName() const
{
    return u"Nextcloud Photos Diagnostics "_s + QDate::currentDate().toString(Qt::ISODate) + u".txt"_s;
}

QString DiagnosticsController::report() const
{
    QString featuresPath;
    const QString head = header(&featuresPath);
    return head + body(featuresPath, core::Diagnostics::secrets());
}

QString DiagnosticsController::header(QString *featuresPath) const
{
    const QStringList secrets = core::Diagnostics::secrets();
    const auto redact = [&](const QString &text) { return domain::Redaction::redact(text, secrets); };
    QStringList lines{
        u"Nextcloud Photos diagnostics"_s,
        u"Created: "_s + QDateTime::currentDateTimeUtc().toString(Qt::ISODate),
        u"App: "_s + QStringLiteral(NCP_VERSION) + u" (Qt "_s + QString::fromLatin1(qVersion()) + u')',
        u"System: "_s + QSysInfo::prettyProductName() + u", kernel "_s + QSysInfo::kernelVersion() + u", "_s +
            QSysInfo::currentCpuArchitecture(),
    };
    if (m_app) {
        lines.append(u"Look: "_s + m_app->desktop());
        lines.append(u"Accounts: "_s + QString::number(m_app->accountList().size()));
        const QVariantMap policy = m_app->property("policy").toMap();
        QStringList managed;
        for (auto it = policy.begin(); it != policy.end(); ++it) {
            if (it.key() != u"managed" && it.value().toBool())
                managed.append(it.key());
        }
        lines.append(u"Policies: "_s + (managed.isEmpty() ? u"none"_s : managed.join(u", "_s)));
        if (auto *session = m_app->session()) {
            const auto &features = session->features();
            lines.append(u"Nextcloud: "_s + features.serverVersion.toString());
            lines.append(u"Photos app: "_s + (features.photosAppVersion.isEmpty() ? u"unknown"_s : features.photosAppVersion));
            QStringList names;
            for (int f = 0; f < int(ServerFeature::Count_); ++f) {
                if (features.has(ServerFeature(f)))
                    names.append(featureName(ServerFeature(f)));
            }
            names.sort();
            lines.append(u"Features: "_s + (names.isEmpty() ? u"none"_s : names.join(u", "_s)));
            lines.append(u"Sync: "_s + redact(session->syncText()));
            lines.append(u"Outbox: "_s + QString::number(session->pendingOperations()) + u" pending, "_s +
                         QString::number(session->failedOperations()) + u" failed"_s);
            if (featuresPath)
                *featuresPath = session->dataDirectory() + u"/features.json"_s;
        }
    }
    return lines.join(u'\n') + u'\n';
}

QString DiagnosticsController::body(const QString &featuresPath, const QStringList &secrets)
{
    const auto redact = [&](const QString &text) { return domain::Redaction::redact(text, secrets); };
    QStringList lines;
    QFile file(featuresPath);
    if (!featuresPath.isEmpty() && file.open(QIODevice::ReadOnly)) {
        lines.append(QString());
        lines.append(u"features.json (folder names and other account details removed):"_s);
        lines.append(redact(QString::fromUtf8(file.readAll())).trimmed());
    }
    const QString log = core::Diagnostics::logText();
    lines.append(QString());
    lines.append(u"Log of this computer (%1 entries). Account names, addresses, file names and tokens are removed."_s.arg(
        log.count(u'\n')));
    lines.append(QString());
    // Redacted again with today's accounts: a line written before an account was added still loses its names. Only the
    // message: time, level and category stay readable.
    for (const auto &line : log.split(u'\n', Qt::SkipEmptyParts)) {
        const qsizetype message = line.indexOf(u"] "_s);
        lines.append(message < 0 ? redact(line) : line.left(message + 2) + redact(line.mid(message + 2)));
    }
    return lines.join(u'\n') + u'\n';
}

bool DiagnosticsController::exportTo(const QString &fileOrUrl)
{
    if (!available() || fileOrUrl.isEmpty())
        return false;
    const QString path = fileOrUrl.startsWith(u"file:"_s) ? QUrl(fileOrUrl).toLocalFile() : fileOrUrl;
    QString featuresPath;
    const QString head = header(&featuresPath);
    const QStringList secrets = core::Diagnostics::secrets();
    auto future = QtConcurrent::run([path, head, featuresPath, secrets] {
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return false;
        file.write((head + body(featuresPath, secrets)).toUtf8());
        return file.commit();
    });
    future.then(this, [this, path](bool ok) { Q_EMIT exported(ok, path); });
    return true;
}

} // namespace ncp::ui
