// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MetadataEdit.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::domain::MetadataEdit {

QHash<FileId, double> newTimes(const QList<Dated> &items, const DateChange &change)
{
    QHash<FileId, double> result;
    if (items.isEmpty())
        return result;
    double delta = change.shift;
    if (change.mode == DateChange::Mode::SetFirst) {
        const auto earliest = std::min_element(items.begin(), items.end(),
                                               [](const Dated &a, const Dated &b) { return a.timestamp < b.timestamp; });
        delta = change.firstTo - earliest->timestamp;
    }
    for (const auto &item : items)
        result.insert(item.fileId, std::round(item.timestamp + delta)); // the server keeps whole seconds
    return result;
}

bool isValidPosition(double latitude, double longitude)
{
    return std::isfinite(latitude) && std::isfinite(longitude) && std::abs(latitude) <= 90 && std::abs(longitude) <= 180;
}

static std::optional<double> parseCoordinate(QString text)
{
    text = text.trimmed();
    static const QRegularExpression dms(
        u"^(-?\\d+(?:[.,]\\d+)?)\\s*°\\s*(?:(\\d+(?:[.,]\\d+)?)\\s*['′]\\s*)?(?:(\\d+(?:[.,]\\d+)?)\\s*[\"″]\\s*)?([NSEWnsew])?$"_s);
    const auto match = dms.match(text);
    if (match.hasMatch()) {
        const auto number = [&](int group) { return match.captured(group).replace(u',', u'.').toDouble(); };
        double value = std::abs(number(1)) + number(2) / 60.0 + number(3) / 3600.0;
        const QString hemisphere = match.captured(4).toUpper();
        if (match.captured(1).startsWith(u'-') || hemisphere == u"S" || hemisphere == u"W")
            value = -value;
        return value;
    }
    bool ok = false;
    const double value = text.replace(u',', u'.').toDouble(&ok);
    return ok ? std::optional(value) : std::nullopt;
}

std::optional<std::pair<double, double>> parsePosition(const QString &text)
{
    QString clean = text.trimmed();
    QStringList parts;
    // "lat, lon" with a comma and a space; decimal commas are not split.
    if (clean.contains(u", "_s))
        parts = clean.split(u", "_s, Qt::SkipEmptyParts);
    else if (clean.count(u',') == 1 && !clean.contains(u' '))
        parts = clean.split(u',');
    else if (clean.contains(u';'))
        parts = clean.split(u';', Qt::SkipEmptyParts);
    else {
        // "48°51'30.2"N 2°17'40.2"E" or "48.85 2.29": split after a hemisphere letter or at the space.
        static const QRegularExpression afterHemisphere(u"(?<=[NSns])\\s+"_s);
        parts = clean.split(afterHemisphere, Qt::SkipEmptyParts);
        if (parts.size() != 2)
            parts = clean.split(QRegularExpression(u"\\s+"_s), Qt::SkipEmptyParts);
    }
    if (parts.size() != 2)
        return std::nullopt;
    const auto latitude = parseCoordinate(parts[0]);
    const auto longitude = parseCoordinate(parts[1]);
    if (!latitude || !longitude || !isValidPosition(*latitude, *longitude))
        return std::nullopt;
    return std::pair(*latitude, *longitude);
}

} // namespace ncp::domain::MetadataEdit
