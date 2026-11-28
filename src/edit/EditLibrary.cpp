// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditLibrary.h"

#include "EditFiles.h"
#include "EditPresets.h"
#include "EditRenderer.h"
#include "RecipeSync.h"
#include "media/Decoders.h"
#include "store/AccountStore.h"
#include "store/Sqlite.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QTimeZone>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcEdit, "ncp.edit")

using namespace Qt::StringLiterals;

namespace ncp::edit {

namespace {
/// Pull at most this often after a library sync, and when a photo is viewed.
constexpr qint64 pullAfterSyncMs = 3 * 60 * 1000;
constexpr qint64 pullOnViewMs = 60 * 1000;

QList<FileId> fileIdList(const QVariantList &list)
{
    QList<FileId> ids;
    for (const auto &v : list)
        ids.append(v.toLongLong());
    return ids;
}
} // namespace

// MARK: - Renditions

Renditions::Renditions(QString cacheDirectory)
    : m_directory(std::move(cacheDirectory))
{
}

void Renditions::set(FileId fileId, const std::optional<EditRecipe> &recipe)
{
    QMutexLocker lock(&m_mutex);
    if (recipe && recipe->changesStill()) {
        m_recipes.insert(fileId, std::make_shared<const EditRecipe>(*recipe));
        m_tags.insert(fileId, recipe->renderingDigest());
    } else {
        m_recipes.remove(fileId);
        m_tags.remove(fileId);
    }
}

std::shared_ptr<const EditRecipe> Renditions::get(FileId fileId) const
{
    QMutexLocker lock(&m_mutex);
    return m_recipes.value(fileId);
}

QString Renditions::tag(FileId fileId) const
{
    QMutexLocker lock(&m_mutex);
    return m_tags.value(fileId);
}

QString Renditions::path(const media::ImageKey &key, const QString &digest) const
{
    // Inside the previews folder, so the pipeline's trimming keeps them in bounds.
    const auto shard = QStringLiteral("%1").arg(quint64(key.fileId) % 256, 2, 16, QLatin1Char('0'));
    const auto etag = QString::fromLatin1(QCryptographicHash::hash(key.etag.toUtf8(), QCryptographicHash::Md5).toHex().left(10));
    return m_directory + u"/previews/edited/"_s + QString::number(key.bucket) + u'/' + shard + u'/' + QString::number(key.fileId) +
           u'-' + etag + u'-' + digest + u".jpg"_s;
}

QImage Renditions::cachedRendition(const media::ImageKey &key) const
{
    const QString file = path(key, key.edit);
    if (!QFileInfo::exists(file))
        return {};
    QImage image(file);
    return image;
}

QImage Renditions::render(const media::ImageKey &key, const QImage &preview) const
{
    const auto recipe = get(key.fileId);
    if (!recipe)
        return preview;
    const QImage rendered = EditRenderer::render(preview, *recipe);
    if (rendered.isNull())
        return preview;
    const QString file = path(key, recipe->renderingDigest());
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile save(file);
    if (save.open(QIODevice::WriteOnly) && rendered.save(&save, "JPEG", 90))
        save.commit();
    return rendered;
}

// MARK: - EditLibrary

EditLibrary::EditLibrary(QString databasePath, net::ServerConnection connection, QString cacheDirectory,
                         media::ImagePipeline *pipeline, QObject *parent)
    : QObject(parent)
    , m_databasePath(std::move(databasePath))
    , m_connection(std::move(connection))
    , m_cacheDirectory(std::move(cacheDirectory))
    , m_pipeline(pipeline)
    , m_store(std::make_unique<store::AccountStore>(m_databasePath))
    , m_renditions(std::make_shared<Renditions>(m_cacheDirectory))
{
    qRegisterMetaType<QList<ncp::FileId>>();
    try {
        for (const auto &row : RecipeStore(m_store->db()).all()) {
            if (row.newerFormat) {
                m_newer.insert(row.fileId);
                continue;
            }
            if (row.json.isEmpty())
                continue;
            if (const auto parsed = EditRecipe::parse(row.json); parsed.recipe)
                m_renditions->set(row.fileId, parsed.recipe);
        }
    } catch (const store::SqlError &error) {
        qCWarning(lcEdit) << error.message();
    }
    if (m_pipeline)
        m_pipeline->setRenditionHook(m_renditions);
    // edit2: presets, kept next to the account's database.
    m_presets = new EditPresets(m_connection, m_databasePath + u".edit-presets.json"_s, this, this);
}

EditLibrary::~EditLibrary()
{
    shutdown();
    if (m_pipeline)
        m_pipeline->setRenditionHook(nullptr);
}

void EditLibrary::start()
{
    if (m_sync)
        return;
    m_sync = new RecipeSync(m_databasePath, m_connection);
    m_sync->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_sync, &QObject::deleteLater);
    connect(this, &EditLibrary::pushRequested, m_sync, &RecipeSync::push);
    connect(this, &EditLibrary::pullRequested, m_sync, &RecipeSync::pull);
    connect(m_sync, &RecipeSync::changed, this, &EditLibrary::reload);
    connect(m_sync, &RecipeSync::failed, this, [this](const QString &text) { Q_EMIT message(tr("Edits could not be saved: %1").arg(text)); });
    m_thread.setObjectName(u"EditSync"_s);
    m_thread.start();
    Q_EMIT pushRequested();
    refresh(false);
}

