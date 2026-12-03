// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-verify: policies from the Windows registry (SPEC §5.1.9): `Software\Policies\Nextcloud GmbH\Nextcloud Photos`
// in HKEY_CURRENT_USER and HKEY_LOCAL_MACHINE as Group Policy and Intune write them (REG_SZ and REG_DWORD), the
// machine's values over the user's, names in any case, NCP_POLICY_FILE over both. HKLM needs administrator rights (CI
// runners have them; elsewhere that part is skipped). A computer that already has such policies is left alone.

#include "core/Policy.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

using ncp::core::Policy;
using namespace Qt::StringLiterals;

namespace {

#ifdef Q_OS_WIN
constexpr const wchar_t *policyKey = L"Software\\Policies\\Nextcloud GmbH\\Nextcloud Photos";

bool keyExists(HKEY root)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, policyKey, 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    RegCloseKey(key);
    return true;
}

bool setString(HKEY root, const wchar_t *name, const QString &value)
{
    const std::wstring text = value.toStdWString();
    return RegSetKeyValueW(root, policyKey, name, REG_SZ, text.c_str(), DWORD((text.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool setDword(HKEY root, const wchar_t *name, DWORD value)
{
    return RegSetKeyValueW(root, policyKey, name, REG_DWORD, &value, sizeof(value)) == ERROR_SUCCESS;
}

void removeKey(HKEY root)
{
    RegDeleteTreeW(root, policyKey);
    // The empty parent ("Nextcloud GmbH") too, as Group Policy leaves nothing behind either.
    RegDeleteKeyW(root, L"Software\\Policies\\Nextcloud GmbH");
}
#endif

} // namespace

class TestWinPolicy : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void noPolicy();
    void userPolicy();
    void machineOverridesUser();
    void policyFileWins();
    void cleanupTestCase();

private:
    bool m_ownHkcu = false;
    bool m_ownHklm = false;
};

void TestWinPolicy::initTestCase()
{
#ifndef Q_OS_WIN
    QSKIP("Windows only (registry policies); policy.json is covered by test_diagnostics.");
#else
    qunsetenv("NCP_POLICY_FILE");
    if (keyExists(HKEY_CURRENT_USER) || keyExists(HKEY_LOCAL_MACHINE))
        QSKIP("This computer has Nextcloud Photos policies already; they are not touched.");
    m_ownHkcu = true;
    // Only an administrator may write HKLM (CI runners are).
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, policyKey, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        RegCloseKey(key);
        m_ownHklm = true;
        removeKey(HKEY_LOCAL_MACHINE);
    }
#endif
}

void TestWinPolicy::noPolicy()
{
#ifdef Q_OS_WIN
    const Policy policy = Policy::load();
    QVERIFY(policy.isEmpty());
    QCOMPARE(policy.toMap().value(u"managed"_s).toBool(), false);
#endif
}

void TestWinPolicy::userPolicy()
{
#ifdef Q_OS_WIN
    QVERIFY(setString(HKEY_CURRENT_USER, L"serverUrl", u"https://cloud.example.com/"_s));
    QVERIFY(setString(HKEY_CURRENT_USER, L"username", u" alice "_s));
    QVERIFY(setDword(HKEY_CURRENT_USER, L"disable_multiaccount", 1));
    QVERIFY(setDword(HKEY_CURRENT_USER, L"disable_log", 0));
    QVERIFY(setString(HKEY_CURRENT_USER, L"enforce_passcode_lock", u"true"_s));
    // Names as an administrator may type them.
    QVERIFY(setDword(HKEY_CURRENT_USER, L"Disable_Backup", 1));
    QVERIFY(setString(HKEY_CURRENT_USER, L"MAP_TILE_URL", u"https://tiles.example.com/{z}/{x}/{y}.png"_s));
    QVERIFY(setString(HKEY_CURRENT_USER, L"update_url", u"https://updates.example.com/photos.json"_s));
    QVERIFY(setString(HKEY_CURRENT_USER, L"disable_update_check", u"0"_s));
    const Policy policy = Policy::load();
    QCOMPARE(policy.serverUrl, u"https://cloud.example.com/"_s);
    QCOMPARE(policy.username, u"alice"_s);
    QVERIFY(policy.disableMultiaccount);
    QVERIFY(!policy.disableLog);
    QVERIFY(policy.enforcePasscodeLock);
    QVERIFY(policy.disableBackup);
    QCOMPARE(policy.mapTileUrl, u"https://tiles.example.com/{z}/{x}/{y}.png"_s);
    QCOMPARE(policy.updateUrl, u"https://updates.example.com/photos.json"_s);
    QVERIFY(!policy.disableUpdateCheck);
    QVERIFY(policy.allowsServer(QUrl(u"https://cloud.example.com"_s)));
    QVERIFY(policy.allowsServer(QUrl(u"https://CLOUD.example.com/index.php"_s)));
    QVERIFY(!policy.allowsServer(QUrl(u"https://other.example.com"_s)));
    QCOMPARE(policy.toMap().value(u"managed"_s).toBool(), true);
#endif
}

void TestWinPolicy::machineOverridesUser()
{
#ifdef Q_OS_WIN
    if (!m_ownHklm)
        QSKIP("HKEY_LOCAL_MACHINE needs administrator rights.");
    QVERIFY(setString(HKEY_LOCAL_MACHINE, L"serverUrl", u"https://corp.example.org/nextcloud"_s));
    QVERIFY(setDword(HKEY_LOCAL_MACHINE, L"disable_log", 1));
    QVERIFY(setDword(HKEY_LOCAL_MACHINE, L"DISABLE_UPDATE_CHECK", 1));
    const Policy policy = Policy::load();
    QCOMPARE(policy.serverUrl, u"https://corp.example.org/nextcloud"_s); // the machine's
    QCOMPARE(policy.username, u"alice"_s);                              // the user's, the machine sets none
    QVERIFY(policy.disableLog);
    QVERIFY(policy.disableUpdateCheck);
    QVERIFY(policy.disableBackup);
    QVERIFY(policy.allowsServer(QUrl(u"https://corp.example.org/nextcloud/"_s)));
    QVERIFY(!policy.allowsServer(QUrl(u"https://cloud.example.com"_s)));
#endif
}

void TestWinPolicy::policyFileWins()
{
#ifdef Q_OS_WIN
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile file(dir.filePath(u"policy.json"_s));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("{\"serverUrl\": \"https://test.example.net\", \"disable_backup\": false}");
    file.close();
    qputenv("NCP_POLICY_FILE", file.fileName().toLocal8Bit());
    const Policy policy = Policy::load();
    qunsetenv("NCP_POLICY_FILE");
    QCOMPARE(policy.serverUrl, u"https://test.example.net"_s);
    QVERIFY(!policy.disableBackup);
    QVERIFY(policy.username.isEmpty());
#endif
}

void TestWinPolicy::cleanupTestCase()
{
#ifdef Q_OS_WIN
    if (m_ownHkcu)
        removeKey(HKEY_CURRENT_USER);
    if (m_ownHklm)
        removeKey(HKEY_LOCAL_MACHINE);
    if (m_ownHkcu)
        QVERIFY(Policy::load().isEmpty());
#endif
}

QTEST_MAIN(TestWinPolicy)
#include "test_win_policy.moc"
