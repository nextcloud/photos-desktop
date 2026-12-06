// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The runner of the QML component tests (tests/qml/tst_*.qml, Qt Quick Test; SPEC §11.1). The components import
// `Nextcloud.Photos.Core` for the app's singletons, which the app registers in main.cpp: this runner registers the
// same names over objects of its own (no account, a profile in the test location), so components that stand alone
// can be instantiated. A QML warning while a test runs fails the run (see `Setup::qmlEngineAvailable`).

#include "core/AppModel.h"
#include "core/BackupModel.h"
#include "core/CaptureUploadRouter.h"
#include "core/ShellIntegration.h"
#include "core/Updates.h"
#include "core/Uploads.h"
#include "ui/PreviewProvider.h"

#include <QQmlEngine>
#include <QQmlError>
#include <QStandardPaths>
#include <QtQuickTest/quicktest.h>

using namespace Qt::StringLiterals;

class Setup : public QObject
{
    Q_OBJECT
    /// The QML warnings since the tests began (`tst_*.qml` checks that there are none).
    Q_PROPERTY(QStringList warnings READ warnings NOTIFY warningsChanged)

public:
    QStringList warnings() const { return m_warnings; }

public Q_SLOTS:
    void applicationAvailable()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"ncp-test"_s);
        QCoreApplication::setApplicationName(u"test_qml_components"_s);
    }

    void qmlEngineAvailable(QQmlEngine *engine)
    {
        m_model = std::make_unique<ncp::core::AppModel>();
        m_uploads = std::make_unique<ncp::core::Uploads>(m_model.get());
        m_router = std::make_unique<ncp::core::CaptureUploadRouter>(m_model.get(), m_uploads.get());
        m_shell = std::make_unique<ncp::core::ShellIntegration>();
        m_backup = std::make_unique<ncp::core::BackupModel>(m_model.get());
        m_updates = std::make_unique<ncp::core::Updates>();
        engine->addImageProvider(u"photos"_s, new ncp::ui::PreviewProvider(m_model.get()));
        engine->addImageProvider(u"glyph"_s, new ncp::ui::GlyphProvider);
        const char *uri = "Nextcloud.Photos.Core";
        qmlRegisterSingletonInstance(uri, 1, 0, "App", m_model.get());
        qmlRegisterUncreatableType<ncp::core::Session>(uri, 1, 0, "Session", u"Provided by App"_s);
        qmlRegisterSingletonInstance(uri, 1, 0, "Uploads", m_uploads.get());
        qmlRegisterSingletonInstance(uri, 1, 0, "UploadRouter", m_router.get());
        qmlRegisterSingletonInstance(uri, 1, 0, "ShellIntegration", m_shell.get());
        qmlRegisterSingletonInstance(uri, 1, 0, "Backup", m_backup.get());
        qmlRegisterSingletonInstance(uri, 1, 0, "Updates", m_updates.get());
        qmlRegisterSingletonInstance("Nextcloud.Photos.Tests", 1, 0, "TestSetup", this);
        connect(engine, &QQmlEngine::warnings, this, [this](const QList<QQmlError> &warnings) {
            for (const auto &warning : warnings)
                m_warnings.append(warning.toString());
            Q_EMIT warningsChanged();
        });
    }

    void cleanupTestCase()
    {
        m_updates.reset();
        m_backup.reset();
        m_shell.reset();
        m_router.reset();
        m_uploads.reset();
        m_model.reset();
    }

Q_SIGNALS:
    void warningsChanged();

private:
    QStringList m_warnings;
    std::unique_ptr<ncp::core::AppModel> m_model;
    std::unique_ptr<ncp::core::Uploads> m_uploads;
    std::unique_ptr<ncp::core::CaptureUploadRouter> m_router;
    std::unique_ptr<ncp::core::ShellIntegration> m_shell;
    std::unique_ptr<ncp::core::BackupModel> m_backup;
    std::unique_ptr<ncp::core::Updates> m_updates;
};

QUICK_TEST_MAIN_WITH_SETUP(test_qml_components, Setup)

#include "main.moc"
