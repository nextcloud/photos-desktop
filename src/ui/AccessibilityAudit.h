// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// d8-quality: an accessibility audit of the windows that are open (SPEC §11), for the automation hook (`a11y-audit`).
// It walks what a screen reader gets — the QAccessible tree of each window, popups and dialogs included — and the item
// tree behind it, and reports:
//   - unnamed: focusable or interactive elements without a name;
//   - role: clickable items (a MouseArea or TapHandler) that are not exposed as anything interactive;
//   - keyboard: interactive elements that neither Tab nor the arrow keys of a list or grid can reach;
//   - contrast: text whose colour has less than 4.5:1 (3:1 for large text) against the colour behind it, where that
//     colour is known (a filled rectangle or the window); text over photos is reported as "over a picture".
// The result is JSON: counts per kind and the findings with their path in the item tree.

#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QColor>
#include <QQuickWindow>

namespace ncp::ui {

class AccessibilityAudit : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit AccessibilityAudit(QObject *parent = nullptr);

    /// Audits the visible windows (only `window` when `allWindows` is false); writes the full report to `path` when given
    /// and returns the summary (counts) as JSON.
    Q_INVOKABLE QString run(QQuickWindow *window, const QString &path, bool allWindows = true);
    /// Turns Qt's accessibility on (as when a screen reader starts), so controls publish their roles.
    Q_INVOKABLE void activate();

    /// WCAG relative luminance contrast of two opaque colours (1…21).
    static double contrast(const QColor &a, const QColor &b);
    /// `over` drawn over `under` (alpha blending), opaque.
    static QColor blend(const QColor &over, const QColor &under);
};

} // namespace ncp::ui
