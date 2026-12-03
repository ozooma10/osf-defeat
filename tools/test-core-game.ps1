#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('CoreOnly','Accepted','CannotStart','Companion','CompanionContested','Custody','RepeatShip','RepeatLocal','CustodyNoBounty','RepeatRefuge')][string]$Case,
    [string]$Harness = (Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'OSF Test Harness'),
    [string]$Surrender = (Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'OSF Surrender')
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
foreach ($module in 'Common','Environment','Reports') { . (Join-Path $Harness "scripts/$module.ps1") }
$mode = @{CoreOnly=0; Accepted=1; CannotStart=2; Companion=3; Custody=4; RepeatShip=5; RepeatLocal=6; CustodyNoBounty=7; RepeatRefuge=8; CompanionContested=9}[$Case]
$packed = $Case -in 'Accepted','CannotStart'
$coreOutcome = $mode -ge 3
$probeClass = if ($coreOutcome) { 'OSFDefeatCoreOutcomeProbe' } else { 'OSFSurrenderAirlockProbe' }
$userLog = if ($coreOutcome) { 'OSFDefeatCoreTest' } else { 'OSFSurrenderAirlockTest' }
$script:ArtifactRoot = Join-Path $repo 'build/game-aftermath'
$script:Config.SourceProfile = 'Default'
$lock = [IO.File]::Open((Join-Path $Harness 'state/runner.lock'),'OpenOrCreate','ReadWrite','None')
try {
    if (@(Get-GameProcess).Count -or @(Get-Process ModOrganizer -ErrorAction SilentlyContinue).Count) {
        throw '[blocked] Another game or MO2 session is running.'
    }
    $null = Start-RunArtifacts "Defeat-$Case"
    $result = 'blocked'
    $message = 'Staging the candidate'
    $profileName = 'OSF Defeat ' + $script:Run.id
    $script:Config.TestProfile = $profileName
    $script:ProfileRoot = Join-Path $script:Config.MO2 ('profiles/' + $profileName)
    $script:StateRoot = Join-Path $script:Run.path 'state'
    $script:SaveRoot = Join-Path $script:GameDocuments ('OSFTestingFixture/' + $script:Run.id)
    $script:HarnessModName = $profileName
    $script:AutoLoadModName = $profileName
    $mod = Join-Path $script:ModRoot $profileName
    try {
        New-TemporaryMO2Directory profiles $script:ProfileRoot
        New-TemporaryMO2Directory mods $mod
        $source = Join-Path $script:Config.MO2 ('profiles/' + $script:Config.SourceProfile)
        Get-ChildItem -LiteralPath $source -File | Copy-Item -Destination $script:ProfileRoot
        foreach ($directory in $script:ProfileRoot,$script:SaveRoot) {
            Write-JsonFile (Join-Path $directory '.osf-test-harness.json') @{harnessRoot=$script:HarnessRoot}
        }
        $script:Run.saveDirectory = $script:SaveRoot
        Copy-Tree (Join-Path $script:ModRoot 'Auto Load') $mod
        Copy-Tree (Join-Path $repo 'dist') $mod
        $script:Run.corePayload = @{}
        foreach ($file in 'OSFDefeatCore.esm','Scripts/OSFDefeatCoreAssessment.pex','Scripts/OSFDefeatCoreAftermath.pex','Scripts/OSFDefeatCoreRecovery.pex') {
            $script:Run.corePayload[$file] = (Get-FileHash -LiteralPath (Join-Path $mod $file)).Hash
        }
        if ($packed) {
            foreach ($directory in 'Scripts','SFSE') { Copy-Tree (Join-Path $Surrender $directory) (Join-Path $mod $directory) }
            Copy-Item -LiteralPath (Join-Path $Surrender 'OSFSurrender.esp') -Destination $mod
        }
        $plugins = Join-Path $mod 'SFSE/Plugins'
        # A directly installed multiplayer client is visible through every MO2
        # profile. SFSE ignores 64-bit libraries without an SFSE version export.
        # Shadow it in this one disposable mod and verify the running process.
        $looseClient = 'ConstellationClient.dll'
        if (Test-Path -LiteralPath (Join-Path $script:Config.Game "Data/SFSE/Plugins/$looseClient")) {
            Copy-Item -LiteralPath (Join-Path ([Environment]::SystemDirectory) 'version.dll') -Destination (Join-Path $plugins $looseClient)
        }
        Copy-Item -LiteralPath (Join-Path $Harness 'build/bin/OSFTestHarness.dll') -Destination $plugins
        Push-Location $repo
        try {
            & xmake build -y osfdefeat-runtime-tests
            if ($LASTEXITCODE) { throw 'Instrumented Defeat build failed' }
        } finally { Pop-Location }
        Copy-Item -LiteralPath (Join-Path $repo 'build/tests/runtime/OSF Defeat.dll') -Destination $plugins
        $runtime = Join-Path $repo 'tests/runtime/papyrus'
        $probe = if ($coreOutcome) { Join-Path $repo 'tests/aftermath' } else { Join-Path $Surrender 'tests/airlock' }
        $vanilla = Join-Path (Split-Path $repo -Parent) 'PapyrusSource'
        $sources = Join-Path $script:Run.path 'probe-source'
        [IO.Directory]::CreateDirectory($sources) | Out-Null
        $importDirs = @($sources,(Join-Path $repo 'dist/Scripts/Source'),$vanilla)
        if (!$coreOutcome) { $importDirs += Join-Path $Surrender 'Scripts/Source' }
        $imports = $importDirs -join ';'
        foreach ($psc in (Join-Path $runtime 'OSFDefeatAcceptanceProbe.psc'),(Join-Path $probe ($probeClass + '.psc'))) {
            Copy-Item -LiteralPath $psc -Destination $sources
        }
        if ($Case -eq 'Accepted') {
            # The real choice dialog pauses the observer. Give it time to read the
            # live pressure, both inventories and equipped items before Show().
            $airlockSource = Join-Path $Surrender 'Scripts/Source/OSFSurrenderAirlock.psc'
            $opening = [IO.File]::ReadAllText($airlockSource)
            $show = '    Int choice = AirlockChoices.Show()'
            if ([regex]::Matches($opening,[regex]::Escape($show)).Count -ne 1) { throw 'The airlock choice site changed' }
            $instrumented = Join-Path $sources 'OSFSurrenderAirlock.psc'
            [IO.File]::WriteAllText($instrumented,$opening.Replace($show,"    Utility.Wait(15.0)`r`n" + $show))
            $script:Run.acceptanceObservation = @{
                preMenuPauseSeconds=15
                sourceHash=(Get-FileHash $airlockSource).Hash
                instrumentedSourceHash=(Get-FileHash $instrumented).Hash
                shippedPexHash=(Get-FileHash (Join-Path $mod 'Scripts/OSFSurrenderAirlock.pex')).Hash
            }
        }
        & (Join-Path $script:Config.Game 'Tools/Papyrus Compiler/PapyrusCompiler.exe') $sources "-i=$imports" "-o=$(Join-Path $mod 'Scripts')" "-f=$(Join-Path $vanilla 'Starfield_Papyrus_Flags.flg')" -all
        if ($LASTEXITCODE) { throw 'Live probe compilation failed' }
        $allowed = @('Address Library for SFSE Plugins','OSF Animation')
        $mods = @(Get-Content (Join-Path $source 'modlist.txt') | ForEach-Object {
            if ($_.StartsWith('+') -or $_.StartsWith('-')) {
                $name = $_.Substring(1)
                if ($name -in $allowed) { '+' + $name } else { '-' + $name }
            } else { $_ }
        })
        [IO.File]::WriteAllLines((Join-Path $script:ProfileRoot 'modlist.txt'),[string[]](@('+' + $profileName) + $mods))
        foreach ($list in 'plugins.txt','loadorder.txt') {
            $entries = @('OSFDefeatCore.esm')
            if ($packed) { $entries += 'OSFSurrender.esp' }
            if ($list -eq 'plugins.txt') { $entries = @($entries | ForEach-Object { '*' + $_ }) }
            [IO.File]::WriteAllLines((Join-Path $script:ProfileRoot $list),[string[]]$entries)
        }
        foreach ($relative in 'SFSE/OSFDefeat','SFSE/Plugins/OSF Defeat.dll','OSFDefeatCore.esm','OSFSurrender.esp','SFSE/Plugins/OSFDefeatTest.json') {
            if (Test-Path (Join-Path $script:Config.MO2 ('overwrite/' + $relative))) { throw "[blocked] Shared overwrite contains $relative" }
        }
        $ini = Join-Path $script:ProfileRoot 'settings.ini'
        Set-IniValue $ini 'General' 'LocalSaves' 'false'
        Set-IniValue $ini 'General' 'LocalSettings' 'true'
        Set-IniValue $ini 'custom_overwrites' ($script:Config.Executable.Replace(' ','%20')) $profileName
        foreach ($name in 'Starfield.ini','StarfieldCustom.ini') {
            $ini = Join-Path $script:ProfileRoot $name
            Set-IniValue $ini 'General' 'sLocalSavePath' ([IO.Path]::GetRelativePath($script:GameDocuments,$script:SaveRoot)+'\')
            foreach ($key in 'bEnableLogging','bEnableTrace') { Set-IniValue $ini 'Papyrus' $key '1' }
        }
        $ini = Join-Path $script:ProfileRoot 'StarfieldCustom.ini'
        Set-IniValue $ini 'Archive' 'bInvalidateOlderFiles' '1'
        Set-IniValue $ini 'Archive' 'sResourceDataDirsFinal' ''
        foreach ($key in 'bSaveOnPause','bSaveOnTravel','bSaveOnWait','bSaveOnRest') { Set-IniValue (Join-Path $script:ProfileRoot 'StarfieldPrefs.ini') 'GamePlay' $key '0' }
        $null = Start-TestGame -RequiredTestMods (@($profileName) + $allowed)
        $loadedModules = @((Get-OwnedGame).Modules | Select-Object -ExpandProperty ModuleName)
        Assert-Test ($loadedModules -contains 'OSF Defeat.dll' -and $loadedModules -contains 'OSF Animation.dll' -and $loadedModules -notcontains $looseClient) 'Defeat and Animation loaded with the loose multiplayer client excluded' $loadedModules.Count
        if (!$coreOutcome) {
            $null = Invoke-ConsoleCommand 'coc LC126MoonbaseExt04'
            $null = Wait-Observed 'loaded the Luna moonbase exterior' { Get-GameState } { param($state) $state.loaded -and !$state.snapshotStale -and $state.cellFormId -eq 2303994 } 40
        }
        $log = Join-Path $script:GameDocuments "Logs/Script/User/$userLog.0.log"
        $start = [datetime]::UtcNow
        $nonce = [guid]::NewGuid().ToString('N')
        $null = Invoke-ConsoleCommand ('cgf "{0}.Case" {1} "{2}"' -f $probeClass,$mode,$nonce)
        $line = Wait-Observed "fresh result for $Case" {
            if (-not (Get-OwnedGame)) { throw '[failed] Starfield exited before the probe recorded an outcome.' }
            if ((Test-Path -LiteralPath $log) -and (Get-Item -LiteralPath $log).LastWriteTimeUtc -ge $start) {
                Get-Content -LiteralPath $log -Tail 50 | Where-Object { $_ -match "RESULT mode=$mode passed=\w+ nonce=$nonce " } | Select-Object -Last 1
            }
        } { param($value) [bool]$value } $(if ($coreOutcome) { 180 } else { 100 })
        $script:Run.observation = $line
        if ($line -notmatch 'passed=(true|1)\b') { throw "[failed] $line" }
        if ($coreOutcome) {
            $nativeLog = Join-Path $script:Run.logs 'OSF Defeat.log'
            $expectedLosses = if ($Case -like 'Repeat*') { 2 } else { 1 }
            $script:Run.lethalHits = @(Select-String -LiteralPath $nativeLog -SimpleMatch 'registered defeated actor 00000014' | Select-Object -ExpandProperty Line)
            if ($script:Run.lethalHits.Count -ne $expectedLosses) { throw "[failed] Expected $expectedLosses registered player defeats; found $($script:Run.lethalHits.Count)" }
        }
        if ($Case -eq 'Accepted') {
            $trace = Join-Path $script:GameDocuments 'Logs/Script/Papyrus.0.log'
            $script:Run.handoffEvidence = Wait-Observed 'one accepted offer reached the sealed chamber' {
                $claims = @(Select-String -LiteralPath $trace -SimpleMatch '[OSFSurrender] airlock offer accepted: ')
                if ($claims.Count -eq 1) {
                    $ownerToken = ($claims[0].Line -split 'airlock offer accepted: ',2)[1].Trim()
                    $staged = Select-String -LiteralPath $trace -SimpleMatch ("airlock chamber sealed, loaner equipped and original in case: " + $ownerToken)
                    if ($staged) { @($claims[0].Line,$staged.Line) }
                }
            } {param($lines) @($lines).Count -eq 2} 10
        }
        if ($Case -eq 'CannotStart') {
            $nativeLog = Join-Path $script:Run.logs 'OSF Defeat.log'
            $papyrusLog = Join-Path $script:GameDocuments 'Logs/Script/Papyrus.0.log'
            $script:Run.declineEvidence = Wait-Observed 'the airlock explicitly declined before staging' {
                foreach ($path in $nativeLog,$papyrusLog) {
                    if ((Test-Path -LiteralPath $path) -and (Get-Item $path).LastWriteTimeUtc -ge $start) {
                        Select-String -LiteralPath $path -Pattern "osfsurrender.surface.airlock.*quest declined before acceptance|\[OSFSurrender\] airlock offer declined before staging" | Select-Object -Last 1 -ExpandProperty Line
                    }
                }
            } {param($lines) [bool]$lines} 8
        }
        $message = $line
        $result = 'passed'
    } catch {
        $message = $_.Exception.Message
        if ($message -match '^\[failed\]') { $result = 'failed' }
        throw
    } finally {
        foreach ($file in 'Papyrus.0.log',"User/$userLog.0.log") {
            $logFile = Join-Path $script:GameDocuments ('Logs/Script/' + $file)
            if ((Test-Path -LiteralPath $logFile) -and (Get-Item $logFile).LastWriteTimeUtc -ge [datetime]::Parse($script:Run.startedAt).ToUniversalTime()) {
                Copy-Item -LiteralPath $logFile -Destination $script:Run.path
            }
        }
        try { Stop-TestGame } finally { Finish-RunArtifacts $result $message }
    }
} finally { $lock.Dispose() }
