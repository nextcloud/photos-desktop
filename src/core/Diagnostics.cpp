// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Diagnostics.h"

#include "domain/Redaction.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>

#include <atomic>
#include <memory>

using namespace Qt::StringLiterals;

namespace ncp::core {

// MARK: - RotatingLog

RotatingLog::RotatingLog(QString directory, qint64 maxBytes, int rotations)
    : m_directory(std::move(directory))
    , m_maxBytes(maxBytes)
    , m_rotations(std::max(0, rotations))
{
}

QString RotatingLog::current() const
{
    return m_directory + u"/diagnostics.log"_s;
}

QString RotatingLog::rotated(int index) const
{
    return m_directory + u"/diagnostics."_s + QString::number(index) + u".log"_s;
}

void RotatingLog::rotate()
{
    QFile::remove(rotated(m_rotations));
    for (int index = m_rotations - 1; index >= 1; --index)
        QFile::rename(rotated(index), rotated(index + 1));
    if (m_rotations > 0)
        QFile::rename(current(), rotated(1));
    else
        QFile::remove(current());
}

void RotatingLog::append(const QString &line)
{
    // A single line never fills a file (cut to a quarter of it).
    const QByteArray data = line.left(int(m_maxBytes / 4)).toUtf8() + '\n';
    QMutexLocker lock(&m_mutex);
    QDir().mkpath(m_directory);
    const qint64 size = QFileInfo(current()).size();
    if (size > 0 && size + data.size() > m_maxBytes)
        rotate();
    QFile file(current());
    if (file.open(QIODevice::WriteOnly | QIODevice::Append))
        file.write(data);
}

QStringList RotatingLog::files() const
{
    QStringList result;
    for (int index = m_rotations; index >= 1; --index) {
        if (QFileInfo::exists(rotated(index)))
            result.append(rotated(index));
    }
    if (QFileInfo::exists(current()))
        result.append(current());
    return result;
}

QString RotatingLog::readAll() const
{
    QMutexLocker lock(&m_mutex);
    QString text;
    for (const auto &path : files()) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly))
            text += QString::fromUtf8(file.readAll());
    }
    return text;
}

void RotatingLog::removeAll()
{
    QMutexLocker lock(&m_mutex);
    for (const auto &path : files())
        QFile::remove(path);
}

// MARK: - Message handler

namespace Diagnostics {

namespace {
struct State
{
    QMutex mutex;
    QStringList secrets;
    std::unique_ptr<RotatingLog> log;
    QtMessageHandler previous = nullptr;
    std::atomic<bool> disabled{false};
};

State &state()
{
    static State s;
    return s;
}

thread_local bool insideHandler = false;

QString levelName(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:
        return u"debug"_s;
    case QtInfoMsg:
        return u"info"_s;
    case QtWarningMsg:
        return u"warning"_s;
    case QtCriticalMsg:
        return u"error"_s;
    case QtFatalMsg:
        return u"fault"_s;
    }
    return u"log"_s;
}

void handler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    auto &s = state();
    if (!insideHandler && !s.disabled.load()) {
        insideHandler = true;
        QStringList secrets;
        RotatingLog *log = nullptr;
        {
            QMutexLocker lock(&s.mutex);
            secrets = s.secrets;
            log = s.log.get();
        }
        // Debug messages only when their category is turned on (QT_LOGGING_RULES), as on the console.
        if (log) {
            const QString category = QString::fromLatin1(context.category ? context.category : "default");
            log->append(formatLine(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs), levelName(type), category,
                                   message, secrets));
        }
        insideHandler = false;
    }
    if (s.previous)
        s.previous(type, context, message);
}
} // namespace

QString formatLine(const QString &time, const QString &level, const QString &category, const QString &message,
                   const QStringList &secrets)
{
    QString text = domain::Redaction::redact(message, secrets);
    text.replace(u'\n', u' ');
    return time + u' ' + level + u" ["_s + category + u"] "_s + text;
}

void install(const QString &directory, bool disabled)
{
    auto &s = state();
    s.disabled = disabled;
    {
        QMutexLocker lock(&s.mutex);
        s.log = std::make_unique<RotatingLog>(directory);
        // Turned off by the user: the log of this run only; by the organisation: no log at all.
        if (disabled || !keepAcrossRestarts())
            s.log->removeAll();
    }
    if (!s.previous)
        s.previous = qInstallMessageHandler(handler);
    if (!disabled)
        qInfo("Nextcloud Photos %s started (Qt %s)", NCP_VERSION, qVersion());
}

bool isDisabled()
{
    return state().disabled.load();
}

void setSecrets(const QStringList &secrets)
{
    QMutexLocker lock(&state().mutex);
    state().secrets = secrets;
}

QStringList secrets()
{
    QMutexLocker lock(&state().mutex);
    return state().secrets;
}

bool keepAcrossRestarts()
{
    return QSettings().value(u"diagnostics/keepLog"_s, true).toBool();
}

void setKeepAcrossRestarts(bool keep)
{
    QSettings().setValue(u"diagnostics/keepLog"_s, keep);
}

QString logText()
{
    QMutexLocker lock(&state().mutex);
    return state().log ? state().log->readAll() : QString();
}

} // namespace Diagnostics

} // namespace ncp::core
