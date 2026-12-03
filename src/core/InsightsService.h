// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Insights of one account (SPEC-2026-11-27 §7.1 row §16.5; Apple §16.5.1): the server's EXIF is read lazily in the
// background (50 photos per request, 250 ms between requests, newest first) into `insightsExif`, starting when Insights
// is opened and continuing while the app runs; a photo is read again only after the sync saw it change (ETag).
// Summaries and the photos behind a bar are computed on the device from those rows. One per session, created on first
// use as its child. Ported in spirit from photos-apple: PhotosStore/Queries/InsightsStore.swift (reader).
//
// Deviation: Apple pages through the timeline folders with SEARCH for libraries of 1000+ photos; here every library is
// read by file id (simpler; ~2000 requests and some 10 minutes for 100 000 photos, in the background).

#pragma once

#include "Session.h"
#include "domain/Insights.h"

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>

namespace ncp::core {

class InsightsService : public QObject
{
    Q_OBJECT

public:
    static InsightsService *of(Session *session);

    /// Starts (or keeps) reading the library's EXIF.
    void start();
    bool reading() const { return m_reading; }
    int read() const { return m_read; }
    int total() const { return m_total; }

    /// Computes the summary (answers with `summaryReady`).
    void summarize();
    /// The photos behind a bar (`InsightsFilter::fromString`), newest first (answers with `photosReady`).
    void photos(const QString &filter);
    /// The loupe's exposure line of a photo ("35 mm ƒ/2.8 1/250 s ISO 400"); empty while unknown, in which case the
    /// photo is read from the server and `factsChanged` follows.
    QString exposureLine(FileId fileId);

Q_SIGNALS:
    void progressChanged();
    void summaryReady(const ncp::domain::InsightsSummary &summary);
    void photosReady(const QString &filter, const QList<ncp::FileId> &fileIds);
    void factsChanged(ncp::FileId fileId);

private:
    explicit InsightsService(Session *session);
    void step();

    QPointer<Session> m_session;
    QTimer m_timer;
    bool m_started = false;
    bool m_reading = false;
    bool m_busy = false;
    int m_read = 0;
    int m_total = 0;
    double m_lastProgress = 0;
    QSet<FileId> m_asked;
};

} // namespace ncp::core

Q_DECLARE_METATYPE(ncp::domain::InsightsSummary)
