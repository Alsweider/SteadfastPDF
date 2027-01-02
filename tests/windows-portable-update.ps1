# Run in a private directory on the disposable hosted VM. The parent
# supplies only the verified baseline files and the current build.
$ErrorActionPreference = 'Stop'
if ($PSScriptRoot -notmatch '^[A-Za-z]:\\sfp-test-[a-f0-9]{12}$') { throw 'Expected disposable fixture.' }
$root = $PSScriptRoot
$log = Join-Path $root 'result.txt'
try {
    $env:TEMP = $env:TMP = $root
    . "$root\windows-upgrade-ui.ps1"
    if ([UpgradeTestDialog]::IsElevated($PID)) { throw "Portable test requires a standard user." }
    $dir = Join-Path $root 'portable copy'
    $exe = Join-Path $dir 'MyReader.exe'
    $helper = Join-Path $root 'sumB123.tmp.exe'
    $settings = Join-Path $dir 'SumatraPDF-settings.txt'
    $note = Join-Path $dir 'notes.txt'
    "OfflineMode = true`r`nCheckForUpdates = false`r`nSaveSessionInterval = 17" | Set-Content $settings -Encoding ascii
    'preserve' | Set-Content $note
    $digest = 'sha256:' + (Get-FileHash $helper).Hash.ToLowerInvariant()
    $cli = @('-upgrade-portable-copy', $exe, '-upgrade-installed-from-reader', $digest)
    function Get-Snapshot {
        Get-ChildItem -LiteralPath $dir -File -Force | Sort-Object Name | ForEach-Object {
            $_.Name + ':' + (Get-FileHash -LiteralPath $_.FullName).Hash
        }
    }

    $before = @(Get-Snapshot)
    $bad = Start-TestExe $helper @('-upgrade-portable-copy', $exe, '-upgrade-installed-from-reader', ('sha256:' + ('0' * 64)))
    Assert-Exit $bad 1
    if (Compare-Object $before @(Get-Snapshot)) { throw "Digest rejection changed the portable folder." }
    'PASS wrong digest' | Add-Content $log

    # Classic commits its four companions before the EXE. Deny only deletion
    # of the EXE, so this exercises rollback after staging and replacement.
    $lock = [IO.File]::Open($exe, 'Open', 'Read', 'ReadWrite')
    try {
        $blocked = Start-TestExe $helper $cli
        Answer-Dialog $blocked 'OK' 'Confirm locked update' $exe
        Answer-Dialog $blocked 'OK' 'Locked reader' 'MoveFileExW: MyReader.exe'
        Assert-Exit $blocked 1
    } finally { $lock.Dispose() }
    if (Compare-Object $before @(Get-Snapshot)) { throw "Rollback changed the portable folder." }
    'PASS rollback after lock on last file' | Add-Content $log

    $apply = Start-TestExe $helper $cli
    Answer-Dialog $apply 'OK' 'Portable update' $exe
    Assert-Exit $apply 0
    $deadline = (Get-Date).AddSeconds(20)
    do {
        $reader = Get-Process -Name MyReader -ErrorAction SilentlyContinue | Where-Object Path -eq $exe | Select-Object -First 1
        if ($reader -and !(Test-Path $helper)) { break }
        Start-Sleep -Milliseconds 250
    } while ((Get-Date) -lt $deadline)
    if (!$reader) { throw 'Reader did not relaunch.' }
    try {
        Start-Sleep -Seconds 3
        if ($reader.HasExited -or [UpgradeTestDialog]::IsElevated($reader.Id)) { throw 'Unexpected reader exit or elevation.' }
        if (Test-Path $helper) { throw 'Temporary updater still present.' }
        if ((Get-Content $settings -Raw) -notmatch '(?m)^SaveSessionInterval\s*=\s*17\s*$' -or
            (Get-Content $note) -ne 'preserve') { throw 'Portable data changed.' }
    } finally {
        if (!$reader.HasExited) {
            $null = $reader.CloseMainWindow()
            if (!$reader.WaitForExit(5000)) { $reader.Kill() }
        }
    }
    'PASS portable relaunch, preferences and cleanup' | Add-Content $log
} catch {
    $_.Exception.Message | Add-Content $log
    exit 1
}
