// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The whole app as a user starts it (SPEC §11.1): the built binary runs offscreen as a child process with a profile
// in a temporary folder, signed in to the in-process server of this test (MockNextcloud.h, PHOTOS_DEBUG_LOGIN), and is
// driven through its public entry point, the automation interface (`--automation "<command>"` from a second launch,
// as docs/TESTING.md describes). The test opens every route of the route table (MainView.qml's `routes`), runs the
// built-in accessibility audit on the core pages, closes the window and reads what the app wrote to stderr:
//  - every route must exist ("navigated");
//  - no QML error or warning of the kinds that mean broken code (ReferenceError, TypeError, "Unable to assign",
//    "is not defined", binding loops, a type that is not there);
//  - the audit must find nothing on the core pages;
//  - the app must be gone soon after its window was closed (no request keeps it from quitting).
// Then the app is started again in the other looks (NCP_LOOK: the GNOME look, the KDE look right-to-left, the Windows
// look), and the core pages are audited there too: colours, styles and layouts differ per look, and a finding that
// only one look has is a finding (the first pass runs in the look the platform gives). The offscreen platform reports
// no colour scheme, so these passes are the light scheme; the Windows look's style (FluentWinUI3) draws for the dark
// scheme then while the app's own colours are light, so its pass is skipped where the platform reports none.
// Nothing here reaches into the app (no engine, no singleton names), so it does not care how Main.qml gets its
// objects. Slow by nature (a process per command): it never runs next to other tests.

#include "MockNextcloud.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;
using ncp::test::MockNextcloud;

namespace {

/// Generous: the machine may be building or running other tests.
constexpr int startTimeout = 180'000;
constexpr int commandTimeout = 60'000;
constexpr int quitTimeout = 60'000;

/// Arguments for the routes that take one (the first argument of the route, as `navigate <route> <text>` fills it).
const QHash<QString, QString> routeArguments{
    {u"album"_s, u"own:Trip"_s}, {u"place"_s, u"Lisbon"_s},    {u"search"_s, u"lisbon"_s}, {u"memory"_s, u"none"_s},
    {u"smartAlbum"_s, u"1"_s},   {u"yearReview"_s, u"2024"_s}, {u"person"_s, u"Nobody"_s}, {u"tag"_s, u"Holiday"_s},
    {u"folder"_s, u"/Photos"_s}, {u"similar"_s, u"1"_s},       {u"library"_s, QString()},
};

/// The pages every user sees: the audit must be clean there.
const QStringList corePages{u"library"_s, u"favorites"_s, u"albums"_s, u"album"_s, u"memories"_s,
                            u"people"_s,  u"search"_s,    u"backup"_s, u"trash"_s};

/// What in the app's output means broken QML.
const QStringList brokenQml{
    u"ReferenceError"_s,        u"TypeError"_s,          u"Unable to assign"_s, u"is not defined"_s,
    u"Binding loop detected"_s, u"is not a type"_s,      u"is not installed"_s, u"Cannot assign"_s,
    u"Cannot read property"_s,  u"Cannot call method"_s, u"SyntaxError"_s};

} // namespace

class TestAppRoutes : public QObject
{
    Q_OBJECT

    QTemporaryDir m_home;
    MockNextcloud m_server;
    QProcess m_app;
    QByteArray m_stderr;
    QString m_profile;
    /// The look of the app that runs now (empty: the platform's own).
    QString m_look;

    QProcessEnvironment environment() const
    {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(u"NCP_PROFILE"_s, m_profile);
        env.insert(u"NCP_AUTOMATION"_s, u"1"_s);
        env.insert(u"NCP_DEV_SECRETS"_s, u"1"_s);
        env.insert(u"QT_QPA_PLATFORM"_s, u"offscreen"_s);
        // Windows: a GUI program's messages (QML errors among them) go to the debugger unless forced to stderr.
        env.insert(u"QT_FORCE_STDERR_LOGGING"_s, u"1"_s);
        // The profile's data, cache and settings below the temporary folder (Linux: XDG; macOS: the user's home as
        // Foundation sees it). Windows has no such switch: there the profile's folders are removed at the end.
        env.insert(u"XDG_DATA_HOME"_s, m_home.filePath(u"data"_s));
        env.insert(u"XDG_CACHE_HOME"_s, m_home.filePath(u"cache"_s));
        env.insert(u"XDG_CONFIG_HOME"_s, m_home.filePath(u"config"_s));
#ifdef Q_OS_MACOS
        env.insert(u"CFFIXED_USER_HOME"_s, m_home.path());
#endif
        env.remove(u"QT_LOGGING_RULES"_s);
        env.remove(u"NCP_LOOK"_s);
        env.remove(u"NCP_COLOR_SCHEME"_s);
        if (!m_look.isEmpty())
            env.insert(u"NCP_LOOK"_s, m_look);
        return env;
    }

