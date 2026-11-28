// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PostcardMail.h"

#include <QDesktopServices>
#include <QLoggingCategory>
#include <QUrl>
#include <QUrlQuery>

#ifdef NCP_HAVE_LINUX_DBUS
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMetaType>
#include <QDBusReply>
#include <QDBusUnixFileDescriptor>
#include <QFile>
#include <QTimer>
#include <QUuid>
#include <QVariantMap>

#include <memory>

#include <fcntl.h>
#include <unistd.h>
#endif

Q_LOGGING_CATEGORY(lcPostcardMail, "ncp.postcard.mail")

using namespace Qt::StringLiterals;

namespace ncp::ui::PostcardMail {

QString mailtoUrl(const QString &subject, const QString &body)
{
    QUrlQuery query;
    // RFC 6068: spaces as %20 (not +) and line breaks as %0D%0A.
    auto encode = [](const QString &text) {
        return QString::fromLatin1(QUrl::toPercentEncoding(QString(text).replace(u"\r\n"_s, u"\n"_s).replace(u"\n"_s, u"\r\n"_s)));
    };
    return u"mailto:?subject="_s + encode(subject) + u"&body="_s + encode(body);
}

#ifdef NCP_HAVE_LINUX_DBUS
namespace {
std::unique_ptr<QDBusInterface> portal()
{
    return std::make_unique<QDBusInterface>(u"org.freedesktop.portal.Desktop"_s, u"/org/freedesktop/portal/desktop"_s,
                                            u"org.freedesktop.portal.Email"_s, QDBusConnection::sessionBus());
}

/// linux-pass: the portal answers ComposeEmail at once and says later (the request's Response) whether a mail app
/// took the mail; without a mail app it answers 2.
class PortalResponse : public QObject
{
    Q_OBJECT
public:
    PortalResponse(QObject *context, std::function<void(uint)> done)
        : QObject(context)
        , m_done(std::move(done))
    {
        QTimer::singleShot(10 * 60'000, this, &QObject::deleteLater); // never answered: forget it
    }

public Q_SLOTS:
    void response(uint code, const QVariantMap &)
    {
        if (auto done = std::exchange(m_done, nullptr))
            done(code);
        deleteLater();
    }

private:
    std::function<void(uint)> m_done;
};

/// The request object the portal creates for `token` (watched before the call, so no answer is missed).
QString requestPath(const QString &token)
{
    QString sender = QDBusConnection::sessionBus().baseService();
    sender.remove(0, 1); // the leading ':'
    sender.replace(u'.', u'_');
    return u"/org/freedesktop/portal/desktop/request/"_s + sender + u'/' + token;
}
} // namespace
#endif

bool canAttach()
{
#ifdef NCP_HAVE_LINUX_DBUS
    return portal()->isValid();
#else
    return false;
#endif
}

Result compose(const QString &subject, const QString &body, const QStringList &attachments, QObject *context,
               std::function<void()> portalFailed)
{
#ifdef NCP_HAVE_LINUX_DBUS
    qDBusRegisterMetaType<QList<QDBusUnixFileDescriptor>>();
    const auto interface = portal();
    if (interface->isValid()) {
        QList<QDBusUnixFileDescriptor> fds;
        for (const auto &path : attachments) {
            const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
            if (fd < 0)
                continue;
            fds.append(QDBusUnixFileDescriptor(fd)); // dup()s the descriptor
            ::close(fd);
        }
        QVariantMap options{{u"subject"_s, subject}, {u"body"_s, body}};
        if (!fds.isEmpty())
            options.insert(u"attachment_fds"_s, QVariant::fromValue(fds));
        PortalResponse *watcher = nullptr;
        if (context && portalFailed) {
            const QString token = u"ncp_"_s + QUuid::createUuid().toString(QUuid::Id128).left(12);
            options.insert(u"handle_token"_s, token);
            watcher = new PortalResponse(context, [portalFailed](uint code) {
                if (code == 2) { // 1: the user cancelled
                    qCInfo(lcPostcardMail) << "the portal found no mail app";
                    portalFailed();
                }
            });
            QDBusConnection::sessionBus().connect(u"org.freedesktop.portal.Desktop"_s, requestPath(token),
                                                  u"org.freedesktop.portal.Request"_s, u"Response"_s, watcher,
                                                  SLOT(response(uint, QVariantMap)));
        }
        const QDBusMessage reply = interface->call(u"ComposeEmail"_s, QString(), options);
        if (reply.type() != QDBusMessage::ErrorMessage)
            return Result::Composed;
        delete watcher;
        qCWarning(lcPostcardMail) << "portal:" << reply.errorMessage();
    }
#else
    Q_UNUSED(attachments)
    Q_UNUSED(context)
    Q_UNUSED(portalFailed)
#endif
    return QDesktopServices::openUrl(QUrl(mailtoUrl(subject, body))) ? Result::OpenedWithoutAttachments : Result::Failed;
}

} // namespace ncp::ui::PostcardMail

#ifdef NCP_HAVE_LINUX_DBUS
#include "PostcardMail.moc"
#endif
