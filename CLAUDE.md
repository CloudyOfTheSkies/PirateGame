# OceanWorld: a pirate game

## What the game is
OceanWorld is a single-player open-world pirate game set in the Golden Age of Piracy, the early 1700s. You are a pirate on an
Earth-sized planet (12,742 km across by default) that is made procedurally from a seed. You come ashore at your home
village somewhere between 35 and 55 degrees north, and the whole planet is yours to explore: by sea, on foot, and by swimming
and diving.

The world:
- **Sea:** deep ocean, waves with swell and surf, foam, tides that come in and out over hours, a moon whose 17-22 day cycle
  brings bigger waves and tides at full moon, pack ice in the far north and south.
- **Land:** Earth-like continents and island chains with mountains grown by uplift and erosion, hills, rivers, lakes,
  beaches, deserts and snow. Climates run by latitude and height from the tropics to the polar ice.
- **Plants:** 186 kinds of trees, 55 bushes (many with berries) and 40 small plants and ferns, each where it really grows;
  layered woods with saplings, fallen logs and litter; seasons (12 of them; trees leaf, blossom, fruit and go bare); trees that
  age and seed, each near one with a trunk of its own.
- **Under the sea:** seagrass, kelp, wracks, mangroves, sargassum and coral reefs, by depth and warmth (no sea animals).
- **Weather:** clouds, rain only under the rain clouds, snow, wind; the player's clothes get wet.
- **Settlements:** hamlets, villages, towns and cities with forts, all buildings open to walk into, townsfolk, piers and
  quays with boats and ships moored at them. Their look follows the climate and the owners' wealth.
- **Ships:** sloops, schooners, brigantines, frigates, galleons and their boats, at anchor and under sail, riding the waves;
  the player can take the wheel of any of them (E) and sail with the wind; shipwrecks on beaches, reefs and the sea floor;
  buried treasure on islands near the equator.
- **Menus:** a main menu level, New Voyage (seed, world name, size, season, admin rights), game and player settings, a
  minimap and a big chart (M; L switches it to temperature or forest zones; admins can teleport from it), autosave on leaving.

**Period rule:** nothing past the 1700s: no later technology, buildings, ships or clothes. Buildings are made of what the
people there could get (local timber, stone, clay, reed, turf; bought-in brick, cut stone and glass only for the rich).

## The project
- Unreal Engine 5.9, project file `PirateGame.uproject`. The C++ module and targets are still called `IntroUnrealProject`
  (`Source/IntroUnrealProject`).
- Levels: `Content/Levels/MainMenu` (the default map) and `Content/Levels/OceanWorld` (the game). Generated assets live
  in `Content/OceanWorld`.
- Almost everything is made in code: the world at runtime, and the meshes, textures and materials by the asset commandlet
  (`-run=OceanWorld -<Step>`), which writes them into `Content/OceanWorld`.

Main code:
- World and terrain: `ProcWorldGenerator` (climate, continents `EarthMap`, heights, sea floor), `ProcLandTiles` (20 km
  tiles: mountains, erosion, rivers that wind along the lowest ground, lakes), `ProcNaniteTerrain`, `ProcRiverWater`.
- The world actor: `ProceduralOceanWorld` (streaming, foliage, ships, wrecks, the player, the tour and perf tests).
- Sea and sky: `OceanWaves`, `OceanWeather`, `OceanSkyCycle`, `OceanCalendar` (seasons, moon, tides), `OceanRainField`.
- Plants: `ProcPlantSpecies` (the table of species: climate, size, growth), `ProcPlantMeshes` and `ProcSpeciesModels.inl` (the
  models), `ProcForest` (where trees stand), `ProcPlantPlacement` (the layers under them), `OceanNearTrunks` (one-off trunks near
  the player), `OceanPlantLoader` (loads what grows near), `OceanPlantMap` (chart layers), `ProcWorldBuilders`, `ProcFarTrees`.
- Sea plants and corals: `OceanSeaPlants` (kinds, placing, streaming), `OceanSeaPlantModels`.
- Settlements: `OceanSettlements` (sites and layouts), `OceanBuilding*` (the building kit and its textures),
  `OceanSettlementStream`, `OceanWorldTowns`, `OceanTownsfolk`.
