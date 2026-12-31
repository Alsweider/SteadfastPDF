[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet("Classic", "NG")]
    [string] $Edition,
    [string] $Candidate,
    [switch] $ProbeOnly
)

$ErrorActionPreference = "Stop"
if ($env:GITHUB_ACTIONS -ne "true" -or $env:RUNNER_ENVIRONMENT -ne "github-hosted" -or !$env:RUNNER_TEMP) {
    throw "Standard-user upgrade validation is restricted to disposable GitHub-hosted Windows runners."
}
$principal = [Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
if (!$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw "The disposable runner needs administrative rights only to create a fresh non-administrator test account."
}

if (!$ProbeOnly) {
    if (!$Candidate) { throw "A candidate is required for the actual upgrade test." }
    $Candidate = (Resolve-Path -LiteralPath $Candidate).Path
}
$unique = [guid]::NewGuid().ToString("N")
$name = "SFP" + $unique.Substring(0, 12)
$root = Join-Path $env:PUBLIC ("SteadfastPDF-standard-user-" + $unique)
$bin = Join-Path $root "candidate"
$childTemp = Join-Path $root "temp"
New-Item -ItemType Directory -Path $root, $bin, $childTemp | Out-Null
if (Get-LocalUser -Name $name -ErrorAction SilentlyContinue) { throw "Test account already exists." }

# A fresh password exists only in this process and is never written to disk or
# printed. The account is removed at the end of the disposable runner job.
$password = ConvertTo-SecureString ("aA7!" + [guid]::NewGuid().ToString("N") + [guid]::NewGuid().ToString("N")) -AsPlainText -Force
$account = $null
$child = $null
try {
    $account = New-LocalUser -Name $name -Password $password -Description "SteadfastPDF standard-user test"
    $sid = $account.SID
    $users = Get-LocalGroup -SID "S-1-5-32-545"
    if (!(Get-LocalGroupMember -Group $users.Name | Where-Object SID -eq $sid)) {
        Add-LocalGroupMember -Group $users.Name -Member $account
    }
    $admins = Get-LocalGroup -SID "S-1-5-32-544"
    if (Get-LocalGroupMember -Group $admins.Name | Where-Object SID -eq $sid) {
        throw "The test user must not be an administrator."
    }

    # The standard user needs modification rights only inside this newly
    # created fixture directory. No repository or system-wide ACL changes.
    $rule = [Security.AccessControl.FileSystemAccessRule]::new(
        $sid, [Security.AccessControl.FileSystemRights]::Modify,
        [Security.AccessControl.InheritanceFlags]"ContainerInherit,ObjectInherit",
        [Security.AccessControl.PropagationFlags]::None,
        [Security.AccessControl.AccessControlType]::Allow)
    $acl = Get-Acl -LiteralPath $root
    $acl.AddAccessRule($rule)
    Set-Acl -LiteralPath $root -AclObject $acl

    if (!$ProbeOnly) {
        $names = @("SteadfastPDF.exe")
        if ($Edition -eq "Classic") { $names += @("libsumatrapdf.dll", "PdfFilter.dll", "PdfPreview.dll", "sumatrapdf-tool.exe") }
        foreach ($file in $names) {
            $src = Join-Path (Split-Path -Parent $Candidate) $file
            $dst = Join-Path $bin $file
            Copy-Item -LiteralPath $src -Destination $dst
            if ((Get-FileHash -LiteralPath $src).Hash -ne (Get-FileHash -LiteralPath $dst).Hash) {
                throw "Candidate file was changed while staging: $file"
            }
        }
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot "windows-upgrade-diagnostics.ps1") -Destination $root
    }

    $childScript = Join-Path $root "run-standard-user.ps1"
    @'
param([string] $Edition, [string] $ExpectedSid, [switch] $ProbeOnly)
$ErrorActionPreference = "Stop"
try {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = [Security.Principal.WindowsPrincipal]::new($identity)
    if ($identity.User.Value -ne $ExpectedSid -or $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw "The child process is not running as the fresh standard user."
    }
    # Start-Process with alternate credentials can inherit the caller's
    # environment. Resolve the loaded profile from the verified token's SID,
    # never from the runner administrator's inherited USERPROFILE.
    $profileKey = "HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\ProfileList\$ExpectedSid"
    $profileDir = (Get-ItemProperty -LiteralPath $profileKey -Name ProfileImagePath).ProfileImagePath
    if (!$profileDir -or !(Test-Path -LiteralPath $profileDir -PathType Container)) {
        throw "The standard-user profile is not loaded."
    }
    $env:USERPROFILE = $profileDir
    $env:HOME = $profileDir
    $env:HOMEDRIVE = [IO.Path]::GetPathRoot($profileDir).TrimEnd('\')
    $env:HOMEPATH = $profileDir.Substring($env:HOMEDRIVE.Length)
    $env:USERNAME = $identity.Name.Split('\')[-1]
    $env:USERDOMAIN = $identity.Name.Split('\')[0]
    $env:LOCALAPPDATA = Join-Path $profileDir "AppData\Local"
    $env:APPDATA = Join-Path $profileDir "AppData\Roaming"
    foreach ($pair in @(
        @([Environment+SpecialFolder]::UserProfile, $env:USERPROFILE),
        @([Environment+SpecialFolder]::LocalApplicationData, $env:LOCALAPPDATA),
        @([Environment+SpecialFolder]::ApplicationData, $env:APPDATA)
    )) {
        $resolved = [Environment]::GetFolderPath($pair[0])
        if ($resolved -ine $pair[1]) {
            throw "Windows returned a different profile folder for $($pair[0]): $resolved"
        }
    }
    # Verify actual write access in the same profile the test will use.
    $probe = Join-Path $env:LOCALAPPDATA ("SteadfastPDF-profile-probe-" + [guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Path $probe | Out-Null
    Remove-Item -LiteralPath $probe
    $env:RUNNER_TEMP = Join-Path $PSScriptRoot "temp"
    $env:TEMP = $env:RUNNER_TEMP
    $env:TMP = $env:RUNNER_TEMP
    # This script exists only in the guarded hosted-runner fixture.
    $env:GITHUB_ACTIONS = "true"
    $env:RUNNER_ENVIRONMENT = "github-hosted"
    Write-Output "Running as a verified non-administrator in a separate local profile."
    if ($ProbeOnly) { exit 0 }
    & (Join-Path $PSScriptRoot "windows-upgrade-diagnostics.ps1") -Edition $Edition -Candidate (Join-Path $PSScriptRoot "candidate\SteadfastPDF.exe") -Baseline "0.2.0" -CandidateVersion "0.2.1"
    exit 0
} catch {
    Write-Error ("{0}{1}{2}" -f $_, [Environment]::NewLine, $_.ScriptStackTrace) -ErrorAction Continue
    exit 1
}
'@ | Set-Content -LiteralPath $childScript -Encoding utf8

    $stdout = Join-Path $root "stdout.txt"
    $stderr = Join-Path $root "stderr.txt"
    $credential = [PSCredential]::new("$env:COMPUTERNAME\$name", $password)
    $pwsh = (Get-Command pwsh).Source
    $arguments = '-NoLogo -NoProfile -NonInteractive -File "{0}" -Edition {1} -ExpectedSid {2}' -f $childScript, $Edition, $sid.Value
    if ($ProbeOnly) { $arguments += " -ProbeOnly" }
    $child = Start-Process -FilePath $pwsh -ArgumentList $arguments -Credential $credential -LoadUserProfile -WorkingDirectory $root -RedirectStandardOutput $stdout -RedirectStandardError $stderr -WindowStyle Hidden -PassThru
    if (!$child.WaitForExit(900000)) { throw "The isolated standard-user integration test timed out." }
    Get-Content -LiteralPath $stdout
    if ((Get-Item -LiteralPath $stderr).Length -gt 0) { Get-Content -LiteralPath $stderr }
    if ($child.ExitCode -ne 0) { throw "The standard-user test exited with code $($child.ExitCode)." }
    $output = Get-Content -LiteralPath $stdout -Raw
    if ($ProbeOnly) {
        if ($output -notmatch "Running as a verified non-administrator in a separate local profile.") {
            throw "Standard-user profile preflight did not pass."
        }
        Write-Host "PASS: standard-user preflight."
        return
    }
    if ($output -notmatch "Reader-helper test: runner elevated=False" -or
        $output -notmatch "PASS: verified reader helper updated and relaunched the same per-user installation without elevation") {
        throw "The required real non-elevated update and relaunch were not demonstrated."
    }
    Write-Host "PASS: actual $Edition standard-user verified update and unelevated relaunch."
} finally {
    if ($child -and !$child.HasExited) { $child.Kill(); $child.WaitForExit() }
    if ($account) { Remove-LocalUser -SID $account.SID }
}
