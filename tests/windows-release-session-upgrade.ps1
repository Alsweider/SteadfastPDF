[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet("Classic", "NG")]
    [string] $Edition,
    [Parameter(Mandatory = $true)]
    [string] $Candidate
)

$ErrorActionPreference = "Stop"
if ($env:GITHUB_ACTIONS -ne "true" -or $env:RUNNER_ENVIRONMENT -ne "github-hosted" -or !$env:RUNNER_TEMP) {
    throw "This test installs software and may run only on a disposable GitHub-hosted runner."
}

$key = "Software\Microsoft\Windows\CurrentVersion\Uninstall\SteadfastPDF"
if ((Test-Path "HKCU:\$key") -or (Test-Path "HKLM:\$key")) {
    throw "The runner is not clean. Refusing to touch an existing installation."
}

$Candidate = (Resolve-Path -LiteralPath $Candidate).Path
if ((Get-Item -LiteralPath $Candidate).VersionInfo.ProductVersion -ne "0.6.1") {
    throw "Unexpected test candidate version."
}

$root = Join-Path $env:RUNNER_TEMP ("SteadfastPDF-upgrade-" + [guid]::NewGuid().ToString("N"))
$zip = Join-Path $root "v060.zip"
$oldDir = Join-Path $root "v060"
$installedDir = Join-Path $root "installed copy"
$wrongDir = Join-Path $root "unregistered copy"
New-Item -ItemType Directory -Path $root, $installedDir, $wrongDir | Out-Null

$assetName = "SteadfastPDF-$Edition-64.zip"
$metadata = gh api "repos/Alsweider/SteadfastPDF/releases/tags/v0.6.0" | ConvertFrom-Json
if ($LASTEXITCODE -ne 0) { throw "Cannot fetch v0.6.0 release metadata." }
$asset = @($metadata.assets | Where-Object name -eq $assetName)
if ($asset.Count -ne 1 -or $asset[0].digest -notmatch '^sha256:[0-9a-f]{64}$') { throw "Missing v0.6.0 verified release digest" }
$expectedDigest = if ($Edition -eq "Classic") { "e382753c99273310d8422aa9fc4fecca3851f8f91d24ebe6988707521b8eed03" } else { "0b74941b8b6278054b1c66a89b77f1d13264ba967b417d7ac091d0aa5ca89b3d" }
if ($asset[0].digest.Substring(7) -ine $expectedDigest) { throw "Published v0.6.0 digest changed." }
Invoke-WebRequest -Uri "https://github.com/Alsweider/SteadfastPDF/releases/download/v0.6.0/SteadfastPDF-$Edition-64.zip" -OutFile $zip
if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ine $expectedDigest) {
    throw "v0.6.0 download does not match the recorded release digest."
}
Expand-Archive -LiteralPath $zip -DestinationPath $oldDir
$oldExe = Join-Path $oldDir "SteadfastPDF\SteadfastPDF.exe"
$installedExe = Join-Path $installedDir "SteadfastPDF.exe"

function Start-TestExe([string] $Exe, [string[]] $Cli) {
    $quoted = $Cli | ForEach-Object { '"' + $_.Replace('"', '\"') + '"' }
    Start-Process -FilePath $Exe -ArgumentList ($quoted -join " ") -WorkingDirectory $root -WindowStyle Hidden -PassThru
}

function Assert-Exit([Diagnostics.Process] $Process, [int] $Code) {
    if (!$Process.WaitForExit(25000)) {
        throw "The test process did not exit."
    }
    if ($Process.ExitCode -ne $Code) {
        throw "Process exited $($Process.ExitCode); expected $Code."
    }
}

