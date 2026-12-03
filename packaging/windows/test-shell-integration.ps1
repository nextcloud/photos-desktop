# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# win-shell: checks the Explorer integration of a build on a CI runner (SPEC-2026-11-27 §8.4).
#   -Exe <path>               the app (deployed or installed)
#   -Installed                the MSI is installed: "Send to › Nextcloud Photos" and the "Upload to Nextcloud Photos"
#                             verbs (images, videos, folders) must be there and point to -Exe; the launches below go
#                             through the registered command lines
#   -Uninstalled              after the uninstall: all of it must be gone (nothing is launched)
# Launches five uploads at once with no instance running — as Explorer does for a selection (the classic verb starts
# the app once per file) — and checks that one instance remains and its Upload dialog shows all five files.

param(
    [Parameter(Mandatory = $true)] [string] $Exe,
    [switch] $Installed,
    [switch] $Uninstalled
)

$ErrorActionPreference = 'Stop'
function Fail([string] $text) { Write-Host "::error::$text"; exit 1 }

$sendTo = Join-Path ([Environment]::GetFolderPath('SendTo')) 'Nextcloud Photos.lnk'
$verbKeys = @('SystemFileAssociations\image', 'SystemFileAssociations\video', 'Directory') |
    ForEach-Object { "HKCU:\Software\Classes\$_\shell\NextcloudPhotos.Upload" }

if ($Uninstalled) {
    if (Test-Path -LiteralPath $sendTo) { Fail "the uninstall left $sendTo behind" }
    foreach ($key in $verbKeys) { if (Test-Path $key) { Fail "the uninstall left $key behind" } }
    Write-Host 'Send to and the context-menu verbs are gone.'
    exit 0
}

$files = 1..5 | ForEach-Object {
    $file = Join-Path $env:RUNNER_TEMP "shell test $_.jpg"
    [IO.File]::WriteAllBytes($file, [byte[]](0xFF, 0xD8, 0xFF, 0xD9))
    $file
}
$launches = @()
if ($Installed) {
    if (-not (Test-Path -LiteralPath $sendTo)) { Fail "no Send to shortcut at $sendTo" }
    $link = (New-Object -ComObject WScript.Shell).CreateShortcut($sendTo)
    Write-Host "Send to: $($link.TargetPath) $($link.Arguments)"
    if ($link.TargetPath -ne $Exe) { Fail "the Send to shortcut points to $($link.TargetPath), not $Exe" }
    if ($link.Arguments -ne '--upload --') { Fail "the Send to shortcut has the arguments '$($link.Arguments)'" }
    foreach ($key in $verbKeys) {
        if (-not (Test-Path $key)) { Fail "no verb at $key" }
        $verb = Get-ItemProperty $key
        $command = (Get-ItemProperty "$key\command").'(default)'
        Write-Host "$key : $($verb.MUIVerb) [$($verb.MultiSelectModel)] $command"
        if ($verb.MUIVerb -ne 'Upload to Nextcloud Photos') { Fail "$key has the title '$($verb.MUIVerb)'" }
        if ($verb.MultiSelectModel -ne 'Player') { Fail "$key is not MultiSelectModel=Player" }
        if ($command -notmatch '^"(.+)" --upload -- "%1"$' -or $Matches[1] -ne $Exe) { Fail "$key runs '$command'" }
    }
    # Explorer's ways in: the image verb once per file for three files, Send to once with the other two.
    $command = (Get-ItemProperty "$($verbKeys[0])\command").'(default)'
    $null = $command -match '^"(.+?)" (.*)$'
    $verbExe = $Matches[1]
    $verbArguments = $Matches[2]
    foreach ($file in $files[0..2]) { $launches += , @($verbExe, $verbArguments.Replace('%1', $file)) }
    $launches += , @($link.TargetPath, "$($link.Arguments) `"$($files[3])`" `"$($files[4])`"")
} else {
    foreach ($file in $files) { $launches += , @($Exe, "--upload -- `"$file`"") }
}

# A profile of its own, automation on in this release build, no message boxes from the command-line parser.
$env:NCP_PROFILE = 'shellci'
$env:NCP_AUTOMATION = '1'
$env:QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES = '1'
# Each launch's own log (Qt logs to the debugger otherwise), shown below when something goes wrong.
$env:QT_FORCE_STDERR_LOGGING = '1'
$index = 0
$started = $launches | ForEach-Object {
    ++$index
    $log = Join-Path $env:RUNNER_TEMP "shell-launch-$index"
    Start-Process -FilePath $_[0] -ArgumentList $_[1] -PassThru -RedirectStandardOutput "$log.out" -RedirectStandardError "$log.err"
}
Write-Host "$($started.Count) launches started"

function Automation([string] $command) {
    $out = Join-Path $env:RUNNER_TEMP 'shell-automation.out'
    $process = Start-Process -FilePath $Exe -ArgumentList '--automation', "`"$command`"" -PassThru -NoNewWindow -RedirectStandardOutput $out
    if (-not $process.WaitForExit(30000)) { $process.Kill(); return '' }
    return (Get-Content $out -Raw)
}

$request = $null
for ($i = 0; $i -lt 90 -and -not $request; ++$i) {
    Start-Sleep -Seconds 1
    $answer = Automation 'upload-request'
    if ($answer -and $answer.StartsWith('ok ')) {
        $state = $answer.Substring(3) | ConvertFrom-Json
        # Settled: the other launches have handed over and quit.
        $alive = @($started | Where-Object { -not $_.HasExited }).Count
        if ($state.dialog -and $alive -le 1) {
            Start-Sleep -Seconds 3
            $answer = Automation 'upload-request'
            Write-Host "settled after $($i + 1) s: $answer"
            $state = $answer.Substring(3) | ConvertFrom-Json
            $request = $state.dialog
            if ($state.pending -ne 0) { Write-Host "$($state.pending) more request(s) wait behind the dialog" }
        }
    }
}
$started | ForEach-Object { Write-Host ("launch {0}: {1}, exit code {2}, ended {3:HH:mm:ss.fff}" -f $_.Id,
    $(if ($_.HasExited) { 'quit' } else { 'running' }), $(if ($_.HasExited) { $_.ExitCode } else { '-' }),
    $(if ($_.HasExited) { $_.ExitTime } else { Get-Date })) }
foreach ($log in Get-ChildItem $env:RUNNER_TEMP -Filter 'shell-launch-*') {
    $text = Get-Content $log.FullName -Raw
    if ($text) { Write-Host "::group::$($log.Name)"; Write-Host $text; Write-Host '::endgroup::' }
}
$running = @($started | Where-Object { -not $_.HasExited })
Get-Process nextcloud-photos -ErrorAction SilentlyContinue | Format-Table Id, StartTime, Path | Out-String | Write-Host
try {
    if (-not $request) { Fail "no Upload dialog after 90 s (last answer: $answer)" }
    Write-Host "Upload dialog: $($request.count) file(s): $($request.paths -join ', ')"
    if ($request.count -ne 5) { Fail "the Upload dialog shows $($request.count) files instead of 5 (launches were not collected)" }
    if ($running.Count -ne 1) { Fail "$($running.Count) instances run instead of one" }
} finally {
    $started | Where-Object { -not $_.HasExited } | ForEach-Object { $_.Kill() }
}
Write-Host 'Five launches at once: one instance, one Upload dialog with all files.'
exit 0
