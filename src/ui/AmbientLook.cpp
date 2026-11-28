// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AmbientLook.h"

#include "AmbientQueries.h"
#include "Models.h"
#include "domain/AmbientKeyPhoto.h"
#include "domain/AmbientPalette.h"
#include "media/Decoders.h"
#include "platform/AmbientDesktop.h"
#include "store/Sqlite.h"

#include <QGuiApplication>
#include <QLoggingCategory>
#include <QSettings>
#include <QStyleHints>
#include <QtConcurrent/QtConcurrentRun>
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
#include <QAccessibilityHints>
#endif

using namespace Qt::StringLiterals;

Q_LOGGING_CATEGORY(lcAmbientLook, "ncp.ambient.look")

namespace ncp::ui {

AmbientLook *AmbientLook::instance()
{
    static auto *look = new AmbientLook(qApp);
    return look;
}

AmbientLook *AmbientLook::create(QQmlEngine *, QJSEngine *)
{
    QJSEngine::setObjectOwnership(instance(), QJSEngine::CppOwnership);
    return instance();
}

AmbientLook::AmbientLook(QObject *parent)
    : QObject(parent)
{
    QSettings settings;
    m_viewerBackground = settings.value(u"look/viewerBackground"_s, u"photo"_s).toString();
    m_tintHeaders = settings.value(u"look/tintHeaders"_s, true).toBool();
    m_livingCovers = settings.value(u"look/livingCovers"_s, true).toBool();
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    connect(QGuiApplication::styleHints()->accessibility(), &QAccessibilityHints::contrastPreferenceChanged, this,
            &AmbientLook::contrastChanged);
#endif
    // Album contents changed: the covers are chosen again (at most every few seconds).
    m_invalidate.setSingleShot(true);
    m_invalidate.setInterval(3000);
    connect(&m_invalidate, &QTimer::timeout, this, [this] {
        m_covers.clear();
        ++m_coverRevision;
        Q_EMIT coversChanged();
    });
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this, [this](const QString &path, const QSet<QString> &tables) {
        if (m_session && path == m_session->databasePath() && (tables.contains(u"albumItem"_s) || tables.contains(u"album"_s)))
            m_invalidate.start();
    });
}

void AmbientLook::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    m_covers.clear();
    m_pendingCovers.clear();
    ++m_generation;
    Q_EMIT sessionChanged();
    ++m_coverRevision;
    Q_EMIT coversChanged();
}

bool AmbientLook::reduceMotion() const
{
    return platform::AmbientDesktop::reduceMotion();
}

bool AmbientLook::increaseContrast() const
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    return QGuiApplication::styleHints()->accessibility()->contrastPreference() == Qt::ContrastPreference::HighContrast;
#else
    return false;
#endif
}

void AmbientLook::save()
{
    QSettings settings;
    settings.setValue(u"look/viewerBackground"_s, m_viewerBackground);
    settings.setValue(u"look/tintHeaders"_s, m_tintHeaders);
    settings.setValue(u"look/livingCovers"_s, m_livingCovers);
    Q_EMIT settingsChanged();
}

void AmbientLook::setViewerBackground(const QString &value)
{
    if (m_viewerBackground == value)
        return;
    m_viewerBackground = value;
    save();
}

void AmbientLook::setTintHeaders(bool value)
{
    if (m_tintHeaders == value)
        return;
    m_tintHeaders = value;
    save();
}

void AmbientLook::setLivingCovers(bool value)
{
    if (m_livingCovers == value)
        return;
    m_livingCovers = value;
    save();
    ++m_coverRevision;
    Q_EMIT coversChanged();
}