- Ships: `OceanShips` (specs, the actor), `OceanShipModels`, `OceanSailing` (floating, sailing, the helm), `OceanWrecks`.
- Treasure: `OceanTreasure`. Player: `ProcPirate`, `PirateLook`, `PirateWetComponent`.
- UI: `OceanMainMenu`, `OceanWorldMenu`, `OceanWorldHud`, `OceanWorldMap`, `OceanPixelUI`, `OceanCommandBox` (/ commands).
- Assets and checks: `OceanWorldAssetBuilder` (every generated asset and material), `OceanWorldCommandlet` (the steps and
  stats), `ProcTerrainStats`, `ProcTerrainTour`.

## Working rules
- **Never close or kill the user's Unreal editor.** Check for `UnrealEditor.exe` before building or running asset steps: an
  open editor holds the DLL. Ask the user to close it.
- **Build** from PowerShell:
  `& "C:\Program Files\Epic Games\UE_5.9\Engine\Build\BatchFiles\Build.bat" IntroUnrealProjectEditor Win64 Development "-Project=<path>\PirateGame.uproject" -WaitMutex -NoHotReloadFromIDE`.
  Only run asset steps after a build that succeeded: the old DLL would write old assets.
- **C4456** (a local name shadowing another) is an error here. MSVC refuses one string literal over about 16 K characters:
  split long shader code into pieces joined with `+`.
- **Every test run** of the game passes `-OceanWorldSaveSlot=<name>` and `-saveddirsuffix=<name>`, and its `Saved_<name>`
  folder is deleted afterwards. Log commandlet output to a file: piping it into `Select-Object -First N` kills the process.
- **Keep** `p.BodySetupSkipDDCThreshold` in `Config/DefaultEngine.ini`: it works round a UE 5.9 collision bug.
- **Commit only when the user asks.** Give the user written test steps, not screenshots.
- Runtime textures need `MakeUniqueObjectName` (a fixed name overwrites the old object while it is still drawn).
- In a material's custom HLSL, `ddx`/`ddy` can be a plain `0` in some shader stages: read them into a `float2`/`float3`
  variable first, never straight into a vector constructor.

## Asset steps (`UnrealEditor-Cmd.exe PirateGame.uproject -run=OceanWorld -<Step> -AllowCommandletRendering -unattended -nosplash`)
- `-Sea` (water, foam, moon, weather collection), `-Ground` (the terrain material), `-Rivers`, `-RainWet`, `-MainMenu`.
- `-Settlements` (buildings, their textures and material; 4 min), or `-Settlements -OnlyBuildings=Cart+Pump` (only the meshes
  named like these; seconds).
- `-Seasons` (plant materials, props, bushes, the level's foliage rows; about 1 min), `-TreeModels [-OnlyTrees=Oak+Birch]
  [-BareOnly]` (tree models, minutes per species), `-FarTrees`.
- `-Plants` (the level's plant rows and the bark textures; run it after `-Seasons`), `-TreeModels -Missing` (only models not there
  yet), `-SeaPlants [-OnlyKinds=Eelgrass+Wrack]` (30 s; needs `-Sea`), `-Ships` (ships and wrecks; under a minute; needs
  `-Settlements`).
- `-Build` rebuilds everything (slow). `-Weather` rebuilds the weather collection and the terrain material.

## Checks
- `-run=OceanWorld -TerrainStats` (rivers, erosion, tile cost, seams; `-StatsMaps=X,Y,S`, `-StatsViews=X,Y,D,A,U`,
  `-StatsProbe=X,Y`, `-StatsWoods=X,Y`), `-TownStats [-Seed=N]`, `-SeaStats`, `-SeaPlantStats [-Seed=N]`.
- The game with `/Game/Levels/OceanWorld -game -OceanWorldTour [-OceanWorldTourOnly=T1+M1+O2...]` takes screenshots of tour
  stops (`T` settlements, `M` mountains, `R` rivers, `O` sea, `A` sea plants, `N` ships and wrecks, `S` seasons, `V` far
  climates' woods, `X` forests, maps and treasure) into
  `Saved_<name>/Screenshots/OceanTour`.
- `-OceanWorldSailTest=Pier|Sea|Gale` boards and sails with the real keys and logs PASS or FAIL.
- `-OceanWorldGamePerf` flies four legs and prints frame times. Baseline (2026-12-20, 1600x900 off-screen): high 6.26 ms,
  zooming 14.54, close 9.41, gliding 10.07. Fly it with nothing else
  running, and never run two games at once: the graphics card runs out of memory.
- Packaging (not set up yet): buildings, sea plants, ships and wrecks are loaded by path only, so a packaged build needs
  `/Game/OceanWorld/Meshes` and `/Game/OceanWorld/Materials` in "Additional Asset Directories to Cook".