    /// Starts the app in a look, signed in to this test's server; false (with the reason) when it did not come up.
    bool startApp(const QString &look, const QStringList &arguments, QString *problem)
    {
        m_look = look;
        m_app.setProcessEnvironment([this] {
            auto env = environment();
            env.insert(u"PHOTOS_DEBUG_LOGIN"_s,
                       u"nc://login/server:%1&user:alice&password:secret"_s.arg(m_server.url().toString()));
            return env;
        }());
        m_app.start(QStringLiteral(NCP_APP_PATH), arguments);
        if (!QTest::qWaitFor([this] { return m_app.state() == QProcess::Running; }, startTimeout)) {
            *problem = m_app.errorString();
            return false;
        }
        // Up when it answers a command and has its session (the debug login asked this server for the profile).
        QString state;
        const bool up = QTest::qWaitFor(
            [&] {
                if (m_app.state() != QProcess::Running)
                    return true;
                state = automation(u"state"_s);
                return state.startsWith(u"ok "_s) &&
                       QJsonDocument::fromJson(state.mid(3).toUtf8()).object().value(u"session"_s).toBool();
            },
            startTimeout);
        if (m_app.state() != QProcess::Running || !up) {
            qWarning().noquote() << "the app's output:\n" << QString::fromUtf8(m_stderr).right(4000);
            *problem = u"the app did not come up signed in: "_s + state;
            if (m_app.state() == QProcess::NotRunning)
                *problem += u" (it ended: %1, exit code %2 = 0x%3)"_s
                                .arg(m_app.exitStatus() == QProcess::CrashExit ? u"crashed"_s : u"normally"_s)
                                .arg(m_app.exitCode())
                                .arg(static_cast<quint32>(m_app.exitCode()), 8, 16, QChar(u'0'));
            return false;
        }
        return true;
    }

    /// Closes the window and waits for the app to end; what went wrong, or nothing.
    QString closeApp()
    {
        if (automation(u"close-window"_s) != u"ok closing")
            return u"close-window was not answered"_s;
        if (!QTest::qWaitFor([this] { return m_app.state() == QProcess::NotRunning; }, quitTimeout)) {
            qWarning().noquote() << "the app's output:\n" << QString::fromUtf8(m_stderr).right(3000);
            return u"the app was still running a minute after its window was closed"_s;
        }
        if (m_app.exitStatus() != QProcess::NormalExit || m_app.exitCode() != 0)
            return u"the app ended with code %1"_s.arg(m_app.exitCode());
        return {};
    }

    /// Opens `route` and runs the accessibility audit on it; the findings as lines, nothing when it is clean.
    QStringList auditRoute(const QString &route, const QString &label)
    {
        QStringList problems;
        const QString details = m_home.filePath(u"audit-%1-%2.json"_s.arg(label, route));
        const QString audit = automation(u"a11y-audit "_s + details);
        const auto summary = QJsonDocument::fromJson(audit.mid(3).toUtf8()).object();
        if (!audit.startsWith(u"ok "_s) || summary.isEmpty())
            return {u"%1: audit of %2: %3"_s.arg(label, route, audit)};
        bool clean = true;
        for (const auto &kind : {u"unnamed"_s, u"role"_s, u"keyboard"_s, u"contrast"_s}) {
            if (summary.value(kind).toInt() != 0) {
                problems.append(u"%1: audit of %2: %3 %4 finding(s)"_s.arg(label, route)
                                    .arg(summary.value(kind).toInt())
                                    .arg(kind));
                clean = false;
            }
        }
        // What was found and where (the audit's own report).
        if (QFile report(details); !clean && report.open(QIODevice::ReadOnly)) {
            const auto findings = QJsonDocument::fromJson(report.readAll()).object().value(u"findings"_s).toArray();
            for (const auto &finding : findings)
                problems.append(u"    "_s +
                                QString::fromUtf8(QJsonDocument(finding.toObject()).toJson(QJsonDocument::Compact)));
        }
        if (summary.value(u"interfaces"_s).toInt() < 10)
            problems.append(u"%1: audit of %2 saw no interface: %3"_s.arg(label, route, audit));
        return problems;
    }

