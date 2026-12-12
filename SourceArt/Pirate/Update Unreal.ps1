# After editing Pirate.blend: close the Unreal editor, then run this to put the changes into the game (about a minute).
# It exports the model and imports it, with its textures and cloth coat, as /Game/OceanWorld/Characters/SKM_OW_PirateBlender.
$art = $PSScriptRoot
$project = (Resolve-Path "$art\..\..\IntroUnrealProject.uproject").Path
$blender = Get-ChildItem "C:\Program Files\Blender Foundation\Blender 5*\blender.exe" | Sort-Object FullName | Select-Object -Last 1
if (Get-Process UnrealEditor -ErrorAction SilentlyContinue) { Write-Host "Close the Unreal editor first." -ForegroundColor Yellow; exit 1 }
& $blender.FullName --background --factory-startup "$art\Pirate.blend" --python "$art\Scripts\export_unreal.py" | Select-String "^EXPORT|Error" | ForEach-Object Line
& "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $project -run=OceanWorld -PirateBlender -unattended -nop4 -nosplash | Select-String "Blender pirate imported|Coat cloth:|LogOceanWorldBuild: Error" | ForEach-Object Line
