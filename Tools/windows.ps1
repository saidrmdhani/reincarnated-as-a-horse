param(
    [Parameter(Mandatory, Position = 0)]
    [ValidateSet('build', 'play')]
    [string] $Action,

    [string] $EngineRoot = $env:UE_ROOT,

    [string[]] $UnrealArgs
)

$ErrorActionPreference = 'Stop'

if (-not $EngineRoot) {
    $EngineRoot = Get-ItemPropertyValue -LiteralPath 'HKLM:\SOFTWARE\EpicGames\Unreal Engine\5.9' -Name InstalledDirectory -ErrorAction SilentlyContinue
}
if (-not $EngineRoot) {
    $manifestDirectory = Join-Path $env:ProgramData 'Epic/EpicGamesLauncher/Data/Manifests'
    foreach ($file in (Get-ChildItem -LiteralPath $manifestDirectory -Filter '*.item' -File -ErrorAction SilentlyContinue)) {
        $manifest = Get-Content -LiteralPath $file.FullName -Raw | ConvertFrom-Json
        if ($manifest.AppName -eq 'UE_5.9' -and -not $manifest.bIsIncompleteInstall) {
            $EngineRoot = $manifest.InstallLocation
            break
        }
    }
}
if (-not $EngineRoot) {
    throw 'Unreal Engine 5.9 was not found. Set UE_ROOT or pass -EngineRoot with the directory containing Engine.'
}

$project = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../ReincarnatedAsAHorse.uproject')).Path
if ($Action -eq 'build') {
    $launcher = Join-Path $EngineRoot 'Engine/Build/BatchFiles/Build.bat'
    $launchArgs = @('ReincarnatedAsAHorseEditor', 'Win64', 'Development', "-Project=$project", '-WaitMutex')
} else {
    $launcher = Join-Path $EngineRoot 'Engine/Binaries/Win64/UnrealEditor.exe'
    $launchArgs = @(
        $project
        '-game'
        '-NoSteam'
        '-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False'
    )
}

if (-not (Test-Path -LiteralPath $launcher -PathType Leaf)) {
    throw "Missing Unreal executable: $launcher"
}

& $launcher @launchArgs @UnrealArgs
exit $LASTEXITCODE