    QString navigateCommand(const QString &route) const
    {
        const QString argument = routeArguments.value(route);
        return argument.isEmpty() ? u"navigate "_s + route : u"navigate %1 %2"_s.arg(route, argument);
    }

    /// One automation command from a second launch; the answer without its line end, or "timeout"/"failed".
    QString automation(const QString &command)
    {
        QProcess launch;
        launch.setProcessEnvironment(environment());
        launch.start(QStringLiteral(NCP_APP_PATH), {u"--automation"_s, command});
        // The server of this test answers the app from this thread's event loop: wait by spinning it.
        if (!QTest::qWaitFor([&] { return launch.state() == QProcess::NotRunning; }, commandTimeout)) {
            launch.kill();
            launch.waitForFinished(5000);
            return u"timeout"_s;
        }
        return QString::fromUtf8(launch.readAllStandardOutput()).trimmed();
    }

    /// The route names of MainView.qml's `routes` table, read from the source (a property of an object literal:
    /// eight spaces, a name, a colon, a brace).
    static QStringList routesInSource()
    {
        QFile file(QStringLiteral(NCP_SOURCE_DIR) + u"/src/ui/qml/MainView.qml"_s);
        if (!file.open(QIODevice::ReadOnly))
            return {};
        const QString text = QString::fromUtf8(file.readAll());
        const qsizetype start = text.indexOf(u"readonly property var routes: ({"_s);
        const qsizetype end = start < 0 ? -1 : text.indexOf(u"\n    })"_s, start);
        if (end < 0)
            return {};
        QStringList names;
        static const QRegularExpression entry(u"^ {8}([A-Za-z][A-Za-z0-9]*): \\{"_s,
                                              QRegularExpression::MultilineOption);
        auto it = entry.globalMatch(text.mid(start, end - start));
        while (it.hasNext())
            names.append(it.next().captured(1));
        return names;
    }

    QStringList brokenLines() const
    {
        QStringList found;
        for (const auto &line : QString::fromUtf8(m_stderr).split(u'\n')) {
            for (const auto &pattern : brokenQml) {
                if (line.contains(pattern)) {
                    found.append(line.trimmed());
                    break;
                }
            }
        }
        found.removeDuplicates();
        return found;
    }

private Q_SLOTS:
    void initTestCase()
    {
        if (!QFile::exists(QStringLiteral(NCP_APP_PATH)))
            QSKIP("the app was not built");
        QVERIFY(m_home.isValid());
        m_profile = u"uitest-%1"_s.arg(QCoreApplication::applicationPid());
        // A small library: photos over a few years, a favourite, an album, a tag.
        m_server.enableLogin();
        m_server.addFolder(u"/Photos"_s);
        const double day = 86'400;
        const double base = 1'700'000'000;
        for (int i = 0; i < 24; ++i)
            m_server.addFile(u"/Photos/photo-%1.jpg"_s.arg(i), 100 + i, base - i * 40 * day);
        m_server.files[u"/Photos/photo-0.jpg"_s].favorite = true;
        m_server.albums.insert(u"Trip"_s, {});
        m_server.tags.append({7, u"Holiday"_s, {100, 101}});

        connect(&m_app, &QProcess::readyReadStandardError, this, [this] { m_stderr += m_app.readAllStandardError(); });
        QString problem;
        if (!startApp({}, {}, &problem))
            QFAIL(qPrintable(problem));
        // The first sync brought the photos.
        QVERIFY(QTest::qWaitFor([this] { return m_server.count("SEARCH") > 0; }, startTimeout));
    }

