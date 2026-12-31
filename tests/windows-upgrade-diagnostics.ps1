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
    [DllImport("kernel32.dll", SetLastError=true)] private static extern IntPtr OpenProcess(uint access, bool inherit, int pid);
    [DllImport("kernel32.dll")] private static extern bool CloseHandle(IntPtr handle);
    [DllImport("advapi32.dll", SetLastError=true)] private static extern bool OpenProcessToken(IntPtr process, uint access, out IntPtr token);
    [DllImport("advapi32.dll", SetLastError=true)] private static extern bool GetTokenInformation(IntPtr token, int kind, out int value, int size, out int needed);
    public static bool IsElevated(int pid) {
        IntPtr process = OpenProcess(0x1000, false, pid), token = IntPtr.Zero;
        if (process == IntPtr.Zero) throw new System.ComponentModel.Win32Exception();
        try {
            if (!OpenProcessToken(process, 8, out token) ||
                !GetTokenInformation(token, 20, out int elevated, 4, out _))
                throw new System.ComponentModel.Win32Exception();
            return elevated != 0;
        } finally {
            if (token != IntPtr.Zero) CloseHandle(token);
            CloseHandle(process);
        }
    }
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
& {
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

# The registered, verified reader helper is a distinct invocation from the
# older portable menu path above. Exercise it with the real stable candidate
# and a disposable older installation. A hosted runner may be elevated; in
# that case test the actual elevated worker in a real all-users installation,
# rather than weakening the production guard against an elevated relaunch.
& {
    $runnerElevated = [UpgradeTestDialog]::IsElevated($PID)
    Write-Host "Reader-helper test: runner elevated=$runnerElevated"
    $names = @("SteadfastPDF.exe")
    if ($Edition -eq "Classic") { $names += @("libsumatrapdf.dll", "PdfFilter.dll", "PdfPreview.dll", "sumatrapdf-tool.exe") }
    if ($runnerElevated) {
        $uninstall = Start-TestExe $installedExe @("-uninstall", "-silent", "-d", $installedDir)
        Assert-Exit $uninstall 0
        $deadline = (Get-Date).AddSeconds(30)
        while ((Test-Path "HKCU:\$key") -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 250 }
        if ((Test-Path "HKCU:\$key") -or (Test-Path "HKLM:\$key")) {
            throw "Could not remove the test-only per-user registration before the elevated-worker test."
        }
        $installedDir = Join-Path $root "machine installation"
        New-Item -ItemType Directory -Path $installedDir | Out-Null
        $installedExe = Join-Path $installedDir "SteadfastPDF.exe"
        $installMachine = Start-TestExe $oldExe @("-install", "-silent", "-all-users", "-no-desktop-shortcut", "-d", $installedDir)
        Assert-Exit $installMachine 0
        $registration = "HKLM:\$key"
        if (!(Test-Path -LiteralPath $registration) -or (Test-Path "HKCU:\$key")) {
            throw "The old version did not create an unambiguous machine registration."
        }
    } else {
        $registration = "HKCU:\$key"
        # Restore only the known test installation binaries from the verified
        # baseline archive. The existing per-user registration remains intact.
        foreach ($name in $names) {
            Copy-Item -LiteralPath (Join-Path (Split-Path -Parent $oldExe) $name) -Destination (Join-Path $installedDir $name) -Force
        }
    }
    $registeredDir = (Get-ItemProperty -LiteralPath $registration).InstallLocation
    if ($registeredDir.TrimEnd('\') -ine $installedDir.TrimEnd('\') -or
        (Get-FileHash -LiteralPath $installedExe).Hash -ne (Get-FileHash -LiteralPath $oldExe).Hash) {
        throw "The reader-helper test does not have the expected registered baseline."
    }
    # Keep the real test candidate intact: the reader's relauncher may
    # remove the copied updater after successful use.
    $autoCandidate = Join-Path $root "verified-reader-updater.exe"
    Copy-Item -LiteralPath $Candidate -Destination $autoCandidate
    $digest = "sha256:" + (Get-FileHash -LiteralPath $autoCandidate -Algorithm SHA256).Hash.ToLowerInvariant()
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $settings) | Out-Null
    "CheckForUpdates = false`r`nShowTips = false" | Set-Content -LiteralPath $settings -Encoding utf8
    $settingsBeforeReader = (Get-FileHash -LiteralPath $settings).Hash
    $auto = Start-TestExe $autoCandidate @("-upgrade-installed", "-install-dir", $installedDir, "-upgrade-installed-from-reader", $digest)
    if (!$runnerElevated) {
        Answer-Dialog $auto "OK" "Reader-helper confirmation" "Install and relaunch"
    }
    Assert-Exit $auto 0
    foreach ($name in $names) {
        $fresh = Join-Path (Split-Path -Parent $Candidate) $name
        $actual = Join-Path $installedDir $name
        if ((Get-FileHash -LiteralPath $fresh).Hash -ne (Get-FileHash -LiteralPath $actual).Hash) {
            throw "Verified reader helper did not replace $name."
        }
    }
    if ((Get-ItemProperty -LiteralPath $registration).InstallLocation.TrimEnd('\') -ine $installedDir.TrimEnd('\')) {
        throw "The reader-helper changed the installation registration."
    }
    if ($runnerElevated) {
        if ((Get-FileHash -LiteralPath $settings).Hash -ne $settingsBeforeReader) {
            throw "The elevated worker modified settings."
        }
        $running = @(Get-Process -Name "SteadfastPDF" -ErrorAction SilentlyContinue | Where-Object Path -eq $installedExe)
        if ($running.Count -ne 0) { throw "Elevated worker unexpectedly relaunched the reader." }
        Write-Host "PASS: verified reader helper updated the real machine installation under the elevated worker; no elevated reader relaunch."
    } else {
        $deadline = (Get-Date).AddSeconds(20)
        $reader = $null
        do {
            $reader = Get-Process -Name "SteadfastPDF" -ErrorAction SilentlyContinue | Where-Object Path -eq $installedExe | Select-Object -First 1
            if ($reader) { break }
            Start-Sleep -Milliseconds 200
        } while ((Get-Date) -lt $deadline)
        if (!$reader) { throw "Verified reader helper did not relaunch the same installed reader." }
        try {
            if ([UpgradeTestDialog]::IsElevated($reader.Id)) { throw "Reader relaunch was elevated." }
            if ((Get-Content -LiteralPath $settings -Raw) -notmatch "(?m)^CheckForUpdates\s*=\s*false\s*$") {
                throw "The relaunch lost the existing update preference."
            }
            Write-Host "PASS: verified reader helper updated and relaunched the same per-user installation without elevation."
        } finally {
            if (!$reader.HasExited) {
                $null = $reader.CloseMainWindow()
                if (!$reader.WaitForExit(5000)) { $reader.Kill() }
            }
        }
    }
}
