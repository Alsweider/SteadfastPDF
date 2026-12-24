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
if ((Get-Item -LiteralPath $Candidate).VersionInfo.ProductVersion -ne "0.5.1") {
    throw "Unexpected test candidate version."
}

$root = Join-Path $env:RUNNER_TEMP ("SteadfastPDF-upgrade-" + [guid]::NewGuid().ToString("N"))
$zip = Join-Path $root "v040.zip"
$oldDir = Join-Path $root "v040"
$installedDir = Join-Path $root "installed copy"
$wrongDir = Join-Path $root "unregistered copy"
New-Item -ItemType Directory -Path $root, $installedDir, $wrongDir | Out-Null

$assetName = "SteadfastPDF-$Edition-64.zip"
$metadata = gh api "repos/Alsweider/SteadfastPDF/releases/tags/v0.4.0" | ConvertFrom-Json
if ($LASTEXITCODE -ne 0) { throw "Cannot fetch v0.4.0 release metadata." }
$asset = @($metadata.assets | Where-Object name -eq $assetName)
if ($asset.Count -ne 1 -or $asset[0].digest -notmatch '^sha256:[0-9a-f]{64}$') { throw "Missing v0.4.0 verified release digest" }
$expectedDigest = $asset[0].digest.Substring(7)
Invoke-WebRequest -Uri "https://github.com/Alsweider/SteadfastPDF/releases/download/v0.4.0/SteadfastPDF-$Edition-64.zip" -OutFile $zip
if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ine $expectedDigest) {
    throw "v0.4.0 download does not match the recorded release digest."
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
            if (title.ToString() != "SteadfastPDF Update" || !matches || buttons.Count != 1) return true;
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

function Answer-Dialog([Diagnostics.Process] $Process, [string] $Button, [string] $Stage, [string] $Expected) {
    $until = (Get-Date).AddSeconds(20)
    $lastSeen = "(none)"
    do {
        if ($Process.HasExited) { throw "${Stage}: Process exited with code $($Process.ExitCode); last observed windows: $lastSeen" }
        $seen = ""
        if ([UpgradeTestDialog]::Answer($Process.Id, $Button, $Expected, [ref] $seen)) {
            Write-Host "${Stage}: observed and answered the expected dialog."
            return
        }
        if ($seen) { $lastSeen = $seen }
        Start-Sleep -Milliseconds 100
    } while ((Get-Date) -lt $until)
    throw "${Stage}: Expected upgrade dialog not recognized. Observed for candidate process: $lastSeen"
}

) { throw "Missing v0.4.0 verified release digest" }
$expectedDigest = $asset[0].digest.Substring(7) else {
    "5ee99bd73dc85490875554766da857f269926339e53248901948cf9c66097d4d"
}
Invoke-WebRequest -Uri "https://github.com/Alsweider/SteadfastPDF/releases/download/v0.4.0/SteadfastPDF-$Edition-64.zip" -OutFile $zip
if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ine $expectedDigest) {
    throw "v0.4.0 download does not match the recorded release digest."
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
            if (title.ToString() != "SteadfastPDF Update" || !matches || buttons.Count != 1) return true;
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

function Answer-Dialog([Diagnostics.Process] $Process, [string] $Button, [string] $Stage, [string] $Expected) {
    $until = (Get-Date).AddSeconds(20)
    $lastSeen = "(none)"
    do {
        if ($Process.HasExited) { throw "${Stage}: Process exited with code $($Process.ExitCode); last observed windows: $lastSeen" }
        $seen = ""
        if ([UpgradeTestDialog]::Answer($Process.Id, $Button, $Expected, [ref] $seen)) {
            Write-Host "${Stage}: observed and answered the expected dialog."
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
if ((Get-Item -LiteralPath $installedExe).VersionInfo.ProductVersion -ne "0.4.0" -or (Get-FileHash -LiteralPath $installedExe).Hash -ne (Get-FileHash -LiteralPath $oldExe).Hash) { throw "Not the verified old installation." }
$profile = Join-Path $env:LOCALAPPDATA "SteadfastPDF"
$settings = Join-Path $profile "SumatraPDF-settings.txt"
if (Test-Path -LiteralPath $settings) { throw "Runner unexpectedly has settings." }
function Check-Session([string] $Mode) {
    $flags = @()
    if ($Edition -eq "NG") { $flags += "-ng" }
    bun tests/release-session-upgrade.ts $Mode $installedExe $profile @flags
    if ($LASTEXITCODE -ne 0) { throw "$Mode session test failed." }
}
Check-Session "seed"
$settingsHash = (Get-FileHash -LiteralPath $settings).Hash
$apply = Start-TestExe $Candidate @("-upgrade-installed", "-install-dir", $installedDir)
Answer-Dialog $apply "OK" "Confirm" "Update the existing SteadfastPDF installation in:"
Answer-Dialog $apply "OK" "Completion" "The update is installed. Restart SteadfastPDF to use it."
Assert-Exit $apply 0
Assert-InstallLocation
if ((Get-FileHash -LiteralPath $installedExe).Hash -ne (Get-FileHash -LiteralPath $Candidate).Hash) { throw "Installed executable does not equal the tag package." }
if ((Get-FileHash -LiteralPath $settings).Hash -ne $settingsHash) { throw "Updater modified the existing profile." }
if ($Edition -eq "Classic") {
    foreach ($dll in "libsumatrapdf.dll", "PdfFilter.dll", "PdfPreview.dll", "sumatrapdf-tool.exe") {
        $fresh = Join-Path (Split-Path -Parent $Candidate) $dll
        $actual = Join-Path $installedDir $dll
        if ((Get-FileHash -LiteralPath $fresh).Hash -ne (Get-FileHash -LiteralPath $actual).Hash) { throw "Classic upgrade did not replace $dll." }
    }
}
Check-Session "verify"
Check-Session "verify"
Write-Host "PASS: $Edition verified v0.4.0 installation upgraded using exact v0.5.1 package; both saved tabs and pages persisted across two restarts."
