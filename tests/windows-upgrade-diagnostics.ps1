[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet("Classic", "NG")]
    [string] $Edition,
    [Parameter(Mandatory = $true)]
    [string] $Candidate,
    [ValidateSet("0.2.0", "0.3.0", "0.6.0")]
    [string] $Baseline = "0.3.0",
    [string] $CandidateVersion = "0.4.0"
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
if ((Get-Item -LiteralPath $Candidate).VersionInfo.ProductVersion -ne $CandidateVersion) {
    throw "Unexpected test candidate version."
}

$root = Join-Path $env:RUNNER_TEMP ("SteadfastPDF-upgrade-" + [guid]::NewGuid().ToString("N"))
$zip = Join-Path $root "baseline.zip"
$oldDir = Join-Path $root "baseline"
$installedDir = Join-Path $root "installed copy"
$wrongDir = Join-Path $root "unregistered copy"
New-Item -ItemType Directory -Path $root, $installedDir, $wrongDir | Out-Null

$digests = @{
    "0.2.0" = @{ Classic = "81a21be346c0853396f9fc9e96ce175c0a98a6ead75e188d29701ea564f210dc"; NG = "5ee99bd73dc85490875554766da857f269926339e53248901948cf9c66097d4d" }
    "0.3.0" = @{ Classic = "f754983affd95dc4499ab70477d37bb91ebabb358d2f0547a63abae0d9b2ea07"; NG = "2dc803252b3dbb7948fe9913c4ac1f35a178f43ccc897e70052b975cb27eed18" }
    "0.6.0" = @{ Classic = "e382753c99273310d8422aa9fc4fecca3851f8f91d24ebe6988707521b8eed03"; NG = "0b74941b8b6278054b1c66a89b77f1d13264ba967b417d7ac091d0aa5ca89b3d" }
}
$expectedDigest = $digests[$Baseline][$Edition]
Invoke-WebRequest -Uri "https://github.com/Alsweider/SteadfastPDF/releases/download/v$Baseline/SteadfastPDF-$Edition-64.zip" -OutFile $zip
if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ine $expectedDigest) {
    throw "v$Baseline download does not match the recorded release digest."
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
$oldHash = (Get-FileHash -LiteralPath $installedExe).Hash
if ($oldHash -ne (Get-FileHash -LiteralPath $oldExe).Hash) {
    throw "The installed executable is not the verified v$Baseline copy."
}
$settings = Join-Path $env:LOCALAPPDATA "SteadfastPDF\SumatraPDF-settings.txt"
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $settings) | Out-Null
"CheckForUpdates = false" | Set-Content -LiteralPath $settings -Encoding utf8
$settingsHash = (Get-FileHash -LiteralPath $settings).Hash
$before = @(Get-ChildItem -LiteralPath $installedDir -File | Sort-Object Name | ForEach-Object { $_.Name + ":" + (Get-FileHash -LiteralPath $_.FullName).Hash })

$wrong = Start-TestExe $Candidate @("-upgrade-installed", "-install-dir", $wrongDir)
Answer-Dialog $wrong "OK" "Wrong target" "No matching older SteadfastPDF installation was found."
Assert-Exit $wrong 1
if (@(Get-ChildItem -LiteralPath $wrongDir -Force).Count -ne 0) { throw "Unregistered folder was modified." }

# A caller of the reader's verified update mode must present the digest of
# this exact updater. The normal manual upgrade above remains independent.
if ($Edition -eq "Classic") {
    $badDigest = "sha256:" + ("0" * 64)
    $badCandidate = Join-Path $root "unverified-reader-updater.exe"
    Copy-Item -LiteralPath $Candidate -Destination $badCandidate
    $bad = Start-TestExe $badCandidate @("-upgrade-installed", "-install-dir", $installedDir, "-upgrade-installed-from-reader", $badDigest)
    Answer-Dialog $bad "OK" "Unverified helper" "The update could not be started."
    Assert-Exit $bad 1
    $afterBad = @(Get-ChildItem -LiteralPath $installedDir -File | Sort-Object Name | ForEach-Object { $_.Name + ":" + (Get-FileHash -LiteralPath $_.FullName).Hash })
    if (Compare-Object $before $afterBad) { throw "Unverified reader helper changed installed files." }
    if ((Get-FileHash -LiteralPath $settings).Hash -ne $settingsHash) { throw "Unverified helper changed settings." }
    Write-Host "PASS: unverified reader helper was rejected before replacement."
}

