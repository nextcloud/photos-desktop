// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported in spirit from photos-apple: PhotosCore/SessionModel+Extras.swift (`sendPostcard`).

#include "PostcardModel.h"

#include "CollageImageLoader.h"
#include "CollageImageStore.h"
#include "PostcardMail.h"
#include "PostcardRenderer.h"
#include "net/Uploader.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcPostcard, "ncp.postcard")

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
constexpr int photoBucket = 2048;

struct SendResult
{
    QString folder;
    QString link;
    QString error;
};

/// Creates `/Postcards` (with `.nomedia`) and a free card folder in it, uploads both sides and makes the link.
SendResult sendCard(const net::ServerConnection &connection, const QStringList &sides, const QDateTime &date,
                    const QString &place, const QString &recipient, const QString &message, bool publicLinks)
{
    SendResult result;
    try {
        net::DavClient dav(connection);
        const QString root = domain::PostcardFiles::rootFolder;
        auto request = [&](const QByteArray &method, const QString &path) {
            net::Request r;
            r.method = method;
            r.url = connection.filesUrl(path);
            r.headers = connection.standardHeaders();
            return r;
        };
        const auto rootResponse = dav.send(request("MKCOL", root));
        if (rootResponse.status != 201 && rootResponse.status != 405)
            net::HttpClient::throwIfError(rootResponse);
        // Sent cards stay out of the timeline (the server and both apps honour `.nomedia`).
        auto nomedia = request("PUT", root + u"/.nomedia"_s);
        nomedia.header("If-None-Match", "*");
        const auto nomediaResponse = dav.send(nomedia);
        if ((nomediaResponse.status < 200 || nomediaResponse.status >= 300) && nomediaResponse.status != 412)
            net::HttpClient::throwIfError(nomediaResponse);
        for (int attempt = 1; attempt <= 50 && result.folder.isEmpty(); ++attempt) {
            const QString folder = root + u'/' + domain::PostcardFiles::folderName(date, place, attempt);
            const auto response = dav.send(request("MKCOL", folder));
            if (response.status == 201)
                result.folder = folder;
            else if (response.status != 405)
                net::HttpClient::throwIfError(response);
        }
        if (result.folder.isEmpty())
            throw net::NetworkError(net::NetworkError::Kind::Conflict);
        net::Uploader uploader(connection);
        uploader.upload(sides.value(0), result.folder, domain::PostcardFiles::frontFileName(), QDateTime::currentSecsSinceEpoch());
        uploader.upload(sides.value(1), result.folder, domain::PostcardFiles::backFileName(), QDateTime::currentSecsSinceEpoch());
        if (publicLinks) {
            // An ordinary read-only link; its note (the message) shows on the stock public page.
            net::OcsClient ocs(connection);
            const QString label = recipient.trimmed().isEmpty()
                                      ? QCoreApplication::translate("PostcardModel", "Postcard")
                                      : QCoreApplication::translate("PostcardModel", "Postcard to %1").arg(recipient.trimmed());
            const auto share = ocs.request("POST", u"ocs/v2.php/apps/files_sharing/api/v1/shares"_s, {},
                                           {{u"path"_s, result.folder}, {u"shareType"_s, u"3"_s}, {u"permissions"_s, u"1"_s},
                                            {u"label"_s, label}, {u"note"_s, message}})
                                   .toObject();
            result.link = share.value(u"url"_s).toString();
            const QString id = share.value(u"id"_s).toVariant().toString();
            if (!message.isEmpty() && share.value(u"note"_s).toString() != message && !id.isEmpty())
                ocs.request("PUT", u"ocs/v2.php/apps/files_sharing/api/v1/shares/"_s + id, {}, {{u"note"_s, message}});
        }
    } catch (const net::NetworkError &error) {
        if (result.folder.isEmpty() || result.link.isEmpty())
            result.error = error.description();
        qCWarning(lcPostcard) << "sending failed:" << error.message();
    }
    return result;
}
} // namespace

PostcardModel::PostcardModel(QObject *parent)
    : QObject(parent)
{
    m_content.date = QDateTime::currentDateTime();
    m_previewTimer.setSingleShot(true);
    m_previewTimer.setInterval(60);
    connect(&m_previewTimer, &QTimer::timeout, this, &PostcardModel::renderPreview);
}

PostcardModel::~PostcardModel()
{
    CollageImageStore::remove(m_frontSource);
    CollageImageStore::remove(m_backSource);
}

void PostcardModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    CollageImageStore::installFor(this);
    Q_EMIT sessionChanged();
    loadPhoto();
}

void PostcardModel::setFileId(qint64 fileId)
{
    if (fileId == m_fileId)
        return;
    m_fileId = fileId;
    m_sent = false;
    m_link.clear();
    m_folder.clear();
    Q_EMIT stateChanged();
    loadPhoto();
}

void PostcardModel::loadPhoto()
{
    if (!m_session || m_fileId <= 0)
        return;
    if (const auto item = m_session->store().anyItem(m_fileId)) {
        m_content.place = item->place;
        m_content.date = QDateTime::fromSecsSinceEpoch(qint64(item->timestamp()));
        const int width = item->width.value_or(0);
        const int height = item->height.value_or(0);
        m_photoAspect = width > 0 && height > 0 ? double(width) / height : 1.5;
        if (!m_greetingEdited)
            m_content.greeting = domain::PostcardContent::defaultGreeting(item->place);
    }
    Q_EMIT photoChanged();
    Q_EMIT contentChanged();
    m_loading = true;
    Q_EMIT previewChanged();
    QPointer<PostcardModel> self(this);
    const qint64 wanted = m_fileId;
    CollageImageLoader::load(m_session, {m_fileId}, photoBucket, [self, wanted](const QHash<qint64, QImage> &images) {
        if (!self || self->m_fileId != wanted)
            return;
        self->m_photo = images.value(wanted);
        if (!self->m_photo.isNull())
            self->m_photoAspect = double(self->m_photo.width()) / std::max(1, self->m_photo.height());
        self->m_loading = false;
        Q_EMIT self->photoChanged();
        Q_EMIT self->previewChanged();
        self->schedulePreview();
    });
}

void PostcardModel::setStyle(const QString &style)
{
    const auto value = domain::postcardStyleFromName(style);
    if (value == m_content.style)
        return;
    m_content.style = value;
    Q_EMIT contentChanged();
    schedulePreview();
}

void PostcardModel::setMessage(const QString &message)
{
    if (message == m_content.message)
        return;
    m_content.message = message;
    Q_EMIT contentChanged();
    schedulePreview();
}

void PostcardModel::setRecipient(const QString &recipient)
{
    if (recipient == m_content.recipient)
        return;
    m_content.recipient = recipient;
    Q_EMIT contentChanged();
    schedulePreview();
}

void PostcardModel::setGreeting(const QString &greeting)
{
    if (greeting == m_content.greeting)
        return;
    m_content.greeting = greeting;
    m_greetingEdited = true;
    Q_EMIT contentChanged();
    schedulePreview();
}

void PostcardModel::setStamp(const QString &stamp)
{
    if (stamp == m_content.stamp || !PostcardRenderer::stampDesigns().contains(stamp))
        return;
    m_content.stamp = stamp;
    Q_EMIT contentChanged();
    schedulePreview();
}

QStringList PostcardModel::stampDesigns() const
{
    return PostcardRenderer::stampDesigns();
}

double PostcardModel::aspect() const
{
    const QSizeF size = domain::PostcardLayout::forPhoto(m_photoAspect).size();
    return size.width() / size.height();
}

bool PostcardModel::canAttach() const
{
    return PostcardMail::canAttach();
}

QString PostcardModel::styleTitle(const QString &style) const
{
    return domain::postcardStyleTitle(domain::postcardStyleFromName(style));
}

void PostcardModel::schedulePreview()
{
    m_previewTimer.start();
}

void PostcardModel::renderPreview()
{
    const quint64 generation = ++m_generation;
    const auto layout = domain::PostcardLayout::forPhoto(m_photoAspect);
    auto future = QtConcurrent::run([photo = m_photo, content = m_content, layout] {
        return std::make_pair(PostcardRenderer::front(photo, content, layout), PostcardRenderer::back(photo, content, layout));
    });
    future.then(this, [this, generation](const std::pair<QImage, QImage> &sides) {
        if (generation != m_generation)
            return;
        m_frontSource = CollageImageStore::put(sides.first, u"postcard-front"_s, m_frontSource);
        m_backSource = CollageImageStore::put(sides.second, u"postcard-back"_s, m_backSource);
        Q_EMIT previewChanged();
    });
}

