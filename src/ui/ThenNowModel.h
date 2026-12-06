// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// "Then and now" for QML (Apple §15.6, Apple TN-1…TN-4): the spots of the library (photos within 100 m taken in at
// least two years), the open spot's years, the "same view" alignment, and the time-lapse plan the player follows.
//
// Same view (TN-2) on the desktop: the Apple app compares Vision feature prints; here each compared photo's 256 px
// preview becomes a small normalised greyscale thumbnail (16 × 16) and photos are compared by the distance of these,
// which finds the same framing of the same place well enough and needs no model.

#pragma once

#include "core/Session.h"
#include "domain/ThenNow.h"
#include "SessionBound.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QVariant>

namespace ncp::store {
class AccountStore;
}

namespace ncp::ui {

class FilmExporter;

class ThenNowModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY spotsChanged)
    /// [{id, title, place, count, yearCount, first: {year, preview}, last: {year, preview}}], best first.
    Q_PROPERTY(QVariantList spots READ spots NOTIFY spotsChanged)
    /// The open spot: {id, title, place, years: [{year, cover, preview, previewLarge, count, items}]}; empty when none.
    Q_PROPERTY(QVariantMap current READ current NOTIFY currentChanged)
    Q_PROPERTY(bool aligning READ aligning NOTIFY currentChanged)
    Q_PROPERTY(bool reduceMotion READ reduceMotion WRITE setReduceMotion NOTIFY currentChanged)
    /// Seconds of one pass of the time-lapse of the open spot.
    Q_PROPERTY(double duration READ duration NOTIFY currentChanged)

public:
    explicit ThenNowModel(QObject *parent = nullptr);

    bool loading() const { return m_loading; }
    QVariantList spots() const { return m_spotList; }
    QVariantMap current() const;
    bool aligning() const { return m_aligning; }
    bool reduceMotion() const { return m_reduceMotion; }
    void setReduceMotion(bool value);
    double duration() const;

    Q_INVOKABLE void reload();
    /// Opens a spot of the list.
    Q_INVOKABLE void open(int index);
    /// Opens the spot around a photo (the viewer's "Then and now"); false when it has none.
    Q_INVOKABLE bool openAround(qint64 fileId);
    /// Whether a photo has photos of another year within 100 m.
    Q_INVOKABLE bool hasSpotAround(qint64 fileId);
    Q_INVOKABLE void close();
    /// The time-lapse at a time: {from, to, mix, fromScale, toScale, captioned}.
    Q_INVOKABLE QVariantMap moment(double seconds) const;
    /// All photos of the open spot (comma-separated ids, for a grid).
    Q_INVOKABLE QString allItems() const;
    /// create-finish: writes the open spot's time-lapse as an MP4 through the film export (Apple TN-4 "Export video…"):
    /// the years' photos (2048 px previews), 1.6 s each with a 0.9 s cross-fade and a slow zoom, the year burnt in.
    /// `path` empty: a new file in the Movies/Videos folder named after the spot. Progress and the result are the
    /// exporter's.
    Q_INVOKABLE void exportVideo(ncp::ui::FilmExporter *exporter, const QString &path = {});

    /// The geotagged rows of the index (shared with the travel globe).
    static std::vector<domain::LocatedItem> readLocated(store::AccountStore &store);
    /// A photo's small normalised greyscale thumbnail, and the distance of two (smaller is more alike).
    static QList<float> signature(const QImage &image);
    static std::optional<double> signatureDistance(const QList<float> &a, const QList<float> &b);

Q_SIGNALS:
    void sessionChanged();
    void spotsChanged();
    void currentChanged();

private:
    void setCurrent(const std::optional<domain::ThenNowSpot> &spot, std::optional<int> anchorYear);
    void align(std::optional<int> anchorYear);
    QVariantMap yearMap(const domain::ThenNowSpot::Year &year) const;

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    bool m_loading = false;
    std::vector<domain::ThenNowSpot> m_spots;
    QVariantList m_spotList;
    std::optional<domain::ThenNowSpot> m_current;
    bool m_aligning = false;
    bool m_reduceMotion = false;
    quint64 m_generation = 0;
};

} // namespace ncp::ui
