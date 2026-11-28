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

Result compose(const QString &subject, const QString &body, const QStringList &attachments)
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
        const QDBusMessage reply = interface->call(u"ComposeEmail"_s, QString(), options);
        if (reply.type() != QDBusMessage::ErrorMessage)
            return Result::Composed;
        qCWarning(lcPostcardMail) << "portal:" << reply.errorMessage();
    }
#else
    Q_UNUSED(attachments)
#endif
    return QDesktopServices::openUrl(QUrl(mailtoUrl(subject, body))) ? Result::OpenedWithoutAttachments : Result::Failed;
}

} // namespace ncp::ui::PostcardMail
