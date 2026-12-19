param()

$ErrorActionPreference = "Stop"

$projectRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot ".."))
$manifestPath = Join-Path $projectRoot "portfolio/portfolio_manifest.json"
$manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json

if ($manifest.format -ne "AzureRender portfolio evidence v2") {
    throw "Unsupported portfolio manifest format: $($manifest.format)"
}
if (-not $manifest.publicAssetsOnly) {
    throw "Portfolio manifest must be public-assets-only."
}

$captureEvidence = @{}
foreach ($artifact in $manifest.artifacts) {
    $relativePath = [string]$artifact.path
    if ($relativePath -match '(^|/)(assets_private|captures)(/|$)') {
        throw "Forbidden portfolio path: $relativePath"
    }
    $absolutePath = [System.IO.Path]::GetFullPath(
        (Join-Path $projectRoot $relativePath))
    if (-not $absolutePath.StartsWith(
            $projectRoot + [System.IO.Path]::DirectorySeparatorChar,
            [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Portfolio path escapes project root: $relativePath"
    }
    $file = Get-Item -LiteralPath $absolutePath
    if ($file.Length -ne [long]$artifact.bytes) {
        throw "Size mismatch: $relativePath"
    }
    $actualHash = (Get-FileHash -LiteralPath $absolutePath -Algorithm SHA256).Hash
    if ($actualHash -ne [string]$artifact.sha256) {
        throw "SHA-256 mismatch: $relativePath"
    }
    if ($artifact.captureId) {
        $evidence = [string]$artifact.captureEvidencePath
        if ($evidence -notin $manifest.evidence) {
            throw "Unlisted capture evidence: $relativePath"
        }
        if (-not $captureEvidence.ContainsKey($evidence)) {
            $proof = [System.IO.Path]::GetFullPath((Join-Path $projectRoot $evidence))
            if (-not $proof.StartsWith($projectRoot + [System.IO.Path]::DirectorySeparatorChar,
                                       [System.StringComparison]::OrdinalIgnoreCase)) {
                throw "Capture evidence outside project: $evidence"
            }
            $captureEvidence[$evidence] = @{
                Hash = (Get-FileHash -LiteralPath $proof -Algorithm SHA256).Hash
                Data = Get-Content -LiteralPath $proof -Raw -Encoding UTF8 | ConvertFrom-Json
            }
        }
        $record = $captureEvidence[$evidence]
        $capture = $record.Data.captures.($artifact.captureId)
        $output = $capture.outputs.$relativePath
        if ($record.Hash -ne $artifact.captureEvidenceHash -or
            $capture.runtimeHash -ne $artifact.runtimeHash -or
            $capture.captureManifestHash -ne $artifact.captureManifestHash -or
            $capture.captureParameters.capturedFrames -ne $artifact.captureFrames -or
            $output.sha256 -ne $actualHash -or $output.frame -ne $artifact.captureFrame -or
            $output.frame -lt 0 -or $output.frame -ge $artifact.captureFrames) {
            throw "Capture evidence mismatch: $relativePath"
        }
        if ($relativePath -like '*.webp' -and (
            $artifact.sourcePngSha256 -notmatch '^[0-9a-f]{64}$' -or
            $artifact.rgbaSha256 -notmatch '^[0-9a-f]{64}$' -or
            $output.sourcePngSha256 -ne $artifact.sourcePngSha256 -or
            $output.rgbaSha256 -ne $artifact.rgbaSha256)) {
            throw "Missing or inconsistent source frame for WebP: $relativePath"
        }
    }
}

foreach ($evidencePath in $manifest.evidence) {
    $absolutePath = [System.IO.Path]::GetFullPath(
        (Join-Path $projectRoot ([string]$evidencePath)))
    if (-not (Test-Path -LiteralPath $absolutePath -PathType Leaf)) {
        throw "Missing evidence file: $evidencePath"
    }
    Get-Content -LiteralPath $absolutePath -Raw | ConvertFrom-Json | Out-Null
}

Write-Output (
    "Portfolio verified: {0} public artifacts, {1} evidence files" -f `
        $manifest.artifacts.Count, $manifest.evidence.Count)