void EditLibrary::shutdown()
{
    if (m_thread.isRunning()) {
        m_thread.quit();
        m_thread.wait(10'000);
    }
    m_sync = nullptr;
}

std::optional<EditRecipe> EditLibrary::recipe(FileId fileId) const
{
    try {
        const auto row = RecipeStore(m_store->db()).get(fileId);
        if (!row || row->json.isEmpty() || row->newerFormat)
            return std::nullopt;
        return EditRecipe::parse(row->json).recipe;
    } catch (const store::SqlError &error) {
        qCWarning(lcEdit) << error.message();
        return std::nullopt;
    }
}

std::optional<MediaItem> EditLibrary::item(FileId fileId) const
{
    try {
        return m_store->anyItem(fileId);
    } catch (const store::SqlError &) {
        return std::nullopt;
    }
}

bool EditLibrary::isEditable(FileId fileId) const
{
    const auto found = item(fileId);
    return found && found->kind == MediaKind::Image;
}

void EditLibrary::save(FileId fileId, EditRecipe recipe)
{
    if (recipe.isIdentity()) {
        revert(fileId);
        return;
    }
    // Whole seconds, as the file stores them: the conflict rule compares like with like.
    recipe.updatedAt = QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch(), QTimeZone::UTC);
    if (const auto found = item(fileId))
        recipe.original = EditRecipe::Original{found->name, found->etag, found->width, found->height};
    try {
        RecipeStore(m_store->db()).putLocal(fileId, recipe.toJson(), double(recipe.updatedAt.toSecsSinceEpoch()));
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
        return;
    }
    m_newer.remove(fileId);
    m_renditions->set(fileId, recipe);
    notify({fileId});
    Q_EMIT pushRequested();
}

void EditLibrary::revert(qint64 fileId)
{
    try {
        RecipeStore(m_store->db()).revertLocal(fileId, double(QDateTime::currentSecsSinceEpoch()));
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
        return;
    }
    m_newer.remove(fileId);
    m_renditions->set(fileId, std::nullopt);
    notify({fileId});
    Q_EMIT pushRequested();
}

void EditLibrary::reload(const QList<FileId> &fileIds)
{
    for (const FileId fileId : fileIds) {
        std::optional<EditRecipe> current;
        bool newer = false;
        try {
            if (const auto row = RecipeStore(m_store->db()).get(fileId)) {
                newer = row->newerFormat;
                if (!newer && !row->json.isEmpty())
                    current = EditRecipe::parse(row->json).recipe;
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcEdit) << error.message();
        }
        if (newer)
            m_newer.insert(fileId);
        else
            m_newer.remove(fileId);
        m_renditions->set(fileId, current);
    }
    notify(fileIds);
}

void EditLibrary::notify(const QList<FileId> &fileIds)
{
    ++m_revision;
    Q_EMIT changed();
    for (const FileId fileId : fileIds)
        Q_EMIT recipeChanged(fileId);
    if (m_pipeline)
        m_pipeline->renditionsChanged(fileIds);
}