    void everyRouteOpensWithoutQmlErrors()
    {
        if (m_app.state() != QProcess::Running)
            QSKIP("the app is not running");
        const QStringList routes = routesInSource();
        // The table is where this test expects it and is not suddenly short.
        QVERIFY2(routes.size() >= 30, qPrintable(u"routes found in MainView.qml: %1"_s.arg(routes.join(u' '))));
        QVERIFY(routes.contains(u"library"_s) && routes.contains(u"album"_s) && routes.contains(u"backup"_s));
        QCOMPARE(automation(u"navigate no-such-page"_s), u"ok no such page"_s);

        // The accessibility audit, unless the app runs in the Windows look on a platform that reports no colour scheme
        // (offscreen on Windows CI): FluentWinUI3 then draws for the dark scheme on the app's light colours, which no
        // Windows user sees (corePagesAreCleanInEveryLook skips that look for the same reason). Routes and QML errors
        // are checked all the same.
        const auto appLook = QJsonDocument::fromJson(automation(u"look"_s).mid(3).toUtf8()).object();
        const bool audit = !(appLook.value(u"desktop"_s).toString() == u"windows" &&
                             appLook.value(u"colorScheme"_s).toString() == u"unknown");
        if (!audit)
            qInfo("no accessibility audit in the default look: the Windows look without a colour scheme");

        QStringList problems;
        for (const auto &route : routes) {
            const QString answer = automation(navigateCommand(route));
            if (answer != u"ok navigated")
                problems.append(u"navigate %1: %2"_s.arg(route, answer));
            // The page is created, its models load, its transition ends.
            QTest::qWait(700);
            if (m_app.state() != QProcess::Running) {
                problems.append(u"the app ended at route "_s + route);
                break;
            }
            if (audit && corePages.contains(route))
                problems += auditRoute(route, u"default look"_s);
        }
        // Settings and back to the start, as the self-test does.
        QCOMPARE(automation(u"settings about"_s), u"ok opened"_s);
        QTest::qWait(700);
        QCOMPARE(automation(u"navigate library"_s), u"ok navigated"_s);
        QTest::qWait(300);
        // The warnings of the app do reach this test: the one about the page that does not exist is there.
        QVERIFY2(QTest::qWaitFor([this] { return m_stderr.contains("no-such-page"); }, commandTimeout),
                 "the app's warning about the unknown page did not arrive: its output is not read");
        problems += brokenLines();
        QVERIFY2(problems.isEmpty(), qPrintable(u"\n"_s + problems.join(u'\n')));
    }

    // A command that cannot do what it is asked answers with an error, not with a TypeError in the log: a utility
    // row is not shown while More is closed (as it is in a new profile).
    void sidebarDragOfAHiddenRowAnswersAnError()
    {
        if (m_app.state() != QProcess::Running)
            QSKIP("the app is not running");
        const QString answer = automation(u"sidebar-drag trash -1"_s);
        QVERIFY2(answer.startsWith(u"ok error:"_s), qPrintable(answer));
        QCOMPARE(automation(u"sidebar-drag no-such-row -1"_s), u"ok no such row"_s);
        QTest::qWait(300);
        const QStringList broken = brokenLines();
        QVERIFY2(broken.isEmpty(), qPrintable(u"\n"_s + broken.join(u'\n')));
    }

    void closingTheWindowQuitsPromptly()
    {
        if (m_app.state() != QProcess::Running)
            QSKIP("the app is not running");
        // Whatever keeps the app in the background after its window closed is off in a new profile.
        const QString problem = closeApp();
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        const QStringList broken = brokenLines();
        QVERIFY2(broken.isEmpty(), qPrintable(u"\n"_s + broken.join(u'\n')));
    }

    void corePagesAreCleanInEveryLook_data()
    {
        QTest::addColumn<QString>("look");
        QTest::addColumn<bool>("rightToLeft");
        QTest::newRow("GNOME") << u"gnome"_s << false;
        QTest::newRow("KDE, right-to-left") << u"kde"_s << true;
        QTest::newRow("Windows") << u"windows"_s << false;
    }

