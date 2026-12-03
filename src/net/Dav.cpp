// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Dav.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QLocale>
#include <QTimeZone>
#include <QUrl>
#include <QXmlStreamReader>

#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::dav {

namespace {
struct Prefix
{
    const char16_t *prefix;
    const QString *uri;
};
const Prefix prefixes[] = {{u"d", &ns::dav}, {u"oc", &ns::oc}, {u"nc", &ns::nc}, {u"ocs", &ns::ocs}, {u"ns", &ns::searchDav}};

const QString header = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>");
} // namespace

QString QName::prefixed() const
{
    for (const auto &p : prefixes) {
        if (*p.uri == ns)
            return QString::fromUtf16(p.prefix) + u':' + name;
    }
    return name;
}

size_t qHash(const QName &name, size_t seed)
{
    return qHashMulti(seed, name.ns, name.name);
}

QString xmlEscape(const QString &text)
{
    QString out;
    out.reserve(text.size());
    for (const QChar c : text) {
        switch (c.unicode()) {
        case u'&':
            out += u"&amp;";
            break;
        case u'<':
            out += u"&lt;";
            break;
        case u'>':
            out += u"&gt;";
            break;
        case u'"':
            out += u"&quot;";
            break;
        case u'\'':
            out += u"&apos;";
            break;
        default:
            out += c;
        }
    }
    return out;
}

QString xmlEntitiesDecode(const QString &text)
{
    if (!text.contains(u'&'))
        return text;
    QString out = text;
    out.replace(u"&quot;"_s, u"\""_s)
        .replace(u"&#039;"_s, u"'"_s)
        .replace(u"&#39;"_s, u"'"_s)
        .replace(u"&apos;"_s, u"'"_s)
        .replace(u"&lt;"_s, u"<"_s)
        .replace(u"&gt;"_s, u">"_s)
        .replace(u"&amp;"_s, u"&"_s);
    return out;
}

QString namespaceDeclarations()
{
    QStringList parts;
    for (const auto &p : prefixes)
        parts.append(u"xmlns:" + QString::fromUtf16(p.prefix) + u"=\"" + *p.uri + u'"');
    return parts.join(u' ');
}

const XmlNode *XmlNode::child(const QName &n) const
{
    for (const auto &c : children) {
        if (c.name == n)
            return &c;
    }
    return nullptr;
}

const XmlNode *XmlNode::child(const QString &localName) const
{
    for (const auto &c : children) {
        if (c.name.name == localName)
            return &c;
    }
    return nullptr;
}

std::vector<const XmlNode *> XmlNode::childrenNamed(const QName &n) const
{
    std::vector<const XmlNode *> result;
    for (const auto &c : children) {
        if (c.name == n)
            result.push_back(&c);
    }
    return result;
}

std::optional<XmlNode> parseXml(const QByteArray &data)
{
    QXmlStreamReader reader(data);
    std::vector<XmlNode> stack;
    std::optional<XmlNode> root;
    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::StartElement) {
            XmlNode node;
            node.name = {reader.namespaceUri().toString(), reader.name().toString()};
            stack.push_back(std::move(node));
        } else if (token == QXmlStreamReader::Characters) {
            if (!stack.empty())
                stack.back().value += reader.text();
        } else if (token == QXmlStreamReader::EndElement) {
            if (stack.empty())
                return std::nullopt;
            XmlNode node = std::move(stack.back());
            stack.pop_back();
            node.value = node.value.trimmed();
            if (stack.empty())
                root = std::move(node);
            else
                stack.back().children.push_back(std::move(node));
        }
    }
    if (reader.hasError())
        return std::nullopt;
    return root;
}

