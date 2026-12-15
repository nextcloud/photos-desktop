// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LibraryImportModel.h"

#include "core/QuitGuard.h"
#include "store/OrganizeStore.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QUrl>

Q_LOGGING_CATEGORY(lcLibraryImportUi, "ncp.ui.libraryimport")

using namespace Qt::StringLiterals;

namespace ncp::ui {

LibraryImportModel::LibraryImportModel(QObject *parent)
    : QObject(parent)
{
    // Quit asks first while the import runs (core::QuitGuard); the journal lets it go on later.
    core::QuitGuard::add(this, [this] {
        return m_phase == u"running" ? tr("A library import is still running. You can continue it the next time you "
                                          "start Nextcloud Photos.")
                                     : QString();
    });
    m_job = new backup::LibraryImportJob;
    m_job->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_job, &QObject::deleteLater);
    connect(this, &LibraryImportModel::scanRequested, m_job, &backup::LibraryImportJob::scan);
    connect(this, &LibraryImportModel::runRequested, m_job, &backup::LibraryImportJob::run);
    connect(m_job, &backup::LibraryImportJob::planned, this, [this](const QVariantMap &plan) {
        m_plan = plan;
        Q_EMIT planChanged();
        if (m_phase != u"scanning")
            return;
        if (m_startAfterScan && plan.value(u"total"_s).toInt() > 0) {
            m_startAfterScan = false;
            start();
            return;
        }
        m_startAfterScan = false;
        setPhase(m_sources.isEmpty() ? u"start"_s : u"ready"_s);
    });
    connect(m_job, &backup::LibraryImportJob::progress, this, [this](const QVariantMap &progress) {
        m_progress = progress;
        Q_EMIT progressChanged();
    });
    connect(m_job, &backup::LibraryImportJob::finished, this, [this](const QVariantMap &summary, bool stopped, const QString &error) {
        m_result = summary;
        Q_EMIT resultChanged();
        if (stopped) {
            setPhase(u"paused"_s, error);
        } else {
            setPhase(u"done"_s);
            if (m_session)
                Q_EMIT m_session->albumsRefreshRequested(true);
        }
        loadUnfinished();
    });
    m_thread.setObjectName(u"LibraryImport"_s);
    m_thread.start();
}

