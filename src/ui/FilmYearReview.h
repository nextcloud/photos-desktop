// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The year in review (SPEC-2026-11-27 §7.1 → Apple §15.1 MF-3) and the people of "Through the years" (§16.6 FS-1) for
// QML: the years with enough photos for a review, the review's cards for one year (computed on this computer from the
// index), the year's recap memory to play as a film, and the named people to make a time-lapse of. Ported in spirit
// from photos-apple: PhotosAppUI/Discover/YearInReviewScreen.swift, YearInReviewCards.swift,
// ThroughTheYearsScreens.swift.

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>
#include <QVariant>

namespace ncp::ui {

class FilmYearReviewModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// The year shown (0: none).
    Q_PROPERTY(int year READ year WRITE setYear NOTIFY yearChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY loadedChanged)
    /// Years with a review (≥ 30 photos), newest first: {year, photos, videos, cover (preview URL)}.
    Q_PROPERTY(QVariantList years READ years NOTIFY loadedChanged)
    /// The year in December or January whose review the library offers (0 otherwise).
    Q_PROPERTY(int seasonalYear READ seasonalYear CONSTANT)
    /// The cards of `year`: {kind, …numbers and pictures}.
    Q_PROPERTY(QVariantList cards READ cards NOTIFY yearChanged)
    /// The year's recap memory, to play as a film (memoryId, title, subtitle, kind, fileIds, cover).
    Q_PROPERTY(QVariantMap recap READ recap NOTIFY yearChanged)
    /// Named people with at least six photos (at most 12, most photographed first): {name, count, cover, box}.
    Q_PROPERTY(QVariantList people READ people NOTIFY loadedChanged)

public:
    explicit FilmYearReviewModel(QObject *parent = nullptr);

    int year() const { return m_year; }
    void setYear(int year);
    bool loaded() const { return m_loaded; }
    QVariantList years() const { return m_years; }
    int seasonalYear() const;
    QVariantList cards() const { return m_cards.value(m_year); }
    QVariantMap recap() const { return m_recaps.value(m_year); }
    QVariantList people() const { return m_people; }

    Q_INVOKABLE void reload();

Q_SIGNALS:
    void sessionChanged();
    void yearChanged();
    void loadedChanged();

private:
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    int m_year = 0;
    bool m_loaded = false;
    QVariantList m_years;
    QHash<int, QVariantList> m_cards;
    QHash<int, QVariantMap> m_recaps;
    QVariantList m_people;
    QTimer m_debounce;
    quint64 m_generation = 0;
};

} // namespace ncp::ui