namespace prop {
QName d(const char16_t *name) { return {ns::dav, QString::fromUtf16(name)}; }
QName oc(const char16_t *name) { return {ns::oc, QString::fromUtf16(name)}; }
QName nc(const char16_t *name) { return {ns::nc, QString::fromUtf16(name)}; }

const QName displayName = d(u"displayname");
const QName contentType = d(u"getcontenttype");
const QName contentLength = d(u"getcontentlength");
const QName etag = d(u"getetag");
const QName lastModified = d(u"getlastmodified");
const QName resourceType = d(u"resourcetype");
const QName collection = d(u"collection");
const QName fileId = oc(u"fileid");
const QName size = oc(u"size");
const QName favorite = oc(u"favorite");
const QName permissions = oc(u"permissions");
const QName ownerId = oc(u"owner-id");
const QName ownerDisplayName = oc(u"owner-display-name");
const QName tagDisplayName = oc(u"display-name");
const QName tagUserVisible = oc(u"user-visible");
const QName tagUserAssignable = oc(u"user-assignable");
const QName tagCanAssign = oc(u"can-assign");
const QName hasPreview = nc(u"has-preview");
const QName hidden = nc(u"hidden");
const QName mountType = nc(u"mount-type");
const QName uploadTime = nc(u"upload_time");
const QName metadataSize = nc(u"metadata-photos-size");
const QName metadataOriginalDateTime = nc(u"metadata-photos-original_date_time");
const QName metadataGps = nc(u"metadata-photos-gps");
const QName metadataPlace = nc(u"metadata-photos-place");
const QName metadataPlaceCountry = nc(u"metadata-photos-place-country");
const QName metadataCaption = nc(u"metadata-photos-caption");
const QName metadataExif = nc(u"metadata-photos-exif");
const QName metadataIfd0 = nc(u"metadata-photos-ifd0");
const QName metadataBlurhash = nc(u"metadata-blurhash");
const QName metadataLivePhoto = nc(u"metadata-files-live-photo");
const QName metadataDuration = nc(u"metadata-photos-duration");
const QName faceDetections = nc(u"face-detections");
const QName realPath = nc(u"realpath");
const QName fileName = nc(u"file-name");
const QName nbItems = nc(u"nbItems");
const QName lastPhoto = nc(u"last-photo");
const QName originalName = nc(u"original-name");
const QName location = nc(u"location");
const QName dateRange = nc(u"dateRange");
const QName collaborators = nc(u"collaborators");
const QName filters = nc(u"filters");
const QName cover = nc(u"cover");
const QName albumDescription = nc(u"description");
const QName albumId = nc(u"album-id");
const QName placeCountry = nc(u"place-country");
const QName albumFileOrigin = nc(u"photos-album-file-origin");
const QName collectionFileOriginalFilename = nc(u"photos-collection-file-original-filename");
const QName trashbinFilename = nc(u"trashbin-filename");
const QName trashbinOriginalLocation = nc(u"trashbin-original-location");
const QName trashbinDeletionTime = nc(u"trashbin-deletion-time");

QList<QName> mediaIndex()
{
    return {fileId,        displayName,   contentType,       size,
            etag,          lastModified,  uploadTime,        favorite,
            permissions,   mountType,     ownerId,           hasPreview,
            hidden,        metadataOriginalDateTime, metadataSize, metadataGps,
            metadataPlace, metadataBlurhash, metadataLivePhoto};
}

QList<QName> mediaReconcile()
{
    return {fileId, etag, favorite, metadataPlace};
}

QList<QName> collectionChild()
{
    return {fileId,        contentType,      contentLength,   etag,
            lastModified,  resourceType,     favorite,        permissions,
            hasPreview,    hidden,           metadataOriginalDateTime, metadataSize,
            metadataGps,   metadataPlace,    metadataBlurhash, metadataLivePhoto,
            albumFileOrigin, collectionFileOriginalFilename, fileName, displayName};
}

QList<QName> album()
{
    return {lastPhoto, nbItems, location, dateRange, collaborators, filters, originalName};
}

QList<QName> albumExtended()
{
    return {cover, albumDescription, albumId, lastModified};
}
} // namespace prop

