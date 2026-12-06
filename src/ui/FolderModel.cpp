// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FolderModel.h"

#include "core/Policy.h"
#include "net/Client.h"
#include "net/Http.h"
#include "net/LabelsApi.h"
#include "store/Sqlite.h"

#include <QtConcurrent/QtConcurrentRun>

using namespace Qt::StringLiterals;

namespace ncp::ui {

FolderModel::FolderModel(QObject *parent) : QAbstractListModel(parent) {}

void FolderModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    reload();
}

void FolderModel::setPath(const QString &path)
{
    if (m_path == path)
        return;
    m_path = path;
    Q_EMIT pathChanged();
    reload();
}

QStringList FolderModel::roots() const
{
    if (!m_session)
        return {};
    QStringList result;
    for (QString folder : m_session->features().userConfig.photosSourceFolders) {
        while (folder.size() > 1 && folder.endsWith(u'/'))
            folder.chop(1);
        if (!folder.startsWith(u'/'))
            folder.prepend(u'/');
        if (!result.contains(folder))
            result.append(folder);
    }
    return result;
}

void FolderModel::reload()
{
    const auto generation = ++m_generation;
    if (!m_session) {
        beginResetModel();
        m_rows.clear();
        endResetModel();
        Q_EMIT countChanged();
        return;
    }
    m_loading = true;
    Q_EMIT loadingChanged();
    const auto connection = m_session->connection();
    const QString databasePath = m_session->databasePath();
    const QStringList nomedia = m_session->features().nomediaPaths;
    const QStringList roots = this->roots();
    const QString folder = m_path;
    auto future = QtConcurrent::run([=]() -> std::pair<std::vector<Row>, QString> {
        std::vector<Row> rows;
        QString error;
        try {
            store::AccountStore db(databasePath, store::Database::Mode::ReadOnly);
            store::DiscoverStore labels(db);
            QList<std::pair<QString, QString>> entries; // path, name
            if (folder.isEmpty()) {
                for (const auto &root : roots)
                    entries.append({root, root == u"/" ? QString() : root.section(u'/', -1)});
            } else {
                try {
                    for (const auto &entry : net::LabelsApi(connection).subfolders(folder, nomedia))
                        entries.append({entry.path, entry.name});
                } catch (const net::NetworkError &networkError) {
                    // Offline: the folders the index knows.
                    error = networkError.description();
                    const QString base = folder == u"/" ? QString() : folder;
                    for (const auto &name : labels.subfoldersFromIndex(folder))
                        entries.append({base + u'/' + name, name});
                }
            }
            const bool indexEmpty = db.count() == 0;
            for (const auto &[path, name] : entries) {
                Row row{path, name, labels.folderStats(path)};
                // Only folders with photos or videos (as the web's Folders view), unless the index is still empty.
                if (row.stats.count == 0 && !indexEmpty && !folder.isEmpty())
                    continue;
                rows.push_back(std::move(row));
            }
        } catch (const store::SqlError &sqlError) {
            error = sqlError.message();
        }
        return {std::move(rows), error};
    });
    future.then(this, [this, generation](const std::pair<std::vector<Row>, QString> &result) {
        if (generation != m_generation)
            return;
        beginResetModel();
        m_rows = result.first;
        endResetModel();
        m_loading = false;
        m_error = result.second;
        Q_EMIT countChanged();
        Q_EMIT loadingChanged();
    });
}

int FolderModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant FolderModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_rows.size()))
        return {};
    const auto &row = m_rows[size_t(index.row())];
    switch (role) {
    case PathRole:
        return row.path;
    case NameRole:
        return row.name.isEmpty() ? tr("All files") : row.name;
    case ItemCountRole:
        return row.stats.count;
    case CoverRole:
        return qint64(row.stats.coverFileId.value_or(0));
    case CoverEtagRole:
        return row.stats.coverEtag;
    default:
        return {};
    }
}

QHash<int, QByteArray> FolderModel::roleNames() const
{
    return {{PathRole, "path"},
            {NameRole, "name"},
            {ItemCountRole, "itemCount"},
            {CoverRole, "cover"},
            {CoverEtagRole, "coverEtag"}};
}

} // namespace ncp::ui
