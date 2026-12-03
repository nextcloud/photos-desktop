# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# The local check of SPEC §11.1 on Windows: the same steps as scripts/check.sh (format of the changed lines, clang-tidy
# on changed files, a build with warnings as errors, the unit tests, REUSE, the translation files). Run it from a
# Developer PowerShell for VS 2022 (MSVC on PATH), with Qt in CMAKE_PREFIX_PATH and VCPKG_ROOT set (vcpkg install
# "sqlite3[fts5]:x64-windows", optionally libheif, libraw, exiv2, minizip). Exits non-zero when a step fails.
#
#   scripts\check.ps1 [-Preset dev-debug] [-Jobs N] [-Base REF] [-SkipFormat] [-SkipTidy] [-SkipTests] [-SkipReuse]

[CmdletBinding()]
param(
    [string]$Preset = "dev-debug",
    [int]$Jobs = [Environment]::ProcessorCount,
    [string]$Base = "",
    [switch]$SkipFormat,
    [switch]$SkipTidy,
    [switch]$SkipTests,
    [switch]$SkipReuse
)

$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$buildDir = "build/$Preset"
$failed = New-Object System.Collections.Generic.List[string]

function Step($text) { Write-Host ""; Write-Host "==> $text" }
function Fail($what) { Write-Host "FAILED: $what" -ForegroundColor Red; $failed.Add($what) }
function Have($command) { [bool](Get-Command $command -ErrorAction SilentlyContinue) }

if (-not $Base) {
    foreach ($candidate in "origin/main", "main") {
        git rev-parse --verify -q $candidate *> $null
        if ($LASTEXITCODE -eq 0) { $Base = (git merge-base HEAD $candidate); break }
    }
    if (-not $Base) { $Base = "HEAD" }
}

$changed = @(
    git diff --name-only --diff-filter=ACMR $Base -- "*.cpp" "*.h"
    git diff --name-only --diff-filter=ACMR HEAD -- "*.cpp" "*.h"
    git ls-files --others --exclude-standard -- "*.cpp" "*.h"
) | Sort-Object -Unique | Where-Object { $_ -and (Test-Path $_) }

# 1. Format: the changed lines (most of the code predates the checked-in .clang-format)
if ($SkipFormat) { Step "clang-format: skipped" }
elseif (-not (Have clang-format) -or -not (Have git-clang-format)) { Step "clang-format: clang-format or git-clang-format not installed, skipped" }
elseif (-not $changed) { Step "clang-format: no changed C++ files" }
else {
    Step "clang-format on the changed lines of $($changed.Count) file(s)"
    $diff = (git clang-format --diff --extensions cpp,h $Base 2>&1) -join "`n"
    Write-Host $diff
    if ($diff.StartsWith("diff")) { Fail "clang-format (fix with: git clang-format $Base)" }
}

# 2. Configure and build with warnings as errors
if ($env:VCPKG_ROOT -and -not $env:CMAKE_TOOLCHAIN_FILE) {
    $toolchain = "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
} else { $toolchain = $null }
Step "configure ($Preset)"
cmake --preset $Preset -DNCP_WARNINGS_AS_ERRORS=ON $toolchain
if ($LASTEXITCODE -ne 0) { Fail "configure"; Write-Host "`ncheck.ps1: FAILED ($($failed -join ', '))"; exit 1 }
Step "build ($Jobs jobs)"
cmake --build $buildDir --parallel $Jobs
$buildFailed = $LASTEXITCODE -ne 0
if ($buildFailed) { Fail "build" }

# 3. Lint
$tidyFiles = @($changed | Where-Object { $_ -like "*.cpp" })
if ($SkipTidy) { Step "clang-tidy: skipped" }
elseif (-not (Have clang-tidy)) { Step "clang-tidy: not installed, skipped" }
elseif (-not $tidyFiles) { Step "clang-tidy: no changed .cpp files" }
else {
    Step "clang-tidy on $($tidyFiles.Count) changed file(s)"
    # Findings are warnings (.clang-tidy has no WarningsAsErrors); a non-zero exit means clang-tidy itself failed.
    clang-tidy -p $buildDir --quiet @tidyFiles
    if ($LASTEXITCODE -ne 0) { Fail "clang-tidy" }
}

# 4. Unit tests
if ($SkipTests) { Step "unit tests: skipped" }
elseif ($buildFailed) { Step "unit tests: skipped (the build failed)" }
else {
    Step "unit tests"
    # Qt's DLLs for the test programs (windeployqt is not run for tests).
    $qtBin = Split-Path -Parent ((Get-Command qmake -ErrorAction SilentlyContinue).Source)
    if ($qtBin) { $env:PATH = "$qtBin;$env:PATH" }
    if ($env:VCPKG_ROOT) { $env:PATH = "$env:VCPKG_ROOT/installed/x64-windows/bin;$env:PATH" }
    ctest --test-dir $buildDir --output-on-failure --parallel $Jobs
    if ($LASTEXITCODE -ne 0) { Fail "unit tests" }
}

# 5. REUSE
if ($SkipReuse) { Step "REUSE: skipped" }
elseif (-not (Have reuse)) { Step "REUSE: 'reuse' not installed (pipx install reuse), skipped" }
else {
    Step "REUSE lint"
    reuse lint
    if ($LASTEXITCODE -ne 0) { Fail "REUSE" }
}

# 6. Translations: every .ts file must be well-formed XML
Step "translation files"
foreach ($ts in Get-ChildItem i18n -Filter *.ts -ErrorAction SilentlyContinue) {
    try { [xml](Get-Content -Raw $ts.FullName) | Out-Null }
    catch { Fail "translation file $($ts.Name)" }
}

if ($failed.Count -gt 0) { Write-Host "`ncheck.ps1: FAILED ($($failed -join ', '))"; exit 1 }
Write-Host "`ncheck.ps1: all checks passed ($Preset)"