function Assert-InstallLocation {
    $actual = (Get-ItemProperty -LiteralPath "HKCU:\$key").InstallLocation
    if ($actual.TrimEnd('\') -ine $installedDir.TrimEnd('\') -or (Test-Path "HKLM:\$key")) {
        throw "The installation scope or directory changed."
    }
}

Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class UpgradeTestDialog {
    private delegate bool Visit(IntPtr hwnd, IntPtr context);
    [DllImport("user32.dll")] private static extern bool EnumWindows(Visit cb, IntPtr context);
    [DllImport("user32.dll")] private static extern bool EnumChildWindows(IntPtr hwnd, Visit cb, IntPtr context);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] private static extern int GetClassName(IntPtr hwnd, StringBuilder name, int max);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] private static extern int GetWindowText(IntPtr hwnd, StringBuilder text, int max);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] private static extern IntPtr SendMessageTimeout(IntPtr hwnd, uint message, IntPtr wparam, StringBuilder text, uint flags, uint timeout, out IntPtr result);
    [DllImport("user32.dll")] private static extern int GetDlgCtrlID(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern bool IsWindowEnabled(IntPtr hwnd);
    [DllImport("user32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    private static extern bool PostMessage(IntPtr hwnd, uint message, IntPtr wparam, IntPtr lparam);
    public static bool Answer(int pid, string buttonText, string expected, out string seen) {
        bool posted = false;
        var windows = new List<string>();
        EnumWindows((hwnd, context) => {
            GetWindowThreadProcessId(hwnd, out uint owner);
            if (owner != (uint)pid) return true;
            var cls = new StringBuilder(32);
            GetClassName(hwnd, cls, cls.Capacity);
            var title = new StringBuilder(256);
            GetWindowText(hwnd, title, title.Capacity);
            windows.Add(cls + " [" + title + "]");
            if (cls.ToString() != "#32770") return true;
            bool matches = false;
            var buttons = new List<IntPtr>();
            EnumChildWindows(hwnd, (child, unused) => {
                var childClass = new StringBuilder(32);
                GetClassName(child, childClass, childClass.Capacity);
                string kind = childClass.ToString();
                if (kind != "Static" && kind != "Button") return true;
                var value = new StringBuilder(2048);
                // GetWindowText cannot read child controls in another process.
                if (SendMessageTimeout(child, 0x000D, (IntPtr)value.Capacity, value, 2, 200, out _) != IntPtr.Zero && value.Length != 0) {
                    string label = value.ToString();
                    if (kind == "Static") {
                        windows.Add(label);
                        matches |= label.Contains(expected, StringComparison.Ordinal);
                    } else {
                        int controlId = GetDlgCtrlID(child);
                        windows.Add("button [" + label + "] id=" + controlId);
                        if (IsWindowEnabled(child) &&
                            string.Equals(label.Replace("&", "").Trim(), buttonText, StringComparison.OrdinalIgnoreCase)) {
                            buttons.Add(child);
                        }
                    }
                }
                return true;
            }, IntPtr.Zero);
            if (title.ToString() != "SteadfastPDF Update" || !matches) return true;
            if (buttonText.Length == 0) { posted = true; return false; }
            if (buttons.Count != 1) return true;
            // A native OK-only dialog need not use the same control ID as OK/Cancel.
            // Send BN_CLICKED (notification zero) with the actual control's ID.
            var button = buttons[0];
            int id = GetDlgCtrlID(button);
            if (id <= 0 || id > 0xffff) return true;
            posted = PostMessage(hwnd, 0x0111, (IntPtr)id, button);
            if (!posted) windows.Add("PostMessage Win32 error " + Marshal.GetLastWin32Error());
            return !posted;
        }, IntPtr.Zero);
        seen = string.Join(" | ", windows);
        return posted;
    }
}
'@

function Answer-Dialog([Diagnostics.Process] $Process, [string] $Button, [string] $Stage, [string] $Expected, [string] $DiagnosticPattern = '') {
    $until = (Get-Date).AddSeconds(20)
    $lastSeen = "(none)"
    do {
        if ($Process.HasExited) { throw "${Stage}: Process exited with code $($Process.ExitCode); last observed windows: $lastSeen" }
        $seen = ""
        if ([UpgradeTestDialog]::Answer($Process.Id, $Button, $Expected, [ref] $seen)) {
            Write-Host "${Stage}: observed and answered the expected dialog."
            if ($DiagnosticPattern) {
                if ($seen -notmatch $DiagnosticPattern) { throw "${Stage}: missing expected diagnostic: $seen" }
                if ($DiagnosticPattern.Contains("pwsh") -and $seen -match "Close thumbnail helper and retry") {
                    throw "${Stage}: offered to terminate a non-thumbnail process."
                }
                Write-Host "Diagnostic: $seen"
            }
            return
        }
        if ($seen) { $lastSeen = $seen }
        Start-Sleep -Milliseconds 100
    } while ((Get-Date) -lt $until)
    throw "${Stage}: Expected upgrade dialog not recognized. Observed for candidate process: $lastSeen"
}

$install = Start-TestExe $oldExe @("-install", "-silent", "-no-desktop-shortcut", "-d", $installedDir)
Assert-Exit $install 0
Assert-InstallLocation
if ((Get-Item -LiteralPath $installedExe).VersionInfo.ProductVersion -ne "0.6.0" -or (Get-FileHash -LiteralPath $installedExe).Hash -ne (Get-FileHash -LiteralPath $oldExe).Hash) { throw "Not the verified old installation." }
$profile = Join-Path $env:LOCALAPPDATA "SteadfastPDF"
$settings = Join-Path $profile "SumatraPDF-settings.txt"
if (Test-Path -LiteralPath $settings) { throw "Runner unexpectedly has settings." }
function Check-Session([string] $Mode) {
    $flags = @()
    if ($Edition -eq "NG") { $flags += "-ng" }
    bun tests/release-session-upgrade.ts $Mode $installedExe $profile @flags
    if ($LASTEXITCODE -ne 0) { throw "$Mode session test failed." }
}
# Only the disposable test profile and test canaries are examined.
$env:STEADFAST_EXPECTED_DIGESTS = Join-Path $root "expected-test-digests.json"
function Assert-ProtectedContents {
    $expected = Get-Content -LiteralPath $env:STEADFAST_EXPECTED_DIGESTS -Raw | ConvertFrom-Json
    $scope = "org.reader.SteadfastPDF"
    $endpoints = @{ OnlineApiKey = "http://127.0.0.1:9332"; ApiKey = "https://provider.example.invalid/v1"; DefaultPasswords = ""; DecryptionKey = "" }
    Add-Type -AssemblyName System.Security.Cryptography.ProtectedData
    foreach ($snapshot in @($settings, "$settings.bak")) {
        $text = Get-Content -LiteralPath $snapshot -Raw
        foreach ($field in @("OnlineApiKey", "ApiKey", "DefaultPasswords", "DecryptionKey")) {
            $fieldMatches = [regex]::Matches($text, "(?m)^[\t ]*$field[\t ]*=[\t ]*@local-secret:v1:dpapi:([0-9a-fA-F]+)[\t ]*\r?$")
            if ($fieldMatches.Count -ne 1) { throw "Expected one protected synthetic $field in both snapshots." }
            $data = [Convert]::FromHexString($fieldMatches[0].Groups[1].Value)
            $purpose = "{0}:{1}:{2}" -f $field.Length, $field, $endpoints[$field]
            $entropy = [Text.Encoding]::UTF8.GetBytes(("{0}:{1}:{2}" -f $scope.Length, $scope, $purpose))
            $plain = [Security.Cryptography.ProtectedData]::Unprotect($data, $entropy, [Security.Cryptography.DataProtectionScope]::CurrentUser)
            try {
                $digest = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($plain))
                if ($digest -ine $expected.$field) { throw "The synthetic $field value changed." }
            } finally { [Array]::Clear($plain, 0, $plain.Length) }
        }
    }
    Write-Host "PASS: independently opened all four protected synthetic values in both snapshots without printing them."
}
Check-Session "seed"
Assert-ProtectedContents
$settingsHash = (Get-FileHash -LiteralPath $settings).Hash
$backupHash = (Get-FileHash -LiteralPath "$settings.bak").Hash
$before = @(Get-ChildItem -LiteralPath $installedDir -File | Sort-Object Name | ForEach-Object { $_.Name + ":" + (Get-FileHash -LiteralPath $_.FullName).Hash })
# A genuine, unrelated file holder must not be offered for termination.
$lock = [IO.File]::Open($installedExe, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
try {
    $apply = Start-TestExe $Candidate @("-upgrade-installed", "-install-dir", $installedDir)
    Answer-Dialog $apply "OK" "Confirm retry test" "Update the existing SteadfastPDF installation in:"
    Answer-Dialog $apply "" "Await retry" "MoveFileExW: SteadfastPDF.exe" "MoveFileExW: SteadfastPDF\.exe[\s\S]*0x(5|20) \((5|32)\)[\s\S]*The file is in use by another program[\s\S]*Application: pwsh\.exe \(PID $PID\)"
    $duringRetry = @(Get-ChildItem -LiteralPath $installedDir -File | Where-Object Name -ne "SteadfastPDF-upgrade.lock" | Sort-Object Name | ForEach-Object { $_.Name + ":" + (Get-FileHash -LiteralPath $_.FullName).Hash })
    if (Compare-Object $before $duringRetry) { throw "Files were not rolled back before Retry." }
    if ((Get-FileHash -LiteralPath $settings).Hash -ne $settingsHash -or (Get-FileHash -LiteralPath "$settings.bak").Hash -ne $backupHash) { throw "Blocked update changed the protected profile." }
} finally {
    $lock.Dispose()
}
Answer-Dialog $apply "Retry" "Retry after releasing lock" "MoveFileExW: SteadfastPDF.exe"
Answer-Dialog $apply "OK" "Completion" "The update is installed. Restart SteadfastPDF to use it."
Assert-Exit $apply 0
Assert-InstallLocation
if ((Get-FileHash -LiteralPath $installedExe).Hash -ne (Get-FileHash -LiteralPath $Candidate).Hash) { throw "Installed executable does not equal the tag package." }
if ((Get-FileHash -LiteralPath $settings).Hash -ne $settingsHash) { throw "Updater modified the existing profile." }
if ((Get-FileHash -LiteralPath "$settings.bak").Hash -ne $backupHash) { throw "Updater modified the existing settings backup." }
if ($Edition -eq "Classic") {
    foreach ($dll in "libsumatrapdf.dll", "PdfFilter.dll", "PdfPreview.dll", "sumatrapdf-tool.exe") {
        $fresh = Join-Path (Split-Path -Parent $Candidate) $dll
        $actual = Join-Path $installedDir $dll
        if ((Get-FileHash -LiteralPath $fresh).Hash -ne (Get-FileHash -LiteralPath $actual).Hash) { throw "Classic upgrade did not replace $dll." }
    }
}
Check-Session "verify"
Assert-ProtectedContents
Check-Session "verify"
Assert-ProtectedContents
Write-Host "PASS: $Edition verified v0.6.0 installation upgraded using exact v0.6.1 package; both saved tabs and pages persisted across two restarts."
