// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Batch fixes of capture time and place (SPEC-2026-11-27 §7.1 row §16.4.2, Apple §7.16.3 and §16.4.2): shift by days,
// hours and minutes, or set the first photo to a time (the others follow, intervals stay); one place for all, or none.
// Pure. Behaviour as photos-apple (BatchFixSheet); written anew.

#pragma once

#include "model/Model.h"

#include <QHash>
#include <QList>

#include <optional>

namespace ncp::domain::MetadataEdit {

struct DateChange
{
    enum class Mode { Shift, SetFirst };
    Mode mode = Mode::Shift;
    /// Seconds added (Shift).
    double shift = 0;
    /// The new capture time of the earliest photo (SetFirst), Unix seconds.
    double firstTo = 0;
};

struct Dated
{
    FileId fileId = 0;
    /// The time the library shows (capture time, else modification time).
    double timestamp = 0;
};

/// The new capture time of each photo.
QHash<FileId, double> newTimes(const QList<Dated> &items, const DateChange &change);

/// Whether a position can be written (|lat| ≤ 90, |lon| ≤ 180, finite; the server answers 400 otherwise).
bool isValidPosition(double latitude, double longitude);
/// Reads "48.8584, 2.2945", "48.8584 2.2945" or "48°51'30.2\"N 2°17'40.2\"E".
std::optional<std::pair<double, double>> parsePosition(const QString &text);

} // namespace ncp::domain::MetadataEdit
