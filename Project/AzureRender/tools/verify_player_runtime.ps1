param(
    [Parameter(Mandatory = $true)][string]$Executable,
    [Parameter(Mandatory = $true)][string]$OutputDirectory
)

$ErrorActionPreference = "Stop"
& (Join-Path $PSScriptRoot "cli/release/verify_player_runtime.ps1") @PSBoundParameters