QStringList PostcardModel::writeSides(const QString &folder) const
{
    const auto layout = domain::PostcardLayout::forPhoto(m_photoAspect);
    QDir().mkpath(folder);
    const QString front = QDir(folder).filePath(domain::PostcardFiles::frontFileName());
    const QString back = QDir(folder).filePath(domain::PostcardFiles::backFileName());
    if (!PostcardRenderer::front(m_photo, m_content, layout).save(front, "JPG", 92) ||
        !PostcardRenderer::back(m_photo, m_content, layout).save(back, "JPG", 92))
        return {};
    return {front, back};
}

bool PostcardModel::renderToFiles(const QString &basePath)
{
    const auto layout = domain::PostcardLayout::forPhoto(m_photoAspect);
    return PostcardRenderer::front(m_photo, m_content, layout).save(basePath + u"-front.jpg"_s) &&
           PostcardRenderer::back(m_photo, m_content, layout).save(basePath + u"-back.jpg"_s);
}

void PostcardModel::send()
{
    if (!m_session || m_busy || m_photo.isNull())
        return;
    m_busy = true;
    Q_EMIT stateChanged();
    const auto connection = m_session->connection();
    const bool publicLinks = m_session->features().has(ServerFeature::PublicLinks);
    const auto layout = domain::PostcardLayout::forPhoto(m_photoAspect);
    QtConcurrent::run([connection, publicLinks, layout, photo = m_photo, content = m_content]() {
        QTemporaryDir dir;
        const QString front = dir.filePath(u"front.jpg"_s);
        const QString back = dir.filePath(u"back.jpg"_s);
        if (!PostcardRenderer::front(photo, content, layout).save(front, "JPG", 92) ||
            !PostcardRenderer::back(photo, content, layout).save(back, "JPG", 92))
            return SendResult{{}, {}, QCoreApplication::translate("PostcardModel", "The postcard couldn't be drawn.")};
        return sendCard(connection, {front, back}, content.date, content.place, content.recipient,
                        domain::PostcardContent::printedMessage(content.message), publicLinks);
    }).then(this, [this](const SendResult &result) {
        m_busy = false;
        if (!result.error.isEmpty() && result.folder.isEmpty()) {
            Q_EMIT stateChanged();
            Q_EMIT failed(result.error);
            return;
        }
        m_sent = true;
        m_folder = result.folder;
        m_link = result.link;
        Q_EMIT stateChanged();
        if (m_link.isEmpty())
            Q_EMIT info(tr("The postcard is in “%1”. The server allows no public links, so share the pictures.").arg(m_folder));
        if (m_session)
            m_session->syncNow();
    });
}

QString PostcardModel::subject() const
{
    return tr("A postcard for you");
}

QString PostcardModel::mailBody() const
{
    QString body = domain::PostcardContent::printedMessage(m_content.message);
    if (!m_link.isEmpty())
        body += (body.isEmpty() ? QString() : u"\n\n"_s) + m_link;
    return body;
}

void PostcardModel::email()
{
    if (m_photo.isNull())
        return;
    // The pictures go next to each other in the app's cache (attached by the portal, shown in the file manager
    // elsewhere).
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + u"/postcards/"_s +
                           domain::PostcardFiles::folderName(m_content.date, m_content.place);
    const QStringList sides = writeSides(folder);
    auto withoutAttachments = [this, folder] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
        Q_EMIT info(m_link.isEmpty() ? tr("Your mail app can't take pictures from here: attach the two pictures from the folder "
                                          "that just opened.")
                                     : tr("The mail has the postcard's link. To send the pictures too, attach them from the "
                                          "folder that just opened."));
    };
    // linux-pass: the portal found no mail app: the mail link (without pictures) as on the other systems.
    auto portalFailed = [this, withoutAttachments] {
        if (QDesktopServices::openUrl(QUrl(PostcardMail::mailtoUrl(subject(), mailBody()))))
            withoutAttachments();
        else
            Q_EMIT failed(tr("No mail app could be opened."));
    };
    const auto result = PostcardMail::compose(subject(), mailBody(), sides, this, portalFailed);
    if (result == PostcardMail::Result::Failed)
        Q_EMIT failed(tr("No mail app could be opened."));
    else if (result == PostcardMail::Result::OpenedWithoutAttachments)
        withoutAttachments();
}

void PostcardModel::saveTo(const QUrl &folderUrl)
{
    const QString folder = (folderUrl.isLocalFile() ? folderUrl.toLocalFile() : folderUrl.toString()) + u'/' +
                           domain::PostcardFiles::folderName(m_content.date, m_content.place);
    if (writeSides(folder).isEmpty())
        Q_EMIT failed(tr("The postcard couldn't be saved."));
    else
        Q_EMIT savedTo(folder);
}

} // namespace ncp::ui