    // Runs after the first app has quit (the functions run in the order they are written): one app at a time.
    void corePagesAreCleanInEveryLook()
    {
        QFETCH(QString, look);
        QFETCH(bool, rightToLeft);
        if (!QFile::exists(QStringLiteral(NCP_APP_PATH)))
            QSKIP("the app was not built");
        if (m_app.state() != QProcess::NotRunning)
            QSKIP("the app of the pass before is still running");
        m_stderr.clear();
        QString problem;
        // "-reverse" is Qt's own switch for a right-to-left application.
        if (!startApp(look, rightToLeft ? QStringList{u"-reverse"_s} : QStringList{}, &problem)) {
#ifndef Q_OS_WIN
            // Linux distributions ship Qt without the Windows style: the app cannot start in that look there.
            if (look == u"windows") {
                if (m_app.state() != QProcess::NotRunning) {
                    m_app.kill();
                    m_app.waitForFinished(5000);
                }
                QSKIP("the app does not start in the Windows look here (no FluentWinUI3 style installed?)");
            }
#endif
            QFAIL(qPrintable(problem));
        }
        const QString label = look + u" look"_s;
        const auto appLook = QJsonDocument::fromJson(automation(u"look"_s).mid(3).toUtf8()).object();
        QCOMPARE(appLook.value(u"desktop"_s).toString(), look);
        if (look == u"windows" && appLook.value(u"colorScheme"_s).toString() == u"unknown") {
            const QString closing = closeApp();
            QVERIFY2(closing.isEmpty(), qPrintable(closing));
            QSKIP("this platform reports no colour scheme: FluentWinUI3 then draws for the dark scheme on the app's "
                  "light colours, which is not what a Windows user gets");
        }
        QStringList problems;
        for (const auto &route : corePages) {
            const QString answer = automation(navigateCommand(route));
            if (answer != u"ok navigated")
                problems.append(u"%1: navigate %2: %3"_s.arg(label, route, answer));
            QTest::qWait(700);
            if (m_app.state() != QProcess::Running) {
                problems.append(u"%1: the app ended at route %2"_s.arg(label, route));
                break;
            }
            problems += auditRoute(route, label);
        }
        if (m_app.state() == QProcess::Running) {
            // Where the sidebar is: at the start of the window's row, which is the right in a right-to-left layout.
            const QString answer = automation(u"layout"_s);
            const auto layout = QJsonDocument::fromJson(answer.mid(3).toUtf8()).object();
            const int sidebarX = layout.value(u"sidebar"_s).toArray().at(0).toInt(-1);
            const int pageX = layout.value(u"page"_s).toArray().at(0).toInt(-1);
            if (layout.value(u"rightToLeft"_s).toBool() != rightToLeft || sidebarX < 0 || pageX < 0)
                problems.append(u"%1: layout: %2"_s.arg(label, answer));
            else if (rightToLeft ? sidebarX <= pageX : sidebarX >= pageX)
                problems.append(u"%1: the sidebar is on the wrong side: %2"_s.arg(label, answer));
            const QString closing = closeApp();
            if (!closing.isEmpty())
                problems.append(u"%1: %2"_s.arg(label, closing));
        }
        problems += brokenLines();
        QVERIFY2(problems.isEmpty(), qPrintable(u"\n"_s + problems.join(u'\n')));
    }

    void cleanupTestCase()
    {
        if (m_app.state() != QProcess::NotRunning) {
            m_app.kill();
            m_app.waitForFinished(10'000);
        }
        // For a look at what the app said (NCP_UI_TEST_OUTPUT=<file>).
        if (const QString path = qEnvironmentVariable("NCP_UI_TEST_OUTPUT"); !path.isEmpty()) {
            QFile file(path);
            if (file.open(QIODevice::WriteOnly))
                file.write(m_stderr);
        }
#ifdef Q_OS_WIN
        // No way to move a profile on Windows: what this run's profile left in the user's folders goes.
        const QString name = u"nextcloud-photos-"_s + m_profile;
        for (const auto &variable : {"APPDATA", "LOCALAPPDATA"}) {
            const QString root = qEnvironmentVariable(variable);
            if (!root.isEmpty() && !m_profile.isEmpty())
                QDir(root + u'/' + name).removeRecursively();
        }
#endif
    }
};

QTEST_GUILESS_MAIN(TestAppRoutes)
#include "test_app_routes.moc"
