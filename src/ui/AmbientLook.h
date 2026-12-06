// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Colour from the photo and living album covers for QML (SPEC-2026-11-27 §7.1 row §16.8; Apple §16.8.1, §16.8.2):
// - the photo's dominant colour from its BlurHash (8×8, no extra network), toned for the viewer's backdrop and the
//   album header's wash (≥ 7:1 against the text on it); none with the system's increased contrast;
// - the few key photos an album card cross-fades between (its cover first), computed off the GUI thread;
// - the system's Reduce Motion (covers stay still, cross-fades become cuts) and the settings of Settings › Appearance
//   (`look/…`: viewer background "photo" or "black", tinted headers, living covers).

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QColor>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QSet>
#include <QTimer>
#include <QVariant>

namespace ncp::ui {

class AmbientLook : public QObject, public SessionBound
{
    Q_OBJECT
    QML_NAMED_ELEMENT(AmbientLook)
    QML_SINGLETON
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool reduceMotion READ reduceMotion CONSTANT)
    Q_PROPERTY(bool increaseContrast READ increaseContrast NOTIFY contrastChanged)
    Q_PROPERTY(QString viewerBackground READ viewerBackground WRITE setViewerBackground NOTIFY settingsChanged)
    Q_PROPERTY(bool tintHeaders READ tintHeaders WRITE setTintHeaders NOTIFY settingsChanged)
    Q_PROPERTY(bool livingCovers READ livingCovers WRITE setLivingCovers NOTIFY settingsChanged)
    /// Bumped when living covers were computed (bindings re-read `livingCover`).
    Q_PROPERTY(int coverRevision READ coverRevision NOTIFY coversChanged)

public:
    static AmbientLook *instance();
    static AmbientLook *create(QQmlEngine *, QJSEngine *);

    bool reduceMotion() const;
    bool increaseContrast() const;
    QString viewerBackground() const { return m_viewerBackground; }
    void setViewerBackground(const QString &value);
    bool tintHeaders() const { return m_tintHeaders; }
    void setTintHeaders(bool value);
    bool livingCovers() const { return m_livingCovers; }
    void setLivingCovers(bool value);
    int coverRevision() const { return m_coverRevision; }

    /// The photo's colour toned for `role` ("backdrop", "ambient", "headerLight", "headerDark", "scrim"); transparent
    /// when the BlurHash is empty or unreadable.
    Q_INVOKABLE QColor tint(const QString &blurhash, const QString &role) const;
    /// The viewer's backdrop: the photo's deep colour, or black (setting, increased contrast, no BlurHash).
    Q_INVOKABLE QColor backdrop(const QString &blurhash) const;
    /// The header wash of an album or memory (light or dark theme); transparent when off.
    Q_INVOKABLE QColor headerWash(const QString &blurhash, bool dark) const;
    /// The BlurHash of a file of the shown account (empty when unknown).
    Q_INVOKABLE QString blurhash(qint64 fileId) const;
    /// The photos an album's card cross-fades between: `[{fileId, source}]`, the cover first. Empty until computed (then
    /// `coverRevision` changes), with living covers off, or for albums whose content was never loaded.
    Q_INVOKABLE QVariantList livingCover(const QString &albumId);

Q_SIGNALS:
    void sessionChanged();
    void contrastChanged();
    void settingsChanged();
    void coversChanged();

private:
    explicit AmbientLook(QObject *parent = nullptr);
    void save();

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAssigned() override;
    void sessionBound() override;
    QString m_viewerBackground = QStringLiteral("photo");
    bool m_tintHeaders = true;
    bool m_livingCovers = true;
    int m_coverRevision = 0;
    QHash<QString, QVariantList> m_covers;
    QSet<QString> m_pendingCovers;
    mutable QHash<QString, QColor> m_tints;
    QTimer m_invalidate;
    quint64 m_generation = 0;
};

} // namespace ncp::ui