LibraryImportModel::~LibraryImportModel()
{
    m_job->requestStop();
    m_thread.quit();
    m_thread.wait(10'000);
}

void LibraryImportModel::sessionAssigned()
{
    if (m_session && m_destination.isEmpty()) {
        m_destination = m_session->features().userConfig.photosLocation;
        if (m_destination.isEmpty())
            m_destination = u"/Photos"_s;
        Q_EMIT destinationChanged();
    }
    loadUnfinished();
}

bool LibraryImportModel::zipAvailable() const
{
    return backup::LibraryImportZip::available();
}

void LibraryImportModel::setPhase(const QString &phase, const QString &error)
{
    m_phase = phase;
    m_error = error;
    Q_EMIT phaseChanged();
}

void LibraryImportModel::setDestination(const QString &destination)
{
    QString clean = destination.trimmed();
    if (!clean.startsWith(u'/'))
        clean.prepend(u'/');
    if (clean == m_destination)
        return;
    m_destination = clean;
    Q_EMIT destinationChanged();
}

void LibraryImportModel::setByYear(bool value)
{
    if (m_byYear == value)
        return;
    m_byYear = value;
    Q_EMIT destinationChanged();
}

bool LibraryImportModel::outsideTimeline() const
{
    if (!m_session)
        return false;
    const QStringList folders = m_session->features().userConfig.photosSourceFolders;
    if (folders.isEmpty())
        return false;
    for (QString folder : folders) {
        if (folder.isEmpty() || folder == u"/")
            return false;
        if (!folder.endsWith(u'/'))
            folder += u'/';
        if ((m_destination + u'/').startsWith(folder))
            return false;
    }
    return true;
}

backup::LibraryImportOptions LibraryImportModel::options() const
{
    backup::LibraryImportOptions options;
    options.sources = m_sources;
    options.destination = m_destination;
    options.byYear = m_byYear;
    if (m_session) {
        options.connection = m_session->connection();
        options.features = m_session->features();
        options.databasePath = m_session->databasePath();
        options.scratchDirectory = QDir(m_session->dataDirectory()).filePath(u"import-scratch"_s);
        options.reportDirectory = QDir(m_session->dataDirectory()).filePath(u"import-reports"_s);
        QDir().mkpath(options.scratchDirectory);
    }
    return options;
}

void LibraryImportModel::rescan()
{
    if (m_sources.isEmpty()) {
        m_plan.clear();
        Q_EMIT planChanged();
        setPhase(u"start"_s);
        return;
    }
    setPhase(u"scanning"_s);
    Q_EMIT scanRequested(options());
}

void LibraryImportModel::addSources(const QVariantList &pathsOrUrls)
{
    if (m_phase == u"running")
        return;
    for (const auto &value : pathsOrUrls) {
        const QUrl url = value.toUrl();
        QString path = url.isLocalFile() ? url.toLocalFile() : value.toString();
        if (path.startsWith(u"file:"_s))
            path = QUrl(path).toLocalFile();
        path = QDir::cleanPath(path);
        if (!path.isEmpty() && QFileInfo::exists(path) && !m_sources.contains(path))
            m_sources.append(path);
    }
    Q_EMIT sourcesChanged();
    rescan();
}

void LibraryImportModel::removeSource(int index)
{
    if (m_phase == u"running" || index < 0 || index >= m_sources.size())
        return;
    m_sources.removeAt(index);
    Q_EMIT sourcesChanged();
    rescan();
}

void LibraryImportModel::clearSources()
{
    if (m_phase == u"running")
        return;
    m_sources.clear();
    Q_EMIT sourcesChanged();
    rescan();
}

void LibraryImportModel::start()
{
    if (!m_session || m_plan.value(u"total"_s).toInt() == 0 || m_phase == u"running")
        return;
    m_result.clear();
    Q_EMIT resultChanged();
    m_progress = {{u"done"_s, 0}, {u"total"_s, m_plan.value(u"total"_s)}};
    Q_EMIT progressChanged();
    setPhase(u"running"_s);
    // The destination may have changed since the plan was made.
    Q_EMIT scanRequested(options());
    Q_EMIT runRequested();
}

void LibraryImportModel::pause()
{
    if (m_phase == u"running")
        m_job->requestStop();
}

void LibraryImportModel::resume()
{
    if (m_phase == u"paused" || m_phase == u"ready") {
        setPhase(u"running"_s);
        Q_EMIT runRequested();
    }
}

void LibraryImportModel::loadUnfinished()
{
    QVariantMap unfinished;
    if (m_session) {
        try {
            if (const auto run = store::Organize::unfinishedImportRun(m_session->store().db())) {
                unfinished = {{u"key"_s, run->key},
                              {u"sources"_s, run->sources},
                              {u"destination"_s, run->destination},
                              {u"createdAt"_s, run->createdAt}};
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcLibraryImportUi) << error.message();
        }
    }
    if (unfinished != m_unfinished) {
        m_unfinished = unfinished;
        Q_EMIT unfinishedChanged();
    }
}

void LibraryImportModel::resumeUnfinished()
{
    if (m_unfinished.isEmpty() || m_phase == u"running")
        return;
    m_sources = m_unfinished.value(u"sources"_s).toStringList();
    const QString destination = m_unfinished.value(u"destination"_s).toString();
    if (!destination.isEmpty())
        setDestination(destination);
    Q_EMIT sourcesChanged();
    m_startAfterScan = true;
    rescan();
}

void LibraryImportModel::discardUnfinished()
{
    if (!m_session || m_unfinished.isEmpty())
        return;
    try {
        store::Organize::removeImportRun(m_session->store().db(), m_unfinished.value(u"key"_s).toString());
    } catch (const store::SqlError &error) {
        qCWarning(lcLibraryImportUi) << error.message();
    }
    loadUnfinished();
}

void LibraryImportModel::reset()
{
    if (m_phase == u"running")
        return;
    m_sources.clear();
    m_plan.clear();
    m_result.clear();
    m_progress.clear();
    Q_EMIT sourcesChanged();
    Q_EMIT planChanged();
    Q_EMIT resultChanged();
    Q_EMIT progressChanged();
    setPhase(u"start"_s);
}

void LibraryImportModel::openReport() const
{
    const QString path = m_result.value(u"reportPath"_s).toString();
    if (QFileInfo::exists(path))
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

QString LibraryImportModel::reasonText(const QString &reason) const
{
    if (reason == u"deleted")
        return tr("In the service's trash");
    if (reason == u"unsupportedType")
        return tr("Files Photos cannot show");
    if (reason == u"listedWithoutFile")
        return tr("Listed in the export without a file (Advanced Data Protection)");
    if (reason == u"unreadableArchive")
        return tr("ZIP files that could not be read");
    return reason;
}

} // namespace ncp::ui
