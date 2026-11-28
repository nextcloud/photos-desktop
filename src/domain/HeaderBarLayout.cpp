// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "HeaderBarLayout.h"

using namespace Qt::StringLiterals;

namespace ncp::domain {

HeaderBarButtons parseButtonLayout(QString layout)
{
    layout = layout.trimmed();
    if (layout.size() >= 2 && (layout.front() == u'\'' || layout.front() == u'"') && layout.back() == layout.front())
        layout = layout.sliced(1, layout.size() - 2).trimmed();
    if (layout.isEmpty())
        layout = QString::fromLatin1(defaultButtonLayout);

    HeaderBarButtons buttons;
    QStringList seen;
    const auto side = [&seen](const QString &part) {
        QStringList result;
        for (QString entry : part.split(u',', Qt::SkipEmptyParts)) {
            entry = entry.trimmed().toLower();
            if ((entry == u"close"_s || entry == u"minimize"_s || entry == u"maximize"_s) && !seen.contains(entry)) {
                seen.append(entry);
                result.append(entry);
            }
        }
        return result;
    };
    const qsizetype colon = layout.indexOf(u':');
    buttons.start = side(colon < 0 ? layout : layout.first(colon));
    if (colon >= 0)
        buttons.end = side(layout.sliced(colon + 1));
    return buttons;
}

} // namespace ncp::domain
