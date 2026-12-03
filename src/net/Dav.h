// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// WebDAV: qualified names, request bodies (PROPFIND, PROPPATCH, SEARCH, REPORT), multistatus parsing.
// Ported from photos-apple: PhotosNetworking/DAV/*.swift. Every value in a request body is XML-escaped.

#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

#include <memory>
#include <optional>
#include <variant>
#include <vector>

namespace ncp::dav {

namespace ns {
inline const QString dav = QStringLiteral("DAV:");
inline const QString oc = QStringLiteral("http://owncloud.org/ns");
inline const QString nc = QStringLiteral("http://nextcloud.org/ns");
inline const QString ocs = QStringLiteral("http://open-collaboration-services.org/ns");
inline const QString searchDav = QStringLiteral("https://github.com/icewind1991/SearchDAV/ns");
} // namespace ns

/// A namespace-qualified XML name.
struct QName
{
    QString ns;
    QString name;
    bool operator==(const QName &) const = default;
    /// `d:getetag`, `oc:fileid`… with the prefixes every request body declares.
    QString prefixed() const;
    QString emptyElement() const { return u'<' + prefixed() + u"/>"; }
};
size_t qHash(const QName &name, size_t seed = 0);

QString xmlEscape(const QString &text);
QString xmlEntitiesDecode(const QString &text);
/// The `xmlns:…` declarations used on every request body.
QString namespaceDeclarations();

/// A parsed XML element with its text and children.
struct XmlNode
{
    QName name;
    QString value;
    std::vector<XmlNode> children;

    const XmlNode *child(const QName &name) const;
    /// First child whose local name matches, whatever its namespace (Photos' un-namespaced inner elements).
    const XmlNode *child(const QString &localName) const;
    std::vector<const XmlNode *> childrenNamed(const QName &name) const;
};

/// Parses an XML document; returns nothing when it is not well-formed.
std::optional<XmlNode> parseXml(const QByteArray &data);

namespace prop {
QName d(const char16_t *name);
QName oc(const char16_t *name);
QName nc(const char16_t *name);

extern const QName displayName, contentType, contentLength, etag, lastModified, resourceType, collection;
extern const QName fileId, size, favorite, permissions, ownerId, ownerDisplayName;
extern const QName tagDisplayName, tagUserVisible, tagUserAssignable, tagCanAssign;
extern const QName hasPreview, hidden, mountType, uploadTime, metadataSize, metadataOriginalDateTime, metadataGps,
    metadataPlace, metadataPlaceCountry, metadataCaption, metadataExif, metadataIfd0, metadataBlurhash,
    metadataLivePhoto, metadataDuration, faceDetections, realPath, fileName;
extern const QName nbItems, lastPhoto, originalName, location, dateRange, collaborators, filters, cover,
    albumDescription, albumId, placeCountry, albumFileOrigin, collectionFileOriginalFilename;
extern const QName trashbinFilename, trashbinOriginalLocation, trashbinDeletionTime;

/// Properties of a media file in the local index (SPEC §5.4.1).
QList<QName> mediaIndex();
/// Cheap properties for reconciliation passes.
QList<QName> mediaReconcile();
/// Properties of album / collection children.
QList<QName> collectionChild();
QList<QName> album();
QList<QName> albumExtended();
} // namespace prop

QByteArray propfindBody(const QList<QName> &properties);

struct PropValue
{
    QString text;
    bool isXmlFragment = false;
};
QByteArray proppatchBody(const QList<std::pair<QName, PropValue>> &set, const QList<QName> &remove = {});
QByteArray filterFilesBody(const QList<QName> &properties, const QList<qint64> &systemTagIds, bool favorite);

/// A WebDAV SEARCH (`d:basicsearch`) request (Nextcloud's SearchDAV).
struct Condition
{
    enum class Op { And, Or, Not, Eq, Gt, Gte, Lt, Lte, Like, IsCollection };
    Op op = Op::And;
    QName property;
    QString literal;
    std::vector<Condition> children;

    static Condition all(std::vector<Condition> conditions);
    static Condition any(std::vector<Condition> conditions);
    static Condition negate(Condition condition);
    static Condition eq(const QName &p, const QString &v) { return compare(Op::Eq, p, v); }
    static Condition gt(const QName &p, const QString &v) { return compare(Op::Gt, p, v); }
    static Condition gte(const QName &p, const QString &v) { return compare(Op::Gte, p, v); }
    static Condition lt(const QName &p, const QString &v) { return compare(Op::Lt, p, v); }
    static Condition lte(const QName &p, const QString &v) { return compare(Op::Lte, p, v); }
    static Condition like(const QName &p, const QString &v) { return compare(Op::Like, p, v); }
    static Condition isCollection();
    static QString likeEscaped(const QString &term);

    QString xml() const;
    /// Number of operators, for the server's 100-operator limit.
    int operatorCount() const;

private:
    static Condition compare(Op op, const QName &p, const QString &v);
};

struct Search
{
    struct Scope
    {
        /// Href relative to the DAV root, e.g. `/files/alice/Photos`.
        QString href;
        QString depth = QStringLiteral("infinity");
    };
    struct Order
    {
        QName property;
        bool descending = true;
    };
    QList<QName> select;
    QList<Scope> scopes;
    std::optional<Condition> condition;
    QList<Order> orderBy;
    std::optional<int> limit;
    std::optional<int> offset;

    QByteArray body() const;
};

/// One `<d:response>` of a multistatus answer.
struct Resource
{
    /// Percent-decoded href.
    QString href;
    QString rawHref;
    QHash<QName, XmlNode> properties;
    QSet<QName> missing;
    std::optional<int> status;

    bool isCollection() const;
    const XmlNode *node(const QName &name) const;
    /// The property's text, as the XML carried it (entities decoded once, by the parser).
    std::optional<QString> string(const QName &name) const;
    /// A property holding JSON (`nc:date-range`, `nc:filters`, …): its text, entity-decoded once more only when that
    /// is what makes it valid JSON.
    std::optional<QString> jsonText(const QName &name) const;
    std::optional<int> toInt(const QName &name) const;
    std::optional<qint64> toInt64(const QName &name) const;
    std::optional<double> toDouble(const QName &name) const;
    std::optional<bool> toBool(const QName &name) const;
    /// An HTTP date (`getlastmodified`) as Unix seconds.
    std::optional<double> httpDate(const QName &name) const;
    QString lastPathComponent() const;
};

/// Parses a 207 body; returns nothing when it is not a multistatus document.
std::optional<std::vector<Resource>> parseMultiStatus(const QByteArray &data);

std::optional<double> parseHttpDate(const QString &text);
QString formatHttpDate(double seconds);
/// A Unix time as the ISO 8601 date SEARCH conditions on `getlastmodified` expect.
QString isoDate(double seconds);
/// Integral seconds without a fraction, as the server expects for metadata comparisons.
QString number(double value);

} // namespace ncp::dav
