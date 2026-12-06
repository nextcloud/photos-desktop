// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The family library (Apple §16.7.2, Apple §16.7.2): the user picks a folder shared with or by them that they can add
// to (found with a PROPFIND of the top level — `oc:permissions` with C/K, `nc:mount-type` shared/group,
// `oc:share-types` — and the OCS shares lists), the family members (named people of Recognize) and move or copy.
// Suggestions are computed on the device (`domain::FamilySuggestions`): the user's own photos taken on a day and at a
// place the family folder has photos of (its newest 1000, read with a DAV SEARCH scoped to it), and photos the members
// are in. Nothing happens on its own: "Move 14" / "Copy 14" is the confirmation.
//
// Moving goes through the outbox's Move (optimistic, retried, ordered per file); copying is a DAV COPY on a worker
// thread followed by a sync (the outbox has no copy). A name that is taken in the folder gets " 2", " 3"…; a Live
// Photo's motion part goes along under the photo's new name. Decisions (moved, copied, dismissed) are kept in the
// account database (`familyDecision`, migration 10) and never suggested again; the options are per account and device.

#pragma once

#include "core/Session.h"
#include "domain/FamilySuggestions.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QVariant>

namespace ncp::ui {

class FamilyModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// The chosen family folder (user path), empty before setup.
    Q_PROPERTY(QString folder READ folder NOTIFY settingsChanged)
    Q_PROPERTY(QStringList members READ members NOTIFY settingsChanged)
    /// "move" or "copy".
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY settingsChanged)
    Q_PROPERTY(bool configured READ configured NOTIFY settingsChanged)
    /// Whether the family folder is outside the timeline folders (moved photos leave the Library).
    Q_PROPERTY(bool folderOutsideLibrary READ folderOutsideLibrary NOTIFY settingsChanged)
    /// [{path, name, label}] (after `findFolders`).
    Q_PROPERTY(QVariantList folderChoices READ folderChoices NOTIFY choicesChanged)
    /// [{name, count}].
    Q_PROPERTY(QVariantList people READ people NOTIFY choicesChanged)
    Q_PROPERTY(bool searchingFolders READ searchingFolders NOTIFY choicesChanged)
    /// [{id, title, subtitle, fileIds (csv), count, previews: [url…]}], newest first.
    Q_PROPERTY(QVariantList suggestions READ suggestions NOTIFY suggestionsChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY suggestionsChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString progressText READ progressText NOTIFY busyChanged)
    Q_PROPERTY(int dismissedCount READ dismissedCount NOTIFY suggestionsChanged)

public:
    explicit FamilyModel(QObject *parent = nullptr);

    QString folder() const;
    QStringList members() const;
    QString mode() const;
    void setMode(const QString &mode);
    bool configured() const { return !folder().isEmpty(); }
    bool folderOutsideLibrary() const;
    QVariantList folderChoices() const { return m_folderChoices; }
    QVariantList people() const { return m_people; }
    bool searchingFolders() const { return m_searchingFolders; }
    QVariantList suggestions() const { return m_suggestions; }
    bool loading() const { return m_loading; }
    bool busy() const { return m_busy; }
    QString progressText() const { return m_progressText; }
    int dismissedCount() const;

    /// Looks for folders that qualify (shared with or by the user, writable) and the named people.
    Q_INVOKABLE void findFolders();
    /// Chooses the family folder; another folder than before forgets the decisions.
    Q_INVOKABLE void setFolder(const QString &path);
    Q_INVOKABLE void setMembers(const QStringList &names);
    Q_INVOKABLE void refresh();
    /// Moves or copies photos (the mode) into the family folder and remembers the decision.
    Q_INVOKABLE void share(const QVariantList &fileIds);
    /// "Don't suggest these photos again".
    Q_INVOKABLE void dismiss(const QVariantList &fileIds);
    /// "Suggest Dismissed Photos Again".
    Q_INVOKABLE void forgetDismissed();
    /// The file ids of a suggestion as a list (for `share`).
    Q_INVOKABLE QVariantList idsOf(const QString &csv) const;

    /// A free name in a folder: "IMG_1.jpg", then "IMG_1 2.jpg", "IMG_1 3.jpg"… (the Apple app's rule).
    static QString freeName(const QString &name, const QSet<QString> &taken);

Q_SIGNALS:
    void sessionChanged();
    void settingsChanged();
    void choicesChanged();
    void suggestionsChanged();
    void busyChanged();
    void shared(int count, bool moved, const QString &folder);
    void failed(const QString &message);

private:
    QString setting(const QString &key) const;
    void setSetting(const QString &key, const QString &value);

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    QVariantList m_folderChoices;
    QVariantList m_people;
    bool m_searchingFolders = false;
    QVariantList m_suggestions;
    bool m_loading = false;
    bool m_again = false;
    bool m_busy = false;
    QString m_progressText;
};

} // namespace ncp::ui