QByteArray propfindBody(const QList<QName> &properties)
{
    QString props;
    for (const auto &p : properties)
        props += p.emptyElement();
    return (header + u"<d:propfind " + namespaceDeclarations() + u"><d:prop>" + props + u"</d:prop></d:propfind>").toUtf8();
}

QByteArray proppatchBody(const QList<std::pair<QName, PropValue>> &set, const QList<QName> &remove)
{
    QString body = header + u"<d:propertyupdate " + namespaceDeclarations() + u'>';
    if (!set.isEmpty()) {
        body += u"<d:set><d:prop>";
        for (const auto &[name, value] : set) {
            const auto tag = name.prefixed();
            body += u'<' + tag + u'>' + (value.isXmlFragment ? value.text : xmlEscape(value.text)) + u"</" + tag + u'>';
        }
        body += u"</d:prop></d:set>";
    }
    if (!remove.isEmpty()) {
        body += u"<d:remove><d:prop>";
        for (const auto &name : remove)
            body += name.emptyElement();
        body += u"</d:prop></d:remove>";
    }
    body += u"</d:propertyupdate>";
    return body.toUtf8();
}

QByteArray filterFilesBody(const QList<QName> &properties, const QList<qint64> &systemTagIds, bool favorite)
{
    QString rules;
    if (favorite)
        rules += u"<oc:favorite>1</oc:favorite>";
    for (const auto id : systemTagIds)
        rules += u"<oc:systemtag>" + QString::number(id) + u"</oc:systemtag>";
    QString props;
    for (const auto &p : properties)
        props += p.emptyElement();
    return (header + u"<oc:filter-files " + namespaceDeclarations() + u"><d:prop>" + props +
            u"</d:prop><oc:filter-rules>" + rules + u"</oc:filter-rules></oc:filter-files>")
        .toUtf8();
}

Condition Condition::all(std::vector<Condition> conditions)
{
    Condition c;
    c.op = Op::And;
    c.children = std::move(conditions);
    return c;
}

Condition Condition::any(std::vector<Condition> conditions)
{
    Condition c;
    c.op = Op::Or;
    c.children = std::move(conditions);
    return c;
}

Condition Condition::negate(Condition condition)
{
    Condition c;
    c.op = Op::Not;
    c.children.push_back(std::move(condition));
    return c;
}

Condition Condition::isCollection()
{
    Condition c;
    c.op = Op::IsCollection;
    return c;
}

Condition Condition::compare(Op op, const QName &p, const QString &v)
{
    Condition c;
    c.op = op;
    c.property = p;
    c.literal = v;
    return c;
}

QString Condition::likeEscaped(const QString &term)
{
    QString out = term;
    out.replace(u"\\"_s, u"\\\\"_s).replace(u"%"_s, u"\\%"_s).replace(u"_"_s, u"\\_"_s);
    return out;
}

QString Condition::xml() const
{
    auto group = [this](const char16_t *tag) {
        if (children.size() == 1)
            return children.front().xml();
        QString inner;
        for (const auto &c : children)
            inner += c.xml();
        return u"<d:" + QString::fromUtf16(tag) + u'>' + inner + u"</d:" + QString::fromUtf16(tag) + u'>';
    };
    auto cmp = [this](const char16_t *tag) {
        const QString t = QString::fromUtf16(tag);
        return u"<d:" + t + u"><d:prop>" + property.emptyElement() + u"</d:prop><d:literal>" + xmlEscape(literal) +
               u"</d:literal></d:" + t + u'>';
    };
    switch (op) {
    case Op::And:
        return group(u"and");
    case Op::Or:
        return group(u"or");
    case Op::Not:
        return u"<d:not>" + (children.empty() ? QString() : children.front().xml()) + u"</d:not>";
    case Op::Eq:
        return cmp(u"eq");
    case Op::Gt:
        return cmp(u"gt");
    case Op::Gte:
        return cmp(u"gte");
    case Op::Lt:
        return cmp(u"lt");
    case Op::Lte:
        return cmp(u"lte");
    case Op::Like:
        return cmp(u"like");
    case Op::IsCollection:
        return QStringLiteral("<d:is-collection/>");
    }
    return {};
}

