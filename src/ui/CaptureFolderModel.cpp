// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CaptureFolderModel.h"

#include "net/Client.h"
#include "net/LabelsApi.h"

#include <QtConcurrent/QtConcurrentRun>

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
struct Listing
{
    QString path;
    std::vector<net::FolderEntry> folders;
    QString error;
    bool missing = false;
};
} // namespace

CaptureFolderModel::CaptureFolderModel(QObject *parent)
    : QObject(parent)
{
}

void CaptureFolderModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    load(true);
}

QString CaptureFolderModel::normalized(const QString &path)
{
    QStringList parts;
    for (const auto &part : path.split(u'/', Qt::SkipEmptyParts)) {
        if (part == u"." || part == u"..")
            continue;
        parts.append(part);
    }
    return u'/' + parts.join(u'/');
}

QString CaptureFolderModel::nameProblem(const QString &name)
{
    if (name.trimmed().isEmpty())
        return tr("Enter a name.");
    if (name == u"." || name == u"..")
        return tr("This name is not allowed.");
    if (name.contains(u'/') || name.contains(u'\\'))
        return tr("A folder name cannot contain “/” or “\\”.");
    if (name != name.trimmed())
        return tr("A folder name cannot start or end with a space.");
    return {};
}

QVariantList CaptureFolderModel::crumbs() const
{
    QVariantList list;
    list.append(QVariantMap{{u"name"_s, tr("All Files")}, {u"path"_s, u"/"_s}});
    QString path;
    for (const auto &part : m_path.split(u'/', Qt::SkipEmptyParts)) {
        path += u'/' + part;
        list.append(QVariantMap{{u"name"_s, part}, {u"path"_s, path}});
    }
    return list;
}

void CaptureFolderModel::open(const QString &path)
{
    const QString clean = normalized(path);
    if (clean != m_path) {
        m_path = clean;
        Q_EMIT pathChanged();
    }
    load(true);
}

void CaptureFolderModel::up()
{
    if (m_path == u"/")
        return;
    open(m_path.section(u'/', 0, -2));
}

void CaptureFolderModel::reload()
{
    load(false);
}

void CaptureFolderModel::load(bool fallbackToParent)
{
    const auto generation = ++m_generation;
    if (!m_session) {
        m_folders.clear();
        m_loading = false;
        Q_EMIT foldersChanged();
        return;
    }
    m_loading = true;
    m_error.clear();
    Q_EMIT foldersChanged();
    const auto connection = m_session->connection();
    const QString start = m_path;
    QtConcurrent::run([connection, start, fallbackToParent] {
        Listing listing;
        listing.path = start;
        net::LabelsApi api(connection);
        for (;;) {
            try {
                listing.folders = api.subfolders(listing.path, {});
                return listing;
            } catch (const net::NetworkError &error) {
                // A destination that does not exist yet (the upload creates it): show where it would go.
                if (error.kind() == net::NetworkError::Kind::NotFound && fallbackToParent && listing.path != u"/") {
                    listing.missing = true;
                    listing.path = listing.path.section(u'/', 0, -2);
                    if (listing.path.isEmpty())
                        listing.path = u"/"_s;
                    continue;
                }
                listing.error = error.description();
                return listing;
            }
        }
    }).then(this, [this, generation](const Listing &listing) {
        if (generation != m_generation)
            return;
        m_loading = false;
        m_error = listing.error;
        if (listing.path != m_path) {
            m_path = listing.path;
            Q_EMIT pathChanged();
        }
        m_folders.clear();
        for (const auto &folder : listing.folders)
            m_folders.append(QVariantMap{{u"name"_s, folder.name}, {u"path"_s, folder.path}});
        Q_EMIT foldersChanged();
    });
}

void CaptureFolderModel::createFolder(const QString &name)
{
    if (!m_session)
        return;
    if (const QString problem = nameProblem(name); !problem.isEmpty()) {
        m_error = problem;
        Q_EMIT foldersChanged();
        return;
    }
    const auto connection = m_session->connection();
    const QString target = normalized(m_path + u'/' + name);
    m_loading = true;
    Q_EMIT foldersChanged();
    QtConcurrent::run([connection, target]() -> QString {
        try {
            net::DavClient dav(connection);
            net::Request request;
            request.method = "MKCOL";
            request.url = connection.filesUrl(target);
            const auto response = dav.send(request);
            if (response.status == 405)
                return {}; // there already: just open it
            net::HttpClient::throwIfError(response);
            return {};
        } catch (const net::NetworkError &error) {
            return error.description();
        }
    }).then(this, [this, target](const QString &error) {
        if (!error.isEmpty()) {
            m_loading = false;
            m_error = error;
            Q_EMIT foldersChanged();
            return;
        }
        Q_EMIT folderCreated(target);
        open(target);
    });
}

} // namespace ncp::ui