$cancel = Start-TestExe $Candidate @("-upgrade-installed", "-install-dir", $installedDir)
Answer-Dialog $cancel "Cancel" "Cancel" "Update the existing SteadfastPDF installation in:"
Assert-Exit $cancel 0
$afterCancel = @(Get-ChildItem -LiteralPath $installedDir -File | Sort-Object Name | ForEach-Object { $_.Name + ":" + (Get-FileHash -LiteralPath $_.FullName).Hash })
if (Compare-Object $before $afterCancel) { throw "Cancelling changed the installed files." }

# A locked destination must report the affected file and the failed Win32
# operation. In Classic, the executable is replaced last, exercising rollback
# of the earlier four companion files. Read access is allowed, delete sharing is not.
$lock = [IO.File]::Open($installedExe, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
try {
    $blocked = Start-TestExe $Candidate @("-upgrade-installed", "-install-dir", $installedDir)
    Answer-Dialog $blocked "OK" "Confirm locked update" "Update the existing SteadfastPDF installation in:"
    Answer-Dialog $blocked "Cancel" "Locked destination" "MoveFileExW: SteadfastPDF.exe" "MoveFileExW: SteadfastPDF\.exe[\s\S]*0x(5|20) \((5|32)\)[\s\S]*The file is in use by another program[\s\S]*Application: pwsh\.exe \(PID $PID\)"
    Assert-Exit $blocked 1
} finally {
    $lock.Dispose()
}
$afterLocked = @(Get-ChildItem -LiteralPath $installedDir -File | Sort-Object Name | ForEach-Object { $_.Name + ":" + (Get-FileHash -LiteralPath $_.FullName).Hash })
if (Compare-Object $before $afterLocked) { throw "Blocked upgrade changed installed files or left temporary files." }
if ((Get-FileHash -LiteralPath $settings).Hash -ne $settingsHash) { throw "Blocked upgrade changed settings." }

# A missing optional Classic companion must not be reported as a preview lock.
if ($Edition -eq "Classic") {
    $missing = Join-Path $installedDir "PdfPreview.dll"
    $held = Join-Path $root "PdfPreview.dll.original"
    Move-Item -LiteralPath $missing -Destination $held
    try {
        $blocked = Start-TestExe $Candidate @("-upgrade-installed", "-install-dir", $installedDir)
        Answer-Dialog $blocked "OK" "Confirm missing companion" "Update the existing SteadfastPDF installation in:"
        Answer-Dialog $blocked "OK" "Missing companion" "GetFileAttributesW" 'GetFileAttributesW: PdfPreview\.dll[\s\S]*0x2 \(2\)'
        Assert-Exit $blocked 1
    } finally {
        Move-Item -LiteralPath $held -Destination $missing
    }
    $afterMissing = @(Get-ChildItem -LiteralPath $installedDir -File | Sort-Object Name | ForEach-Object { $_.Name + ":" + (Get-FileHash -LiteralPath $_.FullName).Hash })
    if (Compare-Object $before $afterMissing) { throw "Missing companion test changed installed files." }
}

# A second locked attempt must allow the user to close the holder and retry
# in the same updater process. Inspect rollback before releasing the file.
$lock = [IO.File]::Open($installedExe, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
try {
    $apply = Start-TestExe $Candidate @("-upgrade-installed", "-install-dir", $installedDir)
    Answer-Dialog $apply "OK" "Confirm retry test" "Update the existing SteadfastPDF installation in:"
    Answer-Dialog $apply "" "Await retry" "MoveFileExW: SteadfastPDF.exe" "MoveFileExW: SteadfastPDF\.exe[\s\S]*0x(5|20) \((5|32)\)[\s\S]*The file is in use by another program[\s\S]*Application: pwsh\.exe \(PID $PID\)"
    $duringRetry = @(Get-ChildItem -LiteralPath $installedDir -File | Where-Object Name -ne "SteadfastPDF-upgrade.lock" | Sort-Object Name | ForEach-Object { $_.Name + ":" + (Get-FileHash -LiteralPath $_.FullName).Hash })
    if (Compare-Object $before $duringRetry) { throw "Files were not rolled back before Retry." }
    if ((Get-FileHash -LiteralPath $settings).Hash -ne $settingsHash) { throw "Settings changed before Retry." }
} finally {
    $lock.Dispose()
}
Answer-Dialog $apply "Retry" "Retry after releasing lock" "MoveFileExW: SteadfastPDF.exe"
Answer-Dialog $apply "OK" "Completion" "The update is installed. Restart SteadfastPDF to use it."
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
Write-Host "PASS: $Edition v$Baseline was installed, cancel and wrong target were harmless, rollback preceded Retry, and the same installation upgraded and started."
