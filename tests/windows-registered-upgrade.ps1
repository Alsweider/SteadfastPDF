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
if ((Get-Item -LiteralPath $Candidate).VersionInfo.ProductVersion -ne "0.2.1") {
    throw "Unexpected test candidate version."
}

$root = Join-Path $env:RUNNER_TEMP ("SteadfastPDF-upgrade-" + [guid]::NewGuid().ToString("N"))
$zip = Join-Path $root "v020.zip"
$oldDir = Join-Path $root "v020"
$installedDir = Join-Path $root "installed copy"
$wrongDir = Join-Path $root "unregistered copy"
New-Item -ItemType Directory -Path $root, $installedDir, $wrongDir | Out-Null

$expectedDigest = if ($Edition -eq "Classic") {
    "81a21be346c0853396f9fc9e96ce175c0a98a6ead75e188d29701ea564f210dc"
} else {
    "5ee99bd73dc85490875554766da857f269926339e53248901948cf9c66097d4d"
}
Invoke-WebRequest -Uri "https://github.com/Alsweider/SteadfastPDF/releases/download/v0.2.0/SteadfastPDF-$Edition-64.zip" -OutFile $zip
if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ine $expectedDigest) {
    throw "v0.2.0 download does not match the recorded release digest."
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
using System.Runtime.InteropServices;
using System.Text;
public static class UpgradeTestDialog {
    private delegate bool Visit(IntPtr hwnd, IntPtr context);
    [DllImport("user32.dll")] private static extern bool EnumWindows(Visit cb, IntPtr context);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] private static extern int GetClassName(IntPtr hwnd, StringBuilder name, int max);
    [DllImport("user32.dll")] private static extern IntPtr GetDlgItem(IntPtr hwnd, int id);
    [DllImport("user32.dll")] private static extern bool PostMessage(IntPtr hwnd, uint message, IntPtr wparam, IntPtr lparam);
    public static bool Answer(int pid, int id, bool confirmation) {
        bool posted = false;
        EnumWindows((hwnd, _) => {
            GetWindowThreadProcessId(hwnd, out uint owner);
            if (owner != (uint)pid) return true;
            var cls = new StringBuilder(32);
            GetClassName(hwnd, cls, cls.Capacity);
            if (cls.ToString() != "#32770") return true;
            if ((GetDlgItem(hwnd, 2) != IntPtr.Zero) != confirmation) return true;
            var button = GetDlgItem(hwnd, id);
            if (button == IntPtr.Zero) return true;
            posted = PostMessage(hwnd, 0x0111, (IntPtr)id, button);
            return !posted;
        }, IntPtr.Zero);
        return posted;
    }
}
'@

function Answer-Dialog([Diagnostics.Process] $Process, [int] $Id, [bool] $Confirmation) {
    $until = (Get-Date).AddSeconds(20)
    do {
        if ($Process.HasExited) { throw "The test process exited before displaying the expected dialog." }
        if ([UpgradeTestDialog]::Answer($Process.Id, $Id, $Confirmation)) { return }
        Start-Sleep -Milliseconds 100
    } while ((Get-Date) -lt $until)
    throw "The expected upgrade dialog did not appear."
}

$install = Start-TestExe $oldExe @("-install", "-silent", "-no-desktop-shortcut", "-d", $installedDir)
Assert-Exit $install 0
Assert-InstallLocation
$oldHash = (Get-FileHash -LiteralPath $installedExe).Hash
if ($oldHash -ne (Get-FileHash -LiteralPath $oldExe).Hash) {
    throw "The installed executable is not the verified v0.2.0 copy."
}
$settings = Join-Path $env:LOCALAPPDATA "SteadfastPDF\SumatraPDF-settings.txt"
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $settings) | Out-Null
"CheckForUpdates = false" | Set-Content -LiteralPath $settings -Encoding utf8
$settingsHash = (Get-FileHash -LiteralPath $settings).Hash
$before = @(Get-ChildItem -LiteralPath $installedDir -File | Sort-Object Name | ForEach-Object { $_.Name + ":" + (Get-FileHash -LiteralPath $_.FullName).Hash })

$wrong = Start-TestExe $Candidate @("-upgrade-installed", "-install-dir", $wrongDir)
Answer-Dialog $wrong 1 $false
Assert-Exit $wrong 1
if (@(Get-ChildItem -LiteralPath $wrongDir -Force).Count -ne 0) { throw "Unregistered folder was modified." }

$cancel = Start-TestExe $Candidate @("-upgrade-installed", "-install-dir", $installedDir)
Answer-Dialog $cancel 2 $true
Assert-Exit $cancel 0
$afterCancel = @(Get-ChildItem -LiteralPath $installedDir -File | Sort-Object Name | ForEach-Object { $_.Name + ":" + (Get-FileHash -LiteralPath $_.FullName).Hash })
if (Compare-Object $before $afterCancel) { throw "Cancelling changed the installed files." }

$apply = Start-TestExe $Candidate @("-upgrade-installed", "-install-dir", $installedDir)
Answer-Dialog $apply 1 $true
Answer-Dialog $apply 1 $false
Assert-Exit $apply 0
Assert-InstallLocation
if ((Get-FileHash -LiteralPath $installedExe).Hash -ne (Get-FileHash -LiteralPath $Candidate).Hash) {
    throw "The installed executable was not replaced by the test candidate."
}
if ((Get-FileHash -LiteralPath $settings).Hash -ne $settingsHash) {
    throw "The update changed the existing settings."
}
if ($Edition -eq "Classic") {
    foreach ($dll in "libsumatrapdf.dll", "PdfFilter.dll", "PdfPreview.dll", "sumatrapdf-tool.exe") {
        $fresh = Join-Path (Split-Path -Parent $Candidate) $dll
        $actual = Join-Path $installedDir $dll
        if ((Get-FileHash -LiteralPath $fresh).Hash -ne (Get-FileHash -LiteralPath $actual).Hash) {
            throw "Classic upgrade did not replace $dll."
        }
    }
}
$profile = Join-Path $root "launch-profile"
New-Item -ItemType Directory -Path $profile | Out-Null
$launch = Start-TestExe $installedExe @("-for-testing", "-appdata", $profile)
try {
    Start-Sleep -Seconds 3
    if ($launch.HasExited) { throw "The updated installation exited during launch." }
} finally {
    if (!$launch.HasExited) {
        $null = $launch.CloseMainWindow()
        if (!$launch.WaitForExit(5000)) { $launch.Kill() }
    }
}
Write-Host "PASS: $Edition v0.2.0 was installed, cancel and wrong target were harmless, and the same installation upgraded and started."
