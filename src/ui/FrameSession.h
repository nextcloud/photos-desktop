// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The photo frame (SPEC-2026-11-27 §8.8): the photos of an album, a memory or the favourites, in order or shuffled,
// each with the largest preview that is already on this computer (so the frame works offline) else the 4096 px one;
// and, while it is active, the system is asked to keep the display on.

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QVariant>

#include <memory>

namespace ncp::platform {
class FrameAwake;
}

namespace ncp::ui {

class FrameSession : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// "album", "memory", "favorites", "ids", "library".
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(QString key READ key WRITE setKey NOTIFY sourceChanged)
    Q_PROPERTY(bool shuffle READ shuffle WRITE setShuffle NOTIFY sourceChanged)
    /// Keeps the display on while true.
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(bool keepingAwake READ keepingAwake NOTIFY activeChanged)
    Q_PROPERTY(int count READ count NOTIFY loaded)
    Q_PROPERTY(bool ready READ ready NOTIFY loaded)

public:
    explicit FrameSession(QObject *parent = nullptr);
    ~FrameSession() override;

    QString source() const { return m_source; }
    void setSource(const QString &source);
    QString key() const { return m_key; }
    void setKey(const QString &key);
    bool shuffle() const { return m_shuffle; }
    void setShuffle(bool value);
    bool active() const { return m_active; }
    void setActive(bool active);
    bool keepingAwake() const;
    int count() const { return int(m_slides.size()); }
    bool ready() const { return m_ready; }

    /// The image source of slide `index` (wraps around): the largest cached preview, else 4096 px.
    Q_INVOKABLE QString sourceAt(int index) const;
    /// A smaller source of the same slide when the bigger one failed (offline): 1024, then 256; empty when none is left.
    Q_INVOKABLE QString fallbackAt(int index, int failedBucket) const;
    Q_INVOKABLE qint64 fileIdAt(int index) const;
    Q_INVOKABLE void reload();

Q_SIGNALS:
    void sessionChanged();
    void sourceChanged();
    void activeChanged();
    void loaded();

private:
    struct Slide
    {
        qint64 fileId = 0;
        QString etag;
        QString mimeType;
        QString collectionPath;
        bool hasPreview = true;
    };
    QString sourceFor(const Slide &slide, int bucket) const;

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    QString m_source = QStringLiteral("favorites");
    QString m_key;
    bool m_shuffle = true;
    bool m_active = false;
    bool m_ready = false;
    std::vector<Slide> m_slides;
    std::unique_ptr<platform::FrameAwake> m_awake;
    quint64 m_generation = 0;
};

} // namespace ncp::ui
