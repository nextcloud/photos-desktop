// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Redaction.h"

#include <QRegularExpression>
#include <QSet>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::domain::Redaction {

namespace {

struct Rule
{
    QRegularExpression pattern;
    QString replacement;
};

const QString mediaExtensions = u"jpe?g|heic|heif|png|gif|webp|avif|bmp|tiff?|dng|raw|cr2|cr3|nef|arw|orf|rw2|mov|mp4|"
                                u"m4v|avi|mkv|webm|3gp|mpe?g|xmp|aae|pdf|json|sqlite|der|p12"_s;

/// Applied first: whole addresses, before anything inside them is replaced.
const QList<Rule> &addressRules()
{
    static const QList<Rule> rules{
        {QRegularExpression(u"\\b(bearer|basic)\\s+[A-Za-z0-9+/=._~-]+"_s, QRegularExpression::CaseInsensitiveOption),
         u"\\1 <token>"_s},
        {QRegularExpression(u"[A-Za-z][A-Za-z0-9+.-]+:/{1,2}[^\\s\"'<>]+"_s), u"<url>"_s},
    };
    return rules;
}

/// Applied after the account's own strings.
const QList<Rule> &contentRules()
{
    static const QList<Rule> rules{
        {QRegularExpression(u"[^\\s\"'<>/@]+@[^\\s\"'<>/@]+\\.[^\\s\"'<>/@]+"_s), u"<address>"_s},
        {QRegularExpression(u"(?<![A-Za-z0-9<])(?:[/\\\\][^\\s\"'/\\\\]+){2,}[/\\\\]?"_s), u"<path>"_s},
        {QRegularExpression(u"[A-Za-z]:<path>"_s), u"<path>"_s},
        {QRegularExpression(u"[^\\s\"'<>/]+\\.(?:"_s + mediaExtensions + u")\\b"_s, QRegularExpression::CaseInsensitiveOption),
         u"<file>"_s},
        // Hosts that are not part of a URL (status messages, socket errors).
        {QRegularExpression(u"\\b(?:[A-Za-z0-9-]+\\.)+(?:com|org|net|de|io|cloud|eu|fr|it|nl|ch|at|uk|local|lan|home|internal)\\b"_s,
                            QRegularExpression::CaseInsensitiveOption),
         u"<host>"_s},
        {QRegularExpression(u"\\b(?:\\d{1,3}\\.){3}\\d{1,3}(?::\\d+)?\\b"_s), u"<host>"_s},
        {QRegularExpression(u"\\b[A-Za-z0-9_-]{24,}\\b"_s), u"<token>"_s},
    };
    return rules;
}

QString apply(const QList<Rule> &rules, QString text)
{
    for (const auto &rule : rules)
        text.replace(rule.pattern, rule.replacement);
    return text;
}

} // namespace

QString redact(const QString &text, const QStringList &secrets)
{
    QString result = apply(addressRules(), text);
    QSet<QString> known;
    for (const auto &secret : secrets) {
        const QString trimmed = secret.trimmed();
        if (trimmed.size() >= 2)
            known.insert(trimmed);
    }
    QStringList sorted(known.begin(), known.end());
    // Longest first: a host that contains the user name is replaced as a whole.
    std::sort(sorted.begin(), sorted.end(), [](const QString &a, const QString &b) {
        return a.size() != b.size() ? a.size() > b.size() : a < b;
    });
    for (const auto &secret : sorted) {
        const QString escaped = QRegularExpression::escape(secret);
        // Short strings only as whole words: a user called "al" must not eat half of every line.
        const QString pattern = secret.size() < 4 ? u"(?<![A-Za-z0-9])"_s + escaped + u"(?![A-Za-z0-9])"_s : escaped;
        result.replace(QRegularExpression(pattern, QRegularExpression::CaseInsensitiveOption), u"<account>"_s);
    }
    return apply(contentRules(), result);
}

} // namespace ncp::domain::Redaction
