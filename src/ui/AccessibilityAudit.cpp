// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AccessibilityAudit.h"

#include <QAccessible>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJSValue>
#include <QPalette>
#include <QQmlContext>
#include <QQmlListReference>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <functional>

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {

bool isInteractive(QAccessible::Role role)
{
    switch (role) {
    case QAccessible::Button:
    case QAccessible::CheckBox:
    case QAccessible::RadioButton:
    case QAccessible::ComboBox:
    case QAccessible::MenuItem:
    case QAccessible::PageTab:
    case QAccessible::ListItem:
    case QAccessible::TreeItem:
    case QAccessible::Cell:
    case QAccessible::Link:
    case QAccessible::Slider:
    case QAccessible::SpinBox:
    case QAccessible::Dial:
    case QAccessible::EditableText:
    case QAccessible::ButtonMenu:
    case QAccessible::ButtonDropDown:
    case QAccessible::ScrollBar:
        return true;
    default:
        return false;
    }
}

QString roleName(QAccessible::Role role)
{
    static const QHash<int, QString> names = {
        {QAccessible::Button, u"button"_s},       {QAccessible::CheckBox, u"check box"_s},  {QAccessible::RadioButton, u"radio"_s},
        {QAccessible::ComboBox, u"combo box"_s},  {QAccessible::MenuItem, u"menu item"_s},  {QAccessible::PageTab, u"tab"_s},
        {QAccessible::ListItem, u"list item"_s},  {QAccessible::Link, u"link"_s},           {QAccessible::Slider, u"slider"_s},
        {QAccessible::SpinBox, u"spin box"_s},    {QAccessible::EditableText, u"text field"_s},
        {QAccessible::StaticText, u"text"_s},     {QAccessible::Graphic, u"graphic"_s},     {QAccessible::Client, u"client"_s},
        {QAccessible::Pane, u"pane"_s},           {QAccessible::List, u"list"_s},           {QAccessible::Dialog, u"dialog"_s},
        {QAccessible::Window, u"window"_s},       {QAccessible::NoRole, u"none"_s},         {QAccessible::Heading, u"heading"_s},
        {QAccessible::ScrollBar, u"scroll bar"_s}, {QAccessible::ProgressBar, u"progress bar"_s}, {QAccessible::PopupMenu, u"menu"_s},
        {QAccessible::Separator, u"separator"_s}, {QAccessible::ToolBar, u"tool bar"_s},
    };
    return names.value(role, u"role %1"_s.arg(int(role)));
}

QString typeName(const QObject *object)
{
    static const QRegularExpression qmlSuffix(u"_QML(TYPE)?_\\d+$"_s);
    QString name = QString::fromLatin1(object->metaObject()->className());
    name.remove(qmlSuffix);
    if (name.startsWith(u"QQuick"_s))
        name = name.mid(6);
    if (name.startsWith(u"ncp::ui::"_s))
        name = name.mid(9);
    return name;
}

/// What a view declares it does by keyboard instead (QML `property string a11yKeyboardAlternative`, e.g. the culling
/// view's keys): its pointer-only parts are not findings.
QString keyboardAlternative(const QQuickItem *item)
{
    for (const QQuickItem *i = item; i; i = i->parentItem()) {
        if (const QVariant value = i->property("a11yKeyboardAlternative"); value.isValid() && !value.toString().isEmpty())
            return value.toString();
    }
    return {};
}

QString pathOf(const QQuickItem *item)
{
    QStringList parts;
    for (const QQuickItem *i = item; i && parts.size() < 6; i = i->parentItem()) {
        QString part = i->objectName().isEmpty() ? typeName(i) : typeName(i) + u'#' + i->objectName();
        if (const QVariant text = i->property("text"); text.isValid() && !text.toString().isEmpty())
            part += u"(\"" + text.toString().left(30) + u"\")";
        parts.prepend(part);
    }
    return parts.join(u" > "_s);
}

bool effectivelyVisible(const QQuickItem *item)
{
    for (const QQuickItem *i = item; i; i = i->parentItem()) {
        if (!i->isVisible() || i->opacity() <= 0.01)
            return false;
    }
    return item->width() > 0 && item->height() > 0;
}

double effectiveOpacity(const QQuickItem *item)
{
    double opacity = 1;
    for (const QQuickItem *i = item; i; i = i->parentItem())
        opacity *= i->opacity();
    return opacity;
}

/// Children in paint order (z, then declaration order).
QList<QQuickItem *> paintOrder(QQuickItem *item)
{
    QList<QQuickItem *> children = item->childItems();
    std::stable_sort(children.begin(), children.end(), [](QQuickItem *a, QQuickItem *b) { return a->z() < b->z(); });
    return children;
}

/// Whether the scene point is drawn by `item`: inside it and inside every clipping ancestor.
bool covers(const QQuickItem *item, const QPointF &scenePoint)
{
    if (!item->contains(item->mapFromScene(scenePoint)))
        return false;
    for (const QQuickItem *i = item->parentItem(); i; i = i->parentItem()) {
        if (i->clip() && !i->contains(i->mapFromScene(scenePoint)))
            return false;
    }
    return true;
}

bool isPictureItem(const QQuickItem *item)
{
    const QString type = typeName(item);
    // A photo grid without photos draws nothing: its empty-state text stands on the page, not on a picture.
    if (type == u"PhotoGrid"_s) {
        const QObject *model = item->property("model").value<QObject *>();
        if (!model || model->property("count").toInt() == 0)
            return false;
    }
    return type == u"Image"_s || type == u"AnimatedImage"_s || type == u"PhotoGrid"_s || type == u"VideoOutput"_s
           || type.startsWith(u"AmbientCover"_s) || type == u"ShaderEffectSource"_s;
}

} // namespace