bool EditLibrary::hasEdit(qint64 fileId) const
{
    return !m_renditions->tag(fileId).isEmpty();
}

bool EditLibrary::isNewerFormat(qint64 fileId) const
{
    return m_newer.contains(fileId);
}

QSizeF EditLibrary::editedSize(qint64 fileId, double width, double height) const
{
    const auto r = m_renditions->get(fileId);
    if (!r || width <= 0 || height <= 0)
        return {width, height};
    // On a large stand-in picture, so rounding does not change the aspect.
    const double scale = 4000 / std::max(width, height);
    const QSize size = ncp::edit::editedSize(r->edits, QSize(int(std::round(width * scale)), int(std::round(height * scale))));
    return {size.width() / scale, size.height() / scale};
}

bool EditLibrary::hasLook(qint64 fileId) const
{
    const auto r = recipe(fileId);
    return r && r->hasLook();
}

void EditLibrary::copyEdits(qint64 fileId)
{
    const auto r = recipe(fileId);
    if (!r || !r->hasLook()) {
        Q_EMIT message(tr("This photo has no edits to copy."));
        return;
    }
    m_clipboard = r->look();
    Q_EMIT clipboardChanged();
    Q_EMIT message(tr("Edits copied."));
}

void EditLibrary::copyLook(const EditRecipe &recipe)
{
    m_clipboard = recipe.look();
    Q_EMIT clipboardChanged();
    Q_EMIT message(tr("Edits copied."));
}

int EditLibrary::pasteEdits(const QVariantList &fileIds)
{
    if (!m_clipboard)
        return 0;
    int count = 0;
    for (const FileId fileId : fileIdList(fileIds)) {
        const auto found = item(fileId);
        if (!found || found->kind != MediaKind::Image || isNewerFormat(fileId))
            continue;
        EditRecipe target = recipe(fileId).value_or(EditRecipe());
        target.applyLook(*m_clipboard, MimeTypes::isRaw(found->mimeType, found->name));
        save(fileId, target);
        ++count;
    }
    if (count > 0)
        Q_EMIT message(tr("Edits pasted to %n photo(s).", nullptr, count));
    return count;
}

void EditLibrary::rotate(const QVariantList &fileIds, bool clockwise)
{
    for (const FileId fileId : fileIdList(fileIds)) {
        if (!isEditable(fileId) || isNewerFormat(fileId))
            continue;
        EditRecipe target = recipe(fileId).value_or(EditRecipe());
        target.edits.rotate(clockwise);
        save(fileId, target);
    }
}

bool EditLibrary::canApplyToFile(qint64 fileId) const
{
    const auto found = item(fileId);
    return found && found->isOwnStorage() && found->permissions.canWrite() && files::canRewrite(found->name) && hasEdit(fileId);
}

void EditLibrary::saveAsCopy(qint64 fileId)
{
    renderFile(fileId, false);
}

void EditLibrary::applyToFile(qint64 fileId)
{
    if (!canApplyToFile(fileId)) {
        Q_EMIT message(tr("Edits can be written only into your own JPEG and PNG files. Use Save as Copy."));
        return;
    }
    renderFile(fileId, true);
}

void EditLibrary::setBusy(int delta)
{
    m_busy += delta;
    Q_EMIT busyChanged();
}

