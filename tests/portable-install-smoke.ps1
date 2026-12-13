[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string] $PortableExe
)

$ErrorActionPreference = "Stop"
$PortableExe = (Resolve-Path $PortableExe).Path
if (-not (Test-Path -LiteralPath $PortableExe -PathType Leaf)) {
    throw "Portable executable not found: $PortableExe"
}

$root = Join-Path $env:RUNNER_TEMP ("SteadfastPDF-portable-smoke-" + [guid]::NewGuid().ToString("N"))
$portableDir = Join-Path $root "portable"
$installDir = Join-Path $root "installed"
$portableCopy = Join-Path $portableDir "SteadfastPDF.exe"
$uninstallKeyPath = "Software\Microsoft\Windows\CurrentVersion\Uninstall\SteadfastPDF"
$environmentKeyPath = "Environment"

function Invoke-SteadfastPDF([string] $Exe, [string[]] $Arguments) {
    # Quote every argument so paths remain a single argument even if the runner
    # temporary directory happens to contain spaces.
    $quoted = $Arguments | ForEach-Object { '"' + $_.Replace('"', '\"') + '"' }
    $process = Start-Process -FilePath $Exe -ArgumentList ($quoted -join " ") -Wait -PassThru -NoNewWindow
    return $process.ExitCode
}

function Get-UserPathFromRegistry {
    $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($environmentKeyPath)
    if ($null -eq $key) {
        return ""
    }
    try {
        return [string] $key.GetValue("Path", "", [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
    }
    finally {
        $key.Dispose()
    }
}

function Test-PathContainsInstallDir {
    $userPath = Get-UserPathFromRegistry
    foreach ($entry in $userPath.Split(";")) {
        if ($entry.TrimEnd("\") -ieq $installDir.TrimEnd("\")) {
            return $true
        }
    }
    return $false
}

function Test-UninstallKeyExists {
    $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($uninstallKeyPath)
    if ($null -eq $key) {
        return $false
    }
    $key.Dispose()
    return $true
}

try {
    New-Item -ItemType Directory -Path $portableDir, $installDir -Force | Out-Null
    Copy-Item -LiteralPath $PortableExe -Destination $portableCopy
    $portableHash = (Get-FileHash -LiteralPath $portableCopy -Algorithm SHA256).Hash

    Write-Host "Installing portable executable into $installDir"
    $installExit = Invoke-SteadfastPDF $portableCopy @(
        "-install-from-portable", "-silent", "-no-desktop-shortcut", "-d", $installDir
    )
    if ($installExit -ne 0) {
        throw "Portable installation failed with exit code $installExit"
    }

    $installedExe = Join-Path $installDir "SteadfastPDF.exe"
    if (-not (Test-Path -LiteralPath $installedExe -PathType Leaf)) {
        throw "Installed executable was not created: $installedExe"
    }
    if (-not (Test-UninstallKeyExists)) {
        throw "The per-user uninstall registry key was not created"
    }

    $registryKey = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($uninstallKeyPath)
    try {
        $registeredDir = [string] $registryKey.GetValue("InstallLocation", "")
    }
    finally {
        $registryKey.Dispose()
    }
    if ($registeredDir.TrimEnd("\") -ine $installDir.TrimEnd("\")) {
        throw "InstallLocation is '$registeredDir', expected '$installDir'"
    }
    if (-not (Test-PathContainsInstallDir)) {
        throw "The installation directory was not added to the current user's PATH"
    }
    if (-not (Test-Path -LiteralPath $portableCopy -PathType Leaf)) {
        throw "The original portable executable was removed during installation"
    }
    if ((Get-FileHash -LiteralPath $portableCopy -Algorithm SHA256).Hash -ne $portableHash) {
        throw "The original portable executable was modified during installation"
    }

    Write-Host "Verifying that a second portable-install attempt is rejected"
    $repeatExit = Invoke-SteadfastPDF $portableCopy @(
        "-install-from-portable", "-silent", "-no-desktop-shortcut", "-d", $installDir
    )
    if ($repeatExit -eq 0) {
        throw "A second portable-install attempt unexpectedly succeeded despite the registered installation"
    }

    Write-Host "Uninstalling the test installation"
    $uninstallExit = Invoke-SteadfastPDF $installedExe @("-uninstall", "-silent", "-d", $installDir)
    if ($uninstallExit -ne 0) {
        throw "Silent uninstallation failed with exit code $uninstallExit"
    }

    # The release uninstaller may relaunch itself from the temporary directory.
    $deadline = [DateTime]::UtcNow.AddSeconds(30)
    do {
        $keyExists = Test-UninstallKeyExists
        $pathExists = Test-PathContainsInstallDir
        if (-not $keyExists -and -not $pathExists) {
            break
        }
        Start-Sleep -Milliseconds 250
    } while ([DateTime]::UtcNow -lt $deadline)

    if (Test-UninstallKeyExists) {
        throw "The uninstall registry key remains after uninstallation"
    }
    if (Test-PathContainsInstallDir) {
        throw "The installation directory remains in the current user's PATH after uninstallation"
    }
    if (-not (Test-Path -LiteralPath $portableCopy -PathType Leaf)) {
        throw "Uninstallation removed the original portable executable"
    }

    Write-Host "Portable installation smoke test passed."
}
finally {
    # The runner is disposable. Remove the test files without touching any
    # user profile or installation outside this unique temporary directory.
    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
}
