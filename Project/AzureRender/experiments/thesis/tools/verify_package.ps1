$ErrorActionPreference = 'Stop'
$manifest = Get-Content -Raw -LiteralPath "$PSScriptRoot/manifest.json" | ConvertFrom-Json
if ($manifest.version -ne 1) { throw 'Unknown package format' }
$files = @($manifest.files.PSObject.Properties)
foreach ($file in $files) {
    if ($file.Name -match '(^/|:|\.\.)') { throw 'Invalid path' }
    $actual = Get-FileHash -LiteralPath (Join-Path $PSScriptRoot $file.Name) -Algorithm SHA256
    if ($actual.Hash -ne $file.Value) { throw "Digest mismatch $($file.Name)" }
}
Write-Output "Verified $($files.Count) files."
