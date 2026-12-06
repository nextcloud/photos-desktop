// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Wallpaper and lock-screen shuffle (SPEC-2026-11-27 §8.8; Apple §15.4 desktop pictures, §15.8.4, §16.7.4): Settings ›
// Wallpaper picks a source (album, person, memory, favourites, photo of the day), an interval (hourly, daily) and the
// targets (desktop, lock screen, both). While the app runs (also with no window, from the tray) a timer changes the
// picture at each new time slot — slots are counted from 1970, so a restart continues where it was. The picture is the
// photo's 4096 px preview (never an original, never an archived photo) cut to the screen's shape and size, saved as a
// JPEG in the app's data folder (`wallpaper/`); only the current and the previous file are kept.

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>

namespace ncp::ui {

class AmbientWallpaper : public QObject, public SessionBound
{
    Q_OBJECT
    QML_NAMED_ELEMENT(AmbientWallpaper)
    QML_SINGLETON
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY settingsChanged)
    /// "favorites", "album", "person", "memory", "photoOfDay".
    Q_PROPERTY(QString source READ source NOTIFY settingsChanged)
    Q_PROPERTY(QString sourceKey READ sourceKey NOTIFY settingsChanged)
    Q_PROPERTY(QString sourceTitle READ sourceTitle NOTIFY settingsChanged)
    /// "hourly" or "daily".
    Q_PROPERTY(QString interval READ interval WRITE setInterval NOTIFY settingsChanged)
    /// 1 desktop, 2 lock screen, 3 both.
    Q_PROPERTY(int targets READ targets WRITE setTargets NOTIFY settingsChanged)
    Q_PROPERTY(bool shuffle READ shuffle WRITE setShuffle NOTIFY settingsChanged)
    Q_PROPERTY(bool canSetDesktop READ canSetDesktop CONSTANT)
    Q_PROPERTY(bool canSetLockScreen READ canSetLockScreen CONSTANT)
    Q_PROPERTY(QString systemNote READ systemNote CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY stateChanged)
    /// The file now on the desktop (for the preview in Settings).
    Q_PROPERTY(QString currentFile READ currentFile NOTIFY stateChanged)
    Q_PROPERTY(qint64 currentFileId READ currentFileId NOTIFY stateChanged)

public:
    static AmbientWallpaper *instance();
    static AmbientWallpaper *create(QQmlEngine *, QJSEngine *);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    QString source() const { return m_source; }
    QString sourceKey() const { return m_sourceKey; }
    QString sourceTitle() const { return m_sourceTitle; }
    QString interval() const { return m_interval; }
    void setInterval(const QString &value);
    int targets() const { return m_targets; }
    void setTargets(int value);
    bool shuffle() const { return m_shuffle; }
    void setShuffle(bool value);
    bool canSetDesktop() const;
    bool canSetLockScreen() const;
    QString systemNote() const;
    bool busy() const { return m_busy; }
    QString statusText() const { return m_statusText; }
    QString currentFile() const { return m_currentFile; }
    qint64 currentFileId() const { return m_currentFileId; }

    /// Chooses the source (the key is an album id, a person's name or a memory id; the title is shown in Settings).
    Q_INVOKABLE void setSource(const QString &source, const QString &key, const QString &title);
    /// The next photo now (Settings, the tray), without waiting for the next slot.
    Q_INVOKABLE void nextPicture();
    /// One photo now ("Use as Wallpaper"), without changing the shuffle.
    Q_INVOKABLE void useNow(qint64 fileId);
    /// The folder of the prepared pictures.
    static QString folder();
    /// The album the Windows screen saver shows (SPEC-2026-11-27 §8.8): stored with the account's database and preview
    /// cache, which the screen saver reads without network (`screensaver/…` in the app's settings).
    Q_INVOKABLE void setScreensaverAlbum(const QString &albumId, const QString &title);
    Q_INVOKABLE QString screensaverAlbumTitle() const;
    Q_INVOKABLE QString screensaverAlbumId() const;
    /// win-verify: Windows lists screen savers from its system folder only; this makes `NextcloudPhotos.scr` next to the
    /// app the current one and opens Windows' screen saver settings (`desk.cpl,InstallScreenSaver`, as "Install" in
    /// Explorer's menu of a .scr does). False where there is no screen saver (other systems, a build without it).
    Q_INVOKABLE bool openScreensaverSettings() const;

Q_SIGNALS:
    void sessionChanged();
    void settingsChanged();
    void stateChanged();
    void message(const QString &text);

private:
    explicit AmbientWallpaper(QObject *parent = nullptr);
    void save();
    void tick();
    /// `step` > 0: that many photos further than the slot says (Next Picture).
    void change(int step, qint64 onlyFileId = 0);
    void apply(const QString &file, qint64 fileId, quint64 generation);
    void setStatus(const QString &text, bool busy);
    double intervalSeconds() const;

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    bool m_enabled = false;
    QString m_source = QStringLiteral("favorites");
    QString m_sourceKey;
    QString m_sourceTitle;
    QString m_interval = QStringLiteral("daily");
    int m_targets = 1;
    bool m_shuffle = true;
    qint64 m_appliedSlot = -1;
    QString m_appliedSource;
    int m_offset = 0;
    bool m_busy = false;
    QString m_statusText;
    QString m_currentFile;
    qint64 m_currentFileId = 0;
    QTimer m_timer;
    quint64 m_generation = 0;
    QMetaObject::Connection m_loaded;
    QMetaObject::Connection m_failed;
};

} // namespace ncp::ui