int Condition::operatorCount() const
{
    switch (op) {
    case Op::And:
    case Op::Or:
    case Op::Not: {
        int count = 1;
        for (const auto &c : children)
            count += c.operatorCount();
        return count;
    }
    default:
        return 1;
    }
}

QByteArray Search::body() const
{
    QString xml = header + u"<d:searchrequest " + namespaceDeclarations() + u"><d:basicsearch><d:select><d:prop>";
    for (const auto &p : select)
        xml += p.emptyElement();
    xml += u"</d:prop></d:select><d:from>";
    for (const auto &scope : scopes)
        xml += u"<d:scope><d:href>" + xmlEscape(scope.href) + u"</d:href><d:depth>" + scope.depth + u"</d:depth></d:scope>";
    xml += u"</d:from><d:where>" + (condition ? condition->xml() : QString()) + u"</d:where>";
    if (!orderBy.isEmpty()) {
        xml += u"<d:orderby>";
        for (const auto &order : orderBy) {
            xml += u"<d:order><d:prop>" + order.property.emptyElement() + u"</d:prop>" +
                   (order.descending ? u"<d:descending/>"_s : u"<d:ascending/>"_s) + u"</d:order>";
        }
        xml += u"</d:orderby>";
    }
    if (limit || offset) {
        xml += u"<d:limit>";
        if (limit)
            xml += u"<d:nresults>" + QString::number(*limit) + u"</d:nresults>";
        if (offset)
            xml += u"<ns:firstresult>" + QString::number(*offset) + u"</ns:firstresult>";
        xml += u"</d:limit>";
    }
    xml += u"</d:basicsearch></d:searchrequest>";
    return xml.toUtf8();
}

bool Resource::isCollection() const
{
    const auto it = properties.constFind(prop::resourceType);
    if (it != properties.cend() && it->child(prop::collection))
        return true;
    return href.endsWith(u'/');
}

const XmlNode *Resource::node(const QName &name) const
{
    const auto it = properties.constFind(name);
    return it == properties.cend() ? nullptr : &*it;
}

std::optional<QString> Resource::string(const QName &name) const
{
    // QXmlStreamReader has decoded the entities already; decoding again would turn a name like "a &amp; b" (sent as
    // "a &amp;amp; b") into "a & b".
    const auto *n = node(name);
    if (!n || n->value.isEmpty())
        return std::nullopt;
    return n->value;
}

std::optional<QString> Resource::jsonText(const QName &name) const
{
    auto text = string(name);
    if (!text)
        return text;
    // Tolerates JSON that a server escaped once more (`&quot;` after XML decoding), as the Apple app does.
    QJsonParseError error;
    QJsonDocument::fromJson(text->toUtf8(), &error);
    if (error.error != QJsonParseError::NoError && text->contains(u"&quot;")) {
        const auto decoded = xmlEntitiesDecode(*text);
        QJsonDocument::fromJson(decoded.toUtf8(), &error);
        if (error.error == QJsonParseError::NoError)
            return decoded;
    }
    return text;
}

std::optional<qint64> Resource::toInt64(const QName &name) const
{
    const auto s = string(name);
    if (!s)
        return std::nullopt;
    bool ok = false;
    const qint64 v = s->toLongLong(&ok);
    if (ok)
        return v;
    const double d = s->toDouble(&ok);
    if (ok && std::isfinite(d))
        return qint64(d);
    return std::nullopt;
}

std::optional<int> Resource::toInt(const QName &name) const
{
    const auto v = toInt64(name);
    return v ? std::optional<int>(int(*v)) : std::nullopt;
}

