param(
  [Parameter(Mandatory = $true)]
  [string]$Archive,

  [Parameter(Mandatory = $true)]
  [ValidateSet("Classic", "NG")]
  [string]$Kind
)

$ErrorActionPreference = "Stop"

if (!(Test-Path $Archive -PathType Leaf)) {
  throw "Package archive not found: $Archive"
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::OpenRead((Resolve-Path $Archive))

try {
  $actual = @(
    $zip.Entries |
      Where-Object { !$_.FullName.EndsWith("/") } |
      ForEach-Object { $_.FullName.Replace([char]92, [char]47) } |
      Sort-Object
  )

  $required = if ($Kind -eq "NG") {
    @(
      "SteadfastPDF/SteadfastPDF.exe"
    )
  } else {
    @(
      "SteadfastPDF/SteadfastPDF.exe",
      "SteadfastPDF/libsumatrapdf.dll",
      "SteadfastPDF/PdfFilter.dll",
      "SteadfastPDF/PdfPreview.dll",
      "SteadfastPDF/sumatrapdf-tool.exe"
    )
  }

  $expected = @($required | Sort-Object)
  $missing = @($expected | Where-Object { $_ -notin $actual })
  $unexpected = @($actual | Where-Object { $_ -notin $expected })

  if ($missing.Count -gt 0) {
    throw "Package is missing required entries: $($missing -join ', ')"
  }
  if ($unexpected.Count -gt 0) {
    throw "Package contains unexpected entries: $($unexpected -join ', ')"
  }

  foreach ($entryName in $expected) {
    $entry = $zip.GetEntry($entryName)
    if (!$entry -or $entry.Length -le 0) {
      throw "Package entry is missing or empty: $entryName"
    }
  }

  Write-Host "Verified $Kind package: $Archive"
  $zip.Entries |
    Where-Object { !$_.FullName.EndsWith("/") } |
    Sort-Object FullName |
    ForEach-Object { Write-Host ("  {0} ({1:N0} bytes)" -f $_.FullName, $_.Length) }
}
finally {
  $zip.Dispose()
}
