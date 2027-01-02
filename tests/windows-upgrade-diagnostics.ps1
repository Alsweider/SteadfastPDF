[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet("Classic", "NG")]
    [string] $Edition,
    [Parameter(Mandatory = $true)]
    [string] $Candidate,
    [ValidateSet("0.2.0", "0.3.0", "0.6.0")]
    [string] $Baseline = "0.3.0",
    [string] $CandidateVersion = "0.4.0",
    [switch] $TestPortable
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

. "$PSScriptRoot\windows-upgrade-ui.ps1"

function Assert-InstallLocation {
    $actual = (Get-ItemProperty -LiteralPath "HKCU:\$key").InstallLocation
    if ($actual.TrimEnd('\') -ine $installedDir.TrimEnd('\') -or (Test-Path "HKLM:\$key")) {
        throw "The installation scope or directory changed."
    }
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

# Only the disposable hosted VM guarded above. The Actions runner is
# elevated. Use a throwaway standard user so the portable test exercises
# the normal reader without changing its elevation checks.
if ($TestPortable) {
    if (![UpgradeTestDialog]::IsElevated($PID)) { throw 'Expected an elevated hosted runner.' }
    $id = [guid]::NewGuid().ToString('N').Substring(0, 12)
    $name = "sfp$id"
    $work = Join-Path "$env:SystemDrive\" "sfp-test-$id"
    $portable = Join-Path $work 'portable copy'
    $password = ConvertTo-SecureString ('T9!s' + [guid]::NewGuid().ToString('N')) -AsPlainText -Force
    $user = New-LocalUser -Name $name -Password $password -AccountExpires (Get-Date).AddHours(1)
    try {
        $users = Get-LocalGroup -SID 'S-1-5-32-545'
        if (!(Get-LocalGroupMember -Group $users | Where-Object { $_.SID -eq $user.SID })) {
            Add-LocalGroupMember -Group $users -Member $user
        }
        New-Item -ItemType Directory -Path $work, $portable | Out-Null
        $files = @('SteadfastPDF.exe')
        if ($Edition -eq 'Classic') {
            $files += @('libsumatrapdf.dll', 'PdfPreview.dll', 'PdfFilter.dll', 'sumatrapdf-tool.exe')
        }
        foreach ($file in $files) {
            $dest = if ($file -eq 'SteadfastPDF.exe') { 'MyReader.exe' } else { $file }
            Copy-Item -LiteralPath (Join-Path (Split-Path $oldExe) $file) -Destination (Join-Path $portable $dest)
        }
        Copy-Item -LiteralPath $Candidate -Destination (Join-Path $work 'sumB123.tmp.exe')
        Copy-Item -LiteralPath "$PSScriptRoot\windows-upgrade-ui.ps1", "$PSScriptRoot\windows-portable-update.ps1" -Destination $work
        $acl = Get-Acl -LiteralPath $work
        $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
            $user.SID, 'Modify', 'ContainerInherit, ObjectInherit', 'None', 'Allow'))
        Set-Acl -LiteralPath $work -AclObject $acl
        $credential = [pscredential]::new("$env:COMPUTERNAME\$name", $password)
        $probe = Start-Process -FilePath "$PSHOME\pwsh.exe" -Credential $credential -LoadUserProfile -WindowStyle Hidden -WorkingDirectory $work -PassThru -ArgumentList @(
            '-NoProfile', '-NonInteractive', '-File', "$work\windows-portable-update.ps1")
        if (!$probe.WaitForExit(150000)) { throw 'Portable test timed out.' }
        if (!(Test-Path -LiteralPath (Join-Path $work 'result.txt'))) {
            throw "Portable test produced no result (process exit code $($probe.ExitCode))."
        }
        Get-Content -LiteralPath (Join-Path $work 'result.txt')
        if ($probe.ExitCode -ne 0) { throw "Portable test failed ($($probe.ExitCode))." }
        foreach ($file in $files) {
            $dest = if ($file -eq 'SteadfastPDF.exe') { 'MyReader.exe' } else { $file }
            $fresh = Join-Path (Split-Path $Candidate) $file
            if ((Get-FileHash $fresh).Hash -ne (Get-FileHash (Join-Path $portable $dest)).Hash) {
                throw "Portable update did not install $file."
            }
        }
        Write-Host "PASS: $Edition portable $Baseline to $CandidateVersion, all $($files.Count) binaries match."
    } finally {
        Remove-LocalUser -SID $user.SID
        $password.Dispose()
    }
}
