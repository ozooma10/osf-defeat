param(
    [string]$Starfield = 'C:\Program Files (x86)\Steam\steamapps\common\Starfield',
    [string]$VanillaScripts = 'C:\Modding\Starfield\PapyrusSource',
    [string]$Spriggit = 'C:\Modding\Starfield\Tools\Spriggit\Spriggit.CLI.exe',
    [switch]$Verify
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$scripts = Join-Path $repo 'dist\Scripts'
$source = Join-Path $scripts 'Source'
$compiler = Join-Path $Starfield 'Tools\Papyrus Compiler\PapyrusCompiler.exe'
$flags = Join-Path $VanillaScripts 'Starfield_Papyrus_Flags.flg'
# The compiler takes a directory for a batch, or a script name without its path.
# Compile the native interface and its three shipped consumers from the same source set.
& $compiler $source "-i=$source;$VanillaScripts" "-o=$scripts" "-f=$flags" -all
if ($LASTEXITCODE) { throw 'Core Papyrus compile failed' }
& $Spriggit deserialize -i (Join-Path $PSScriptRoot 'Plugin') -o (Join-Path $repo 'dist\OSFDefeatCore.esm') -d (Join-Path $Starfield 'Data')
if ($LASTEXITCODE) { throw 'Core plugin build failed' }
if ($Verify) {
    $readback = Join-Path $repo ('build\core-verify-' + [guid]::NewGuid().ToString('N'))
    & $Spriggit serialize -i (Join-Path $repo 'dist\OSFDefeatCore.esm') -o $readback -g Starfield -p Spriggit.Yaml.Starfield -v 0.40.1 -d (Join-Path $Starfield 'Data')
    if ($LASTEXITCODE) { throw 'Core ESM readback failed' }
    & python (Join-Path $PSScriptRoot 'verify_plugin.py') $readback
    if ($LASTEXITCODE) { throw 'Core ESM verification failed' }
}
