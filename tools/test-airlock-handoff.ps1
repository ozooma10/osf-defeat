#requires -Version 7.2
[CmdletBinding()]
param(
    [string]$Surrender = (Join-Path $PSScriptRoot '../../OSF Surrender'),
    [string]$Report
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$pack = (Resolve-Path -LiteralPath $Surrender).Path
$rule = Join-Path $pack 'SFSE/OSFDefeat/Consequences/Player/osf-surrender-airlock.json'
if (-not (Test-Path -LiteralPath $rule -PathType Leaf)) { throw "Missing Surrender airlock rule at $rule" }
$oldPack = $env:OSF_DEFEAT_TEST_SURRENDER
$oldDeploy = $env:OSF_DEFEAT_SKIP_DEPLOY
$argsForTest = @()
if ($Report) { $argsForTest = @('--report', [IO.Path]::GetFullPath($Report)) }
Push-Location -LiteralPath $repo
try {
    $env:OSF_DEFEAT_TEST_SURRENDER = $pack
    $env:OSF_DEFEAT_SKIP_DEPLOY = '1'
    & xmake build -y osfdefeat-airlock-handoff
    if ($LASTEXITCODE) { throw "Cross-pack fixture build failed ($LASTEXITCODE)" }
    & (Join-Path $repo 'build/tests/osfdefeat-airlock-handoff.exe') @argsForTest
    if ($LASTEXITCODE) { throw "Cross-pack handoff failed ($LASTEXITCODE)" }
} finally {
    Pop-Location
    $env:OSF_DEFEAT_TEST_SURRENDER = $oldPack
    $env:OSF_DEFEAT_SKIP_DEPLOY = $oldDeploy
}
