param(
    [Parameter(Mandatory = $true)]
    [string]$CaptureDirectory,

    [Parameter(Mandatory = $true)]
    [string]$OutputPath,

    [string]$FfmpegExecutable
)

$ErrorActionPreference = "Stop"
& (Join-Path $PSScriptRoot "cli/release/encode_capture.ps1") @PSBoundParameters