std::optional<double> Resource::toDouble(const QName &name) const
{
    const auto s = string(name);
    if (!s)
        return std::nullopt;
    bool ok = false;
    const double d = s->toDouble(&ok);
    return ok ? std::optional(d) : std::nullopt;
}

std::optional<bool> Resource::toBool(const QName &name) const
{
    const auto s = string(name);
    if (!s)
        return std::nullopt;
    const auto v = s->toLower();
    return v == u"1" || v == u"true";
}

std::optional<double> Resource::httpDate(const QName &name) const
{
    const auto s = string(name);
    return s ? parseHttpDate(*s) : std::nullopt;
}

QString Resource::lastPathComponent() const
{
    QString trimmed = href;
    if (trimmed.endsWith(u'/'))
        trimmed.chop(1);
    return trimmed.section(u'/', -1);
}

static int statusCode(const QString &line)
{
    const auto parts = line.split(u' ', Qt::SkipEmptyParts);
    return parts.size() > 1 ? parts[1].toInt() : 0;
}

std::optional<std::vector<Resource>> parseMultiStatus(const QByteArray &data)
{
    const auto root = parseXml(data);
    if (!root || root->name != QName{ns::dav, QStringLiteral("multistatus")})
        return std::nullopt;
    std::vector<Resource> result;
    const QName responseName{ns::dav, QStringLiteral("response")};
    const QName hrefName{ns::dav, QStringLiteral("href")};
    const QName propstatName{ns::dav, QStringLiteral("propstat")};
    const QName statusName{ns::dav, QStringLiteral("status")};
    const QName propName{ns::dav, QStringLiteral("prop")};
    for (const auto *response : root->childrenNamed(responseName)) {
        const auto *href = response->child(hrefName);
        if (!href)
            continue;
        Resource resource;
        resource.rawHref = href->value;
        resource.href = QUrl::fromPercentEncoding(href->value.toUtf8());
        for (const auto *propstat : response->childrenNamed(propstatName)) {
            const auto *statusNode = propstat->child(statusName);
            const int status = statusNode ? statusCode(statusNode->value) : 200;
            const auto *propNode = propstat->child(propName);
            if (!propNode)
                continue;
            for (const auto &child : propNode->children) {
                if (status >= 200 && status < 300)
                    resource.properties.insert(child.name, child);
                else
                    resource.missing.insert(child.name);
            }
        }
        if (const auto *status = response->child(statusName))
            resource.status = statusCode(status->value);
        result.push_back(std::move(resource));
    }
    return result;
}

std::optional<double> parseHttpDate(const QString &text)
{
    // "Tue, 14 Oct 2025 12:00:00 GMT" (RFC 1123).
    auto dt = QDateTime::fromString(text, Qt::RFC2822Date);
    if (!dt.isValid()) {
        static const QLocale c = QLocale::c();
        dt = c.toDateTime(text, QStringLiteral("ddd, dd MMM yyyy HH:mm:ss 'GMT'"));
        if (dt.isValid())
            dt.setTimeZone(QTimeZone::UTC);
    }
    if (!dt.isValid())
        return std::nullopt;
    return double(dt.toSecsSinceEpoch());
}

QString formatHttpDate(double seconds)
{
    static const QLocale c = QLocale::c();
    return c.toString(QDateTime::fromSecsSinceEpoch(qint64(seconds), QTimeZone::UTC),
                      QStringLiteral("ddd, dd MMM yyyy HH:mm:ss 'GMT'"));
}

QString isoDate(double seconds)
{
    return QDateTime::fromSecsSinceEpoch(qint64(std::floor(seconds)), QTimeZone::UTC).toString(Qt::ISODate);
}

QString number(double value)
{
    if (value == std::round(value))
        return QString::number(qint64(value));
    return QString::number(value, 'g', 17);
}

} // namespace ncp::dav
