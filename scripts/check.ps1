# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# The local check of SPEC §11.1 on Windows: the steps of scripts/check.sh that Windows has (format of the changed
# lines, clang-tidy on changed files, a build with warnings as errors, the unit tests, REUSE, the translation files,
# the layering of the #includes;
# the qmllint ratchet and the version check are in check.sh only). Run it from a Developer PowerShell for VS 2022
# (MSVC on PATH), with Qt in CMAKE_PREFIX_PATH and VCPKG_ROOT set: vcpkg installs what vcpkg.json names while CMake
# configures (SQLite; add -DVCPKG_MANIFEST_FEATURES=release-libs for libheif, LibRaw, Exiv2 and minizip). Exits
# non-zero when a step fails.
#
# A step whose tool is not installed (clang-format with git-clang-format, clang-tidy, reuse) is skipped, and the last
# lines say so: "passed" is only said of the steps that ran. With CI=1 in the environment a missing tool is a failure.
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
$passed = New-Object System.Collections.Generic.List[string]
$skipped = New-Object System.Collections.Generic.List[string]
$ci = $env:CI -and $env:CI -ne "false" -and $env:CI -ne "0"

function Step($text) { Write-Host ""; Write-Host "==> $text" }
function Fail($what) { Write-Host "FAILED: $what" -ForegroundColor Red; $failed.Add($what) }
function Pass($what) { $passed.Add($what) }
function Skip($what, $why) { Write-Host ""; Write-Host "==> ${what}: skipped ($why)"; $skipped.Add("$what ($why)") }
# A tool that is not installed: skipped on a developer's machine, a failure in CI.
function Missing($what, $why) { if ($ci) { Step $what; Fail "$what ($why; CI must have it)" } else { Skip $what $why } }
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
if ($SkipFormat) { Skip "clang-format" "-SkipFormat" }
elseif (-not (Have clang-format) -or -not (Have git-clang-format)) { Missing "clang-format" "clang-format or git-clang-format is not installed" }
elseif (-not $changed) { Step "clang-format: no changed C++ files"; Pass "clang-format (nothing changed)" }
else {
    Step "clang-format on the changed lines of $($changed.Count) file(s)"
    $diff = (git clang-format --diff --extensions cpp,h $Base 2>&1) -join "`n"
    Write-Host $diff
    if ($diff.StartsWith("diff")) { Fail "clang-format (fix with: git clang-format $Base)" } else { Pass "clang-format" }
}

# 2. Configure and build with warnings as errors
if ($env:VCPKG_ROOT -and -not $env:CMAKE_TOOLCHAIN_FILE) {
    $toolchain = "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
} else { $toolchain = $null }
Step "configure ($Preset)"
cmake --preset $Preset -DNCP_WARNINGS_AS_ERRORS=ON $toolchain
if ($LASTEXITCODE -ne 0) { Fail "configure"; Write-Host "`ncheck.ps1: FAILED ($($failed -join '; '))"; exit 1 }
Step "build ($Jobs jobs)"
cmake --build $buildDir --parallel $Jobs
$buildFailed = $LASTEXITCODE -ne 0
if ($buildFailed) { Fail "build" } else { Pass "build ($Preset, warnings as errors)" }

# 3. Lint
$tidyFiles = @($changed | Where-Object { $_ -like "*.cpp" })
if ($SkipTidy) { Skip "clang-tidy" "-SkipTidy" }
elseif (-not (Have clang-tidy)) { Missing "clang-tidy" "clang-tidy is not installed" }
elseif (-not $tidyFiles) { Step "clang-tidy: no changed .cpp files"; Pass "clang-tidy (nothing changed)" }
elseif ($buildFailed) { Skip "clang-tidy" "the build failed" }
else {
    Step "clang-tidy on $($tidyFiles.Count) changed file(s)"
    # Findings are warnings (.clang-tidy has no WarningsAsErrors); a non-zero exit means clang-tidy itself failed.
    clang-tidy -p $buildDir --quiet @tidyFiles
    if ($LASTEXITCODE -ne 0) { Fail "clang-tidy" } else { Pass "clang-tidy" }
}

# 4. Unit tests
if ($SkipTests) { Skip "unit tests" "-SkipTests" }
elseif ($buildFailed) { Skip "unit tests" "the build failed" }
else {
    Step "unit tests"
    # Qt's DLLs for the test programs (windeployqt is not run for tests).
    $qtBin = Split-Path -Parent ((Get-Command qmake -ErrorAction SilentlyContinue).Source)
    if ($qtBin) { $env:PATH = "$qtBin;$env:PATH" }
    # vcpkg's DLLs: manifest mode installs them into the build folder (the toolchain also copies them next to the tests).
    $vcpkgBin = Join-Path $buildDir "vcpkg_installed/x64-windows/bin"
    if (Test-Path $vcpkgBin) { $env:PATH = "$((Resolve-Path $vcpkgBin).Path);$env:PATH" }
    ctest --test-dir $buildDir --output-on-failure --parallel $Jobs
    if ($LASTEXITCODE -ne 0) { Fail "unit tests" } else { Pass "unit tests" }
    # Test functions that skipped themselves (no GPU, no video backend): passed for ctest, shown here.
    $lastLog = Join-Path $buildDir "Testing/Temporary/LastTest.log"
    if (Test-Path $lastLog) {
        $skips = @(Get-Content $lastLog | Where-Object { $_ -match '^SKIP\s*: ' } | ForEach-Object { $_ -replace '^SKIP\s*: ', '' } | Sort-Object -Unique)
        Step "skipped test functions: $($skips.Count)"
        $skips | ForEach-Object { Write-Host "  $_" }
    }
}

# 5. REUSE
if ($SkipReuse) { Skip "REUSE" "-SkipReuse" }
elseif (-not (Have reuse)) { Missing "REUSE" "'reuse' is not installed (pipx install reuse)" }
else {
    Step "REUSE lint"
    reuse lint
    if ($LASTEXITCODE -ne 0) { Fail "REUSE" } else { Pass "REUSE" }
}

# 6. Translations: every .ts file must be well-formed XML
Step "translation files"
$tsFailed = $false
foreach ($ts in Get-ChildItem i18n -Filter *.ts -ErrorAction SilentlyContinue) {
    try { [xml](Get-Content -Raw $ts.FullName) | Out-Null }
    catch { Fail "translation file $($ts.Name)"; $tsFailed = $true }
}
if (-not $tsFailed) { Pass "translation files" }

# 7. Layering: no layer includes one above it (scripts/check-layering.sh, run with Git for Windows' bash)
if (-not (Have bash)) { Missing "layering" "bash is not installed (Git for Windows has it)" }
else {
    Step "layering"
    bash scripts/check-layering.sh
    if ($LASTEXITCODE -ne 0) { Fail "layering" } else { Pass "layering" }
}

Write-Host ""
if ($passed.Count -gt 0) { Write-Host "passed:  $($passed -join '; ')" }
if ($skipped.Count -gt 0) { Write-Host "SKIPPED: $($skipped -join '; ')" }
if ($failed.Count -gt 0) { Write-Host "failed:  $($failed -join '; ')"; Write-Host "check.ps1: FAILED ($Preset)"; exit 1 }
if ($skipped.Count -gt 0) { Write-Host "check.ps1: no failures, but $($skipped.Count) step(s) did not run ($Preset)" }
else { Write-Host "check.ps1: all checks passed ($Preset)" }
