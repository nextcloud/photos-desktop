// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// A folder browser for the user's files on the server (SPEC-2026-11-27 §8.4 Upload dialog, the backup destination
// §8.1.1): one PROPFIND (Depth 1) per folder shown, a breadcrumb from the root, "New Folder" (MKCOL). The network work
// runs off the GUI thread; answers for a folder that is no longer shown are dropped.

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QVariant>

namespace ncp::ui {

class CaptureFolderModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QString path READ path NOTIFY pathChanged)
    /// `[{name, path}]` from the root (named "Files" / the user's home) to the folder shown.
    Q_PROPERTY(QVariantList crumbs READ crumbs NOTIFY pathChanged)
    /// `[{name, path}]` of the subfolders, sorted by name; hidden folders left out.
    Q_PROPERTY(QVariantList folders READ folders NOTIFY foldersChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY foldersChanged)
    Q_PROPERTY(QString error READ error NOTIFY foldersChanged)

public:
    explicit CaptureFolderModel(QObject *parent = nullptr);

    QString path() const { return m_path; }
    QVariantList crumbs() const;
    QVariantList folders() const { return m_folders; }
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }

    /// Shows a folder (`/Photos/2026`). A folder that does not exist yet shows its nearest existing parent.
    Q_INVOKABLE void open(const QString &path);
    Q_INVOKABLE void up();
    Q_INVOKABLE void reload();
    /// Creates `name` in the folder shown and opens it; `error` says why not.
    Q_INVOKABLE void createFolder(const QString &name);

    /// `/a//b/` → `/a/b`; empty → `/`.
    static QString normalized(const QString &path);
    /// Why a folder name cannot be used (empty when it can): empty, `.`/`..`, `/` or `\`, leading/trailing spaces.
    Q_INVOKABLE static QString nameProblem(const QString &name);

Q_SIGNALS:
    void sessionChanged();
    void pathChanged();
    void foldersChanged();
    void folderCreated(const QString &path);

private:
    void load(bool fallbackToParent);

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    QString m_path = QStringLiteral("/");
    QVariantList m_folders;
    bool m_loading = false;
    QString m_error;
    quint64 m_generation = 0;
};

} // namespace ncp::ui