AccessibilityAudit::AccessibilityAudit(QObject *parent)
    : QObject(parent)
{
}

void AccessibilityAudit::activate()
{
    if (!QAccessible::isActive())
        QAccessible::setActive(true);
}

double AccessibilityAudit::contrast(const QColor &a, const QColor &b)
{
    const auto luminance = [](const QColor &c) {
        const auto channel = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        return 0.2126 * channel(c.redF()) + 0.7152 * channel(c.greenF()) + 0.0722 * channel(c.blueF());
    };
    const double la = luminance(a), lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

QColor AccessibilityAudit::blend(const QColor &over, const QColor &under)
{
    const double a = over.alphaF();
    return QColor::fromRgbF(float(over.redF() * a + under.redF() * (1 - a)), float(over.greenF() * a + under.greenF() * (1 - a)),
                            float(over.blueF() * a + under.blueF() * (1 - a)));
}

QString AccessibilityAudit::run(QQuickWindow *mainWindow, const QString &path, bool allWindows)
{
    activate();
    QJsonArray findings;
    QHash<QString, int> counts;
    QSet<QString> seen;
    const auto report = [&](const QString &kind, const QString &where, const QJsonObject &details) {
        const QString key = kind + where + details.value(u"text"_s).toString();
        if (seen.contains(key))
            return;
        seen.insert(key);
        counts[kind] += 1;
        QJsonObject finding = details;
        finding.insert(u"kind"_s, kind);
        finding.insert(u"path"_s, where);
        findings.append(finding);
    };

    QList<QQuickWindow *> windows;
    if (allWindows) {
        for (QWindow *w : QGuiApplication::topLevelWindows())
            if (auto *quick = qobject_cast<QQuickWindow *>(w); quick && quick->isVisible())
                windows.append(quick);
    } else if (mainWindow) {
        windows.append(mainWindow);
    }

    int interfaces = 0;
    for (QQuickWindow *window : std::as_const(windows)) {
        // The Tab chain of the window (popups' items join it while they are open).
        QSet<QQuickItem *> tabChain;
        if (QQuickItem *start = window->contentItem()) {
            QQuickItem *item = start;
            for (int i = 0; i < 20'000; ++i) {
                item = item->nextItemInFocusChain(true);
                if (!item || item == start || tabChain.contains(item))
                    break;
                tabChain.insert(item);
            }
        }
        const auto reachable = [&](QQuickItem *item) {
            static const QStringList arrowContainers = {u"ListView"_s, u"GridView"_s, u"PathView"_s, u"TableView"_s, u"PhotoGrid"_s,
                                                        u"TabBar"_s,   u"ComboBox"_s, u"Menu"_s,     u"MenuBar"_s,   u"SpinBox"_s,
                                                        u"PopupItem"_s, u"MenuBarItem"_s};
            // Controls that take Tab focus count as reachable although the Mac's default "Keyboard navigation: off" keeps
            // them out of the chain (Windows and Linux put them in).
            if (const QVariant policy = item->property("focusPolicy"); policy.isValid() && (policy.toInt() & Qt::TabFocus))
                return true;
            for (QQuickItem *i = item; i; i = i->parentItem()) {
                if (tabChain.contains(i) && (i == item || arrowContainers.contains(typeName(i)) || typeName(i).contains(u"Menu"_s)))
                    return true;
                if (arrowContainers.contains(typeName(i)) && i->activeFocusOnTab())
                    return true;
            }
            return false;
        };

        // 1. The accessible tree: names and keyboard reach.
        std::function<void(QAccessibleInterface *, int)> walk = [&](QAccessibleInterface *iface, int depth) {
            if (!iface || !iface->isValid() || depth > 80)
                return;
            ++interfaces;
            const QAccessible::State state = iface->state();
            if (state.invisible)
                return;
            const QAccessible::Role role = iface->role();
            auto *item = qobject_cast<QQuickItem *>(iface->object());
            const bool shown = !item || effectivelyVisible(item);
            if (shown && item && !state.disabled && item->isEnabled()) {
                QString name = iface->text(QAccessible::Name).trimmed();
                // Qt 6.10 clears the name of a password field, whatever Accessible.name says (6.12 keeps it), and
                // gives its placeholder as the description: that is what a screen reader has to go by there.
                if (name.isEmpty() && role == QAccessible::EditableText)
                    name = iface->text(QAccessible::Description).trimmed();
                if ((isInteractive(role) || state.focusable) && name.isEmpty() && role != QAccessible::ScrollBar
                    && role != QAccessible::StaticText
                    && role != QAccessible::Window && role != QAccessible::Dialog)
                    report(u"unnamed"_s, pathOf(item), {{u"role"_s, roleName(role)}});
                // A page in the stack is a "page tab" without being one to press.
                const bool page = role == QAccessible::PageTab && typeName(item).endsWith(u"Page"_s);
                if (isInteractive(role) && role != QAccessible::ScrollBar && !page && !reachable(item) && keyboardAlternative(item).isEmpty())
                    report(u"keyboard"_s, pathOf(item), {{u"role"_s, roleName(role)}, {u"text"_s, name}});
            }
            for (int i = 0; i < iface->childCount(); ++i)
                walk(iface->child(i), depth + 1);
        };
        walk(QAccessible::queryAccessibleInterface(window), 0);

        // 2. The item tree in paint order: clickable things without a role, and the contrast of text.
        QList<QQuickItem *> painted;
        std::function<void(QQuickItem *)> collect = [&](QQuickItem *item) {
            if (!item->isVisible() || item->opacity() <= 0.01)
                return;
            painted.append(item);
            for (QQuickItem *child : paintOrder(item))
                collect(child);
        };
        if (window->contentItem())
            collect(window->contentItem());

        // A frameless (client-side decorated) window is transparent: its content background is the palette's base.
        const QColor windowColor = window->color().alpha() > 0 ? window->color() : QGuiApplication::palette().base().color();
        for (int index = 0; index < painted.size(); ++index) {
            QQuickItem *item = painted.at(index);
            if (!effectivelyVisible(item) || !item->isEnabled())
                continue;
            const QString type = typeName(item);
            // Clickable: a MouseArea or a TapHandler that takes the left button.
            bool clickable = false;
            if (type == u"MouseArea"_s && item->property("enabled").toBool()
                && (item->property("acceptedButtons").toInt() & Qt::LeftButton) && !pathOf(item).contains(u"Csd"_s)) {
                clickable = true;
            }
            for (QObject *child : item->children()) {
                if (typeName(child) == u"TapHandler"_s && child->property("enabled").toBool()
                    && (child->property("acceptedButtons").toInt() & Qt::LeftButton))
                    clickable = true;
            }
            if (clickable) {
                QAccessibleInterface *owner = nullptr;
                for (QQuickItem *i = item; i && !owner; i = i->parentItem()) {
                    if (auto *iface = QAccessible::queryAccessibleInterface(i); iface && iface->role() != QAccessible::Client
                                                                              && iface->role() != QAccessible::Pane
                                                                              && iface->role() != QAccessible::Window)
                        owner = iface;
                }
                if ((!owner || !isInteractive(owner->role())) && keyboardAlternative(item).isEmpty()) {
                    // A full-window catcher (a popup's dimmer, a drop area) is not a control.
                    const bool backdrop = item->width() >= window->width() * 0.9 && item->height() >= window->height() * 0.9;
                    if (!backdrop)
                        report(u"role"_s, pathOf(item), {{u"exposedAs"_s, owner ? roleName(owner->role()) : u"nothing"_s}});
                }
            }
            // Contrast of text.
            if (type != u"Text"_s && type != u"Label"_s && !type.endsWith(u"Label"_s))
                continue;
            const QString text = item->property("text").toString().trimmed();
            if (text.isEmpty() || item->property("color").metaType().id() != QMetaType::QColor)
                continue;
            const QPointF centre = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
            // Scrolled out of a clipping view (a card past the edge of a list): not drawn, nothing to read.
            if (!covers(item, centre))
                continue;
            QList<QColor> layers;
            bool overPicture = false;
            // A Label's own background (drawn under it, but its child in the item tree).
            if (auto *own = item->property("background").value<QQuickItem *>(); own && own->isVisible() && own->inherits("QQuickRectangle")) {
                QColor fill = own->property("color").value<QColor>();
                fill.setAlphaF(float(fill.alphaF() * effectiveOpacity(own)));
                if (fill.alphaF() > 0.01)
                    layers.prepend(fill);
            }
            const bool ownOpaque = !layers.isEmpty() && layers.first().alphaF() >= 0.99;
            for (int below = ownOpaque ? -1 : index - 1; below >= 0; --below) {
                QQuickItem *under = painted.at(below);
                if (!covers(under, centre) || item->isAncestorOf(under))
                    continue;
                // The client-side decorations' corner mask and window background are drawn through a layer effect.
                if (pathOf(under).contains(u"Csd"_s))
                    continue;
                if (isPictureItem(under)) {
                    overPicture = true;
                    break;
                }
                QObject *gradientObject = nullptr;
                if (under->inherits("QQuickRectangle")) {
                    // A QJSValue holding the Gradient (Qt 6.12); some versions hand out the object directly.
                    const QVariant value = under->property("gradient");
                    gradientObject = value.value<QObject *>();
                    if (!gradientObject && value.isValid())
                        gradientObject = qvariant_cast<QJSValue>(value).toQObject();
                    // Qt 6.10 hands out an empty QJSValue; the Gradient declared inline is the Rectangle's child.
                    if (!gradientObject) {
                        for (QObject *child : under->children())
                            if (child->inherits("QQuickGradient"))
                                gradientObject = child;
                    }
                }
                if (gradientObject) {
                    // A gradient scrim (vertical): its colour where the text is, interpolated between the stops.
                    QColor at(0, 0, 0, 0);
                    if (QObject *object = gradientObject) {
                        const QQmlListReference stops(object, "stops");
                        const double y = under->mapFromScene(centre).y() / std::max(1.0, under->height());
                        double previousPosition = 0;
                        QColor previous;
                        for (qsizetype s = 0; s < stops.count(); ++s) {
                            const double position = stops.at(s)->property("position").toDouble();
                            const QColor color = stops.at(s)->property("color").value<QColor>();
                            if (y <= position || s == stops.count() - 1) {
                                const double t = !previous.isValid() || position <= previousPosition
                                                     ? 1.0 : std::clamp((y - previousPosition) / (position - previousPosition), 0.0, 1.0);
                                const QColor from = previous.isValid() ? previous : color;
                                at = QColor::fromRgbF(float(from.redF() + (color.redF() - from.redF()) * t),
                                                      float(from.greenF() + (color.greenF() - from.greenF()) * t),
                                                      float(from.blueF() + (color.blueF() - from.blueF()) * t),
                                                      float(from.alphaF() + (color.alphaF() - from.alphaF()) * t));
                                break;
                            }
                            previousPosition = position;
                            previous = color;
                        }
                    }
                    at.setAlphaF(float(at.alphaF() * effectiveOpacity(under)));
                    if (at.alphaF() > 0.01)
                        layers.prepend(at);
                    continue;
                }
                if (under->inherits("QQuickRectangle")) {
                    QColor fill = under->property("color").value<QColor>();
                    fill.setAlphaF(float(fill.alphaF() * effectiveOpacity(under)));
                    if (fill.alphaF() > 0.01) {
                        layers.prepend(fill);
                        if (fill.alphaF() >= 0.99)
                            break;
                    }
                }
            }
            QColor background = overPicture ? QColor(Qt::transparent) : windowColor;
            for (const QColor &layer : std::as_const(layers))
                background = background.alpha() == 0 ? layer : blend(layer, background);
            QColor foreground = item->property("color").value<QColor>();
            const double shown = effectiveOpacity(item);
            if (shown < 0.9) // fading in or out (a banner, a page transition): judged when it is there
                continue;
            foreground.setAlphaF(float(foreground.alphaF() * shown));
            const QFont font = item->property("font").value<QFont>();
            const double pixels = font.pixelSize() > 0 ? font.pixelSize() : font.pointSizeF() * 96.0 / 72.0;
            const bool large = pixels >= 24 || (pixels >= 18.66 && font.weight() >= QFont::Bold);
            const double needed = large ? 3.0 : 4.5;
            if (overPicture && layers.isEmpty()) {
                report(u"contrast"_s, pathOf(item), {{u"text"_s, text.left(40)}, {u"over"_s, u"a picture, no scrim"_s}});
                continue;
            }
            if (overPicture) // a scrim over a picture: judge against the scrim over black and over white
                background = blend(layers.last(), foreground.lightness() > 128 ? QColor(Qt::white) : QColor(Qt::black));
            const double ratio = contrast(blend(foreground, background), background);
            if (ratio < needed)
                report(u"contrast"_s, pathOf(item),
                       {{u"text"_s, text.left(40)}, {u"ratio"_s, std::round(ratio * 100) / 100}, {u"needed"_s, needed},
                        {u"fg"_s, foreground.name(QColor::HexArgb)}, {u"bg"_s, background.name()}, {u"over"_s, overPicture ? u"scrim"_s : u"fill"_s}});
        }
    }

    QJsonObject summary{{u"windows"_s, int(windows.size())}, {u"interfaces"_s, interfaces}};
    for (const QString &kind : {u"unnamed"_s, u"role"_s, u"keyboard"_s, u"contrast"_s})
        summary.insert(kind, counts.value(kind));
    if (!path.isEmpty()) {
        QFile file(path);
        if (file.open(QIODevice::WriteOnly))
            file.write(QJsonDocument(QJsonObject{{u"summary"_s, summary}, {u"findings"_s, findings}}).toJson());
    }
    return QString::fromUtf8(QJsonDocument(summary).toJson(QJsonDocument::Compact));
}

} // namespace ncp::ui
