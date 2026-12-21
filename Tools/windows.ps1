param(
    [Parameter(Mandatory, Position = 0)]
    [ValidateSet('build', 'play')]
    [string] $Action,

    [string] $EngineRoot = $env:UE_ROOT,

    [string[]] $UnrealArgs
)

$ErrorActionPreference = 'Stop'

if ($Action -eq 'build' -and $UnrealArgs.Count -gt 0) {
    throw '-UnrealArgs is only supported by the play command.'
}

if (-not $EngineRoot) {
    $EngineRoot = Get-ItemPropertyValue -LiteralPath 'HKLM:\SOFTWARE\EpicGames\Unreal Engine\5.9' -Name InstalledDirectory -ErrorAction SilentlyContinue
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
