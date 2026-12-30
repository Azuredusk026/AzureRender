param(
    [Parameter(Mandatory = $true)]
    [string]$Executable
)

$ErrorActionPreference = "Stop"
& (Join-Path $PSScriptRoot "cli/release/verify_windows_runtime.ps1") @PSBoundParameters