QColor AmbientLook::tint(const QString &blurhash, const QString &role) const
{
    const auto tintRole = domain::PhotoTint::roleFromString(role);
    if (blurhash.isEmpty() || !tintRole)
        return Qt::transparent;
    const QString key = role + u'|' + blurhash;
    if (const auto found = m_tints.constFind(key); found != m_tints.constEnd())
        return *found;
    const QImage pixels = media::decodeBlurHash(blurhash, 8, 8).convertToFormat(QImage::Format_RGB32);
    QColor result = Qt::transparent;
    if (!pixels.isNull()) {
        std::vector<domain::PaletteColor> colors;
        colors.reserve(64);
        for (int y = 0; y < pixels.height(); ++y) {
            for (int x = 0; x < pixels.width(); ++x) {
                const QRgb rgb = pixels.pixel(x, y);
                colors.push_back(domain::PaletteColor::fromBytes(qRed(rgb), qGreen(rgb), qBlue(rgb)));
            }
        }
        if (const auto dominant = domain::PhotoPalette::dominant(colors)) {
            const auto toned = domain::PhotoTint::tone(*tintRole, *dominant);
            result = QColor::fromRgbF(float(toned.red), float(toned.green), float(toned.blue));
        }
    }
    if (m_tints.size() > 2000)
        m_tints.clear();
    m_tints.insert(key, result);
    return result;
}

QColor AmbientLook::backdrop(const QString &blurhash) const
{
    if (m_viewerBackground != u"photo" || increaseContrast())
        return Qt::black;
    const QColor color = tint(blurhash, u"backdrop"_s);
    return color.alpha() == 0 ? QColor(Qt::black) : color;
}

QColor AmbientLook::headerWash(const QString &blurhash, bool dark) const
{
    if (!m_tintHeaders || increaseContrast())
        return Qt::transparent;
    return tint(blurhash, dark ? u"headerDark"_s : u"headerLight"_s);
}

QString AmbientLook::blurhash(qint64 fileId) const
{
    if (!m_session || fileId <= 0)
        return {};
    try {
        return m_session->store().blurhash(fileId);
    } catch (const store::SqlError &) {
        return {};
    }
}

QVariantList AmbientLook::livingCover(const QString &albumId)
{
    if (!m_session || albumId.isEmpty() || !m_livingCovers || reduceMotion())
        return {};
    if (const auto found = m_covers.constFind(albumId); found != m_covers.constEnd())
        return *found;
    if (m_pendingCovers.contains(albumId))
        return {};
    m_pendingCovers.insert(albumId);
    const QString path = m_session->databasePath();
    const auto generation = m_generation;
    QtConcurrent::run([path, albumId]() -> QVariantList {
        QVariantList result;
        try {
            auto &store = AmbientQueries::reader(path);
            const auto photos = AmbientQueries::photos(store, u"album"_s, albumId, 300);
            if (photos.size() < 2)
                return result;
            QList<qint64> ids;
            for (const auto &photo : photos)
                ids.append(photo.fileId);
            QSet<qint64> withBlurhash;
            auto statement = store.db().prepare(u"SELECT fileId FROM media WHERE blurhash IS NOT NULL AND blurhash != '' AND fileId IN ("_s +
                                                store::idList(ids) + u')');
            while (statement.step())
                withBlurhash.insert(statement.int64(0));
            std::vector<domain::AmbientKeyPhoto::Traits> traits;
            for (const auto &photo : photos) {
                domain::AmbientKeyPhoto::Traits t;
                t.isFavorite = photo.isFavorite;
                t.hasPreview = photo.hasPreview;
                t.aspectRatio = photo.height > 0 ? double(photo.width) / photo.height : 1;
                t.isPNG = photo.mimeType == u"image/png";
                t.hasBlurhash = withBlurhash.isEmpty() || withBlurhash.contains(photo.fileId);
                traits.push_back(t);
            }
            std::optional<qint64> cover;
            if (const auto album = store.album(albumId))
                cover = album->displayCover();
            const auto chosen = domain::AmbientKeyPhoto::livingCover(ids, traits, cover, 4);
            for (const qint64 id : chosen) {
                const auto &photo = photos[size_t(ids.indexOf(id))];
                result.append(QVariantMap{{u"fileId"_s, id},
                                          {u"source"_s, previewUrl(id, photo.etag, 256, photo.mimeType, photo.collectionPath, photo.hasPreview)}});
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcAmbientLook) << "living cover:" << error.message();
        }
        return result;
    }).then(this, [this, albumId, generation](QVariantList covers) {
        m_pendingCovers.remove(albumId);
        if (generation != m_generation)
            return;
        m_covers.insert(albumId, covers);
        ++m_coverRevision;
        Q_EMIT coversChanged();
    });
    return {};
}

} // namespace ncp::ui