void EditLibrary::renderFile(FileId fileId, bool replace)
{
    const auto found = item(fileId);
    const auto current = m_renditions->get(fileId);
    if (!found || !current) {
        Q_EMIT message(tr("This photo has no edits."));
        return;
    }
    struct Result
    {
        QString error;
        QString written;
    };
    const MediaItem media = *found;
    const EditRecipe recipe = *current;
    const net::ServerConnection connection = m_connection;
    setBusy(1);
    Q_EMIT message(replace ? tr("Writing the edit into the file…") : tr("Saving an edited copy…"));
    QtConcurrent::run([media, recipe, connection, replace]() -> Result {
        try {
            net::DavClient dav(connection);
            const auto original = dav.get(connection.originalUrl(media.path));
            const QImage picture = media::decodeData(original.data, 0, media.mimeType);
            if (picture.isNull())
                return {QCoreApplication::translate("EditLibrary", "The original could not be read."), {}};
            const QImage rendered = EditRenderer::render(picture, recipe);
            const QFileInfo name(media.name);
            if (replace) {
                if (!files::keepOriginal(dav, media.fileId, media.modifiedAt))
                    return {QCoreApplication::translate("EditLibrary", "The server does not keep file versions, so the original "
                                                                      "could not be kept. Nothing was changed."),
                            {}};
                const bool png = name.suffix().compare(u"png"_s, Qt::CaseInsensitive) == 0;
                const QByteArray data = files::encode(rendered, png ? u"png"_s : u"jpg"_s, original.data);
                const int status = files::put(dav, media.path, data, media.etag, png ? "image/png" : "image/jpeg");
                if (status == 412)
                    return {QCoreApplication::translate("EditLibrary", "The photo was changed on the server. Nothing was overwritten."), {}};
                if (status < 200 || status >= 300)
                    net::HttpClient::throwIfError(net::Response{status, {}, {}, {}});
                return {{}, media.name};
            }
            const QByteArray data = files::encode(rendered, u"jpg"_s, original.data);
            const QString directory = media.directory() == u"/" ? QString() : media.directory();
            for (int i = 1; i <= 50; ++i) {
                const QString fileName = i == 1 ? QCoreApplication::translate("EditLibrary", "%1 (edited).jpg").arg(name.completeBaseName())
                                                : QCoreApplication::translate("EditLibrary", "%1 (edited %2).jpg").arg(name.completeBaseName()).arg(i);
                const int status = files::put(dav, directory + u'/' + fileName, data, {}, "image/jpeg");
                if (status == 412)
                    continue;
                if (status < 200 || status >= 300)
                    net::HttpClient::throwIfError(net::Response{status, {}, {}, {}});
                return {{}, fileName};
            }
            return {QCoreApplication::translate("EditLibrary", "No free file name for the copy."), {}};
        } catch (const net::NetworkError &error) {
            return {error.description(), {}};
        }
    }).then(this, [this, fileId, replace](const Result &result) {
        setBusy(-1);
        if (!result.error.isEmpty()) {
            Q_EMIT message(result.error);
            return;
        }
        if (replace) {
            // The edit is part of the file now (EDIT-FORMAT §6.3).
            revert(fileId);
            Q_EMIT message(tr("The edit was written into “%1”. The original is kept as a file version.").arg(result.written));
        } else {
            Q_EMIT message(tr("Saved “%1”.").arg(result.written));
        }
        Q_EMIT filesChanged();
    });
}

void EditLibrary::restoreOriginal(qint64 fileId)
{
    const net::ServerConnection connection = m_connection;
    setBusy(1);
    QtConcurrent::run([connection, fileId]() -> QString {
        try {
            files::restoreOriginal(net::DavClient(connection), fileId);
            return {};
        } catch (const net::NetworkError &error) {
            return error.kind() == net::NetworkError::Kind::NotFound
                       ? QCoreApplication::translate("EditLibrary", "There is no kept original of this photo.")
                       : error.description();
        }
    }).then(this, [this](const QString &error) {
        setBusy(-1);
        Q_EMIT message(error.isEmpty() ? tr("The original was restored.") : error);
        if (error.isEmpty())
            Q_EMIT filesChanged();
    });
}

void EditLibrary::refresh(bool force)
{
    m_lastPull.restart();
    Q_EMIT pullRequested(force);
}

QString EditLibrary::recipeJson(qint64 fileId) const
{
    const auto r = recipe(fileId);
    return r ? QString::fromUtf8(r->toJson()) : QString();
}

void EditLibrary::noteViewed(FileId)
{
    if (!m_lastPull.isValid() || m_lastPull.elapsed() > pullOnViewMs)
        refresh(false);
}

void EditLibrary::syncFinished()
{
    Q_EMIT pushRequested();
    if (!m_lastPull.isValid() || m_lastPull.elapsed() > pullAfterSyncMs)
        refresh(false);
}

} // namespace ncp::edit

namespace ncp::edit {

QString EditLibrary::liveEffect(qint64 fileId) const
{
    const auto found = recipe(FileId(fileId));
    return found && found->live ? found->live->effect : QStringLiteral("live");
}

} // namespace ncp::edit
