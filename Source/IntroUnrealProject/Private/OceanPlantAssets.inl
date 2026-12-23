// The species table's plants as assets (included in OceanWorldAssetBuilder.cpp's anonymous namespace): their materials,
// their models (SM_OW_Tree_<Key>_NN, SM_OW_Plant_<Key>_NN, bare copies, fallen fruit) and their rows in the level's
// foliage table (ProcPlantSpecies.h, ProcPlantPlacement.h, OceanPlantLoader.h).

/** The bark instances, as BarkMaterial names them, and the unique trunks' own (OceanNearTrunks). */
const TCHAR* const GBarkInstances[] = { TEXT("MI_OW_Bark"), TEXT("MI_OW_Bark_Smooth"), TEXT("MI_OW_Bark_Plated"), TEXT("MI_OW_Bark_Scaly"),
	TEXT("MI_OW_Bark_Fibrous"), TEXT("MI_OW_Bark_Birch"), TEXT("MI_OW_Bark_Palm"), TEXT("MI_OW_Bark_Dead") };

/**
 * The plants' material instances that the tree materials do not make already: the bushes' and the rest of the trees'
 * leaves, the small plants' (by how they go with the seasons), the bark's room to draw a tree's foot in, and the
 * one-off trunks' bark.
 */
void BuildPlantMaterials(UMaterial* Veg)
{
	using ProcTextures::EVeins;
	auto Tex = [](const FString& TexName) { return LoadAsset<UTexture2D>(*(FString(TextureDir) / TexName + TEXT(".") + TexName)); };
	auto Leaf = [&](const TCHAR* Name, EVeins Type, float Kind, float Evergreen, float Wind, float Shrink, float FlowerTime, float Detail)
	{
		const FString Veins = FString(TEXT("T_OW_Leaf_")) + ProcTextures::VeinsName(Type);
		TMap<FName, float> Scalars = { { TEXT("Subsurface"), 0.75f }, { TEXT("Roughness"), 0.7f }, { TEXT("Specular"), 0.15f }, { TEXT("WindStrength"), Wind },
			{ TEXT("Flutter"), 0.12f }, { TEXT("DetailStrength"), Detail }, { TEXT("HueVariation"), 0.8f }, { TEXT("Bend"), Wind > 10.f ? 45.f : 0.f },
			{ TEXT("Warp"), Wind > 10.f ? 1.f : 0.f }, { TEXT("SeasonKind"), Kind }, { TEXT("EvergreenShare"), Evergreen }, { TEXT("FlowerTime"), FlowerTime } };
		if (Shrink > 0.f)
		{
			// (Small plants sink into the ground over the last stretch before they stop being drawn.)
			Scalars.Add(TEXT("ShrinkStart"), Shrink * 0.78f);
			Scalars.Add(TEXT("ShrinkEnd"), Shrink);
		}
		UMaterialInstanceConstant* MI = MakeInstance(Name, Veg, Scalars, {}, { { TEXT("DetailTex"), Tex(Veins) }, { TEXT("DetailNormal"), Tex(Veins + TEXT("_N")) } });
		MI->PreEditChange(nullptr);
		MI->BasePropertyOverrides.bOverride_TwoSided = true;
		MI->BasePropertyOverrides.TwoSided = true;
		MI->PostEditChange();
		SaveAsset(MI);
	};
	// Trees and bushes (SeasonKind: 1 leaves that fall, 4 a fruit tree's, 7 evergreen, 8 evergreen with blossom and fruit).
	Leaf(TEXT("MI_OW_TreeLeaves_EvergreenFruit"), EVeins::Pinnate, 8.f, 0.f, 25.f, 0.f, -1.f, 0.6f);
	Leaf(TEXT("MI_OW_TreeLeaves_FruitPalmate"), EVeins::Palmate, 4.f, 0.f, 25.f, 0.f, -1.f, 0.6f);
	Leaf(TEXT("MI_OW_TreeNeedles_Berry"), EVeins::Needle, 8.f, 0.f, 25.f, 0.f, -1.f, 0.25f);
	Leaf(TEXT("MI_OW_TreeNeedles_Deciduous"), EVeins::Needle, 1.f, 0.f, 25.f, 0.f, -1.f, 0.25f);
	Leaf(TEXT("MI_OW_BushLeaves_Plain"), EVeins::Pinnate, 1.f, 0.f, 22.f, 0.f, -1.f, 0.6f);
	Leaf(TEXT("MI_OW_BushLeaves_Berry"), EVeins::Pinnate, 4.f, 0.f, 22.f, 0.f, -1.f, 0.6f);
	Leaf(TEXT("MI_OW_BushLeaves_Evergreen"), EVeins::Narrow, 7.f, 0.f, 22.f, 0.f, -1.f, 0.5f);
	Leaf(TEXT("MI_OW_BushLeaves_EvergreenBerry"), EVeins::Narrow, 8.f, 0.f, 22.f, 0.f, -1.f, 0.5f);
	Leaf(TEXT("MI_OW_BushNeedles"), EVeins::Needle, 7.f, 0.f, 18.f, 0.f, -1.f, 0.25f);
	Leaf(TEXT("MI_OW_BushNeedles_Berry"), EVeins::Needle, 8.f, 0.f, 18.f, 0.f, -1.f, 0.25f);
	// Small plants (2 dies back and frosts over as grass does, 3 comes up and goes in its season).
	Leaf(TEXT("MI_OW_Ground_Fern"), EVeins::Pinnate, 7.f, 0.f, 12.f, 12000.f, -1.f, 0.5f);
	Leaf(TEXT("MI_OW_Ground_FernDeciduous"), EVeins::Pinnate, 1.f, 0.f, 12.f, 12000.f, -1.f, 0.5f);
	Leaf(TEXT("MI_OW_Ground_Spring"), EVeins::Narrow, 3.f, 0.f, 8.f, 8500.f, 0.f, 0.4f);
	Leaf(TEXT("MI_OW_Ground_Summer"), EVeins::Pinnate, 3.f, 0.f, 8.f, 8500.f, 1.f, 0.4f);
	Leaf(TEXT("MI_OW_Ground_Herb"), EVeins::Pinnate, 1.f, 0.f, 8.f, 8500.f, -1.f, 0.5f);
	Leaf(TEXT("MI_OW_Ground_Evergreen"), EVeins::Pinnate, 7.f, 0.f, 6.f, 8500.f, -1.f, 0.5f);
	Leaf(TEXT("MI_OW_Ground_Grassy"), EVeins::Narrow, 2.f, 0.f, 14.f, 14000.f, -1.f, 0.4f);
	Leaf(TEXT("MI_OW_Ground_Moss"), EVeins::Narrow, 0.f, 0.f, 0.f, 6000.f, -1.f, 0.3f);
	Leaf(TEXT("MI_OW_Ground_Litter"), EVeins::Pinnate, 0.f, 0.f, 0.f, 6000.f, -1.f, 0.5f);
	Leaf(TEXT("MI_OW_Ground_Ivy"), EVeins::Palmate, 7.f, 0.f, 3.f, 6500.f, -1.f, 0.5f);
	Leaf(TEXT("MI_OW_Ground_WaterLily"), EVeins::Palmate, 1.f, 0.f, 2.f, 16000.f, -1.f, 0.4f);

	// The bark has room to draw a tree's foot in to the cut (up to a few metres: see M_OW_Vegetation), and each kind of
	// bark a copy for the trees' own trunks near the player (no wind, no bend: OceanNearTrunks).
	for (const TCHAR* Name : GBarkInstances)
	{
		UMaterialInstanceConstant* MI = LoadAsset<UMaterialInstanceConstant>(*(FString(MaterialDir) / Name + TEXT(".") + Name));
		if (!MI)
		{
			continue;
		}
		MI->PreEditChange(nullptr);
		MI->BasePropertyOverrides.bOverride_MaxWorldPositionOffsetDisplacement = true;
		MI->BasePropertyOverrides.MaxWorldPositionOffsetDisplacement = 1200.f;
		MI->PostEditChange();
		SaveAsset(MI);
		const FString UniqueName = FString(TEXT("MI_OW_UniqueBark")) + (FString(Name).Len() > 10 ? FString(Name).Mid(10) : FString());
		UMaterialInstanceConstant* U = CreateOrLoad<UMaterialInstanceConstant>(FString(MaterialDir) / UniqueName);
		U->PreEditChange(nullptr);
		U->SetParentEditorOnly(MI);
		U->ClearParameterValuesEditorOnly();
		U->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Unique")), 1.f);
		U->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("WindStrength")), 0.f);
		U->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Bend")), 0.f);
		U->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Warp")), 0.f);
		U->BasePropertyOverrides.bOverride_MaxWorldPositionOffsetDisplacement = true;
		U->BasePropertyOverrides.MaxWorldPositionOffsetDisplacement = 1200.f;
		U->PostEditChange();
		SaveAsset(U);
	}
}

/** The models' sections' materials: bark (or stems) then leaves; small plants only their one section. */
TArray<UMaterialInterface*> SpeciesMaterials(const FPlantSpecies& Sp)
{
	UMaterialInterface* Leaf = NamedMaterial(*ProcPlantSpecies::LeafMaterial(Sp));
	if (Sp.Layer == EPlantLayer::Ground)
	{
		return { Leaf };
	}
	return { NamedMaterial(*ProcPlantSpecies::BarkMaterial(Sp)), Leaf };
}

/** The species named in Only (keys, or Trees, Bushes, Ground), or all of them. */
bool SpeciesWanted(const FPlantSpecies& Sp, const TArray<FString>& Only)
{
	if (Only.Num() == 0)
	{
		return true;
	}
	for (const FString& O : Only)
	{
		if (O == Sp.Key || (O == TEXT("Trees") && Sp.IsTree()) || (O == TEXT("Bushes") && Sp.Layer == EPlantLayer::Shrub) ||
			(O == TEXT("Ground") && Sp.Layer == EPlantLayer::Ground))
		{
			return true;
		}
	}
	return false;
}

bool MeshExists(const FString& Name)
{
	return FPackageName::DoesPackageExist(FString(MeshDir) / Name);
}

/**
 * The species' models (of those named in Only, as Oak+Birch, or Trees, Bushes, Ground; all if empty): every variant, the
 * bare copies of those that lose their leaves, and the fallen fruit of the fruit trees. Shard i of n takes every n-th
 * species, so several commandlets can share the work; bMissingOnly skips models already built.
 */
int32 BuildSpeciesModels(const FString& Only, bool bBareOnly, bool bMissingOnly, int32 Shard, int32 Shards)
{
	TArray<FString> Keys;
	Only.ParseIntoArray(Keys, TEXT("+"));
	FMeshOptions TreeOpt;
	TreeOpt.bPreserveArea = true;
	TreeOpt.bOwnTangents = true;
	FMeshOptions SmallOpt;
	SmallOpt.bPreserveArea = true;
	SmallOpt.bOwnTangents = true;
	SmallOpt.DistanceFieldScale = 0.f; // (out of Lumen's distance fields)
	const TArray<FPlantSpecies>& All = ProcPlantSpecies::All();
	int32 Built = 0, Index = 0;
	int64 Triangles = 0;
	const double T0 = FPlatformTime::Seconds();
	for (const FPlantSpecies& Sp : All)
	{
		if (!SpeciesWanted(Sp, Keys))
		{
			continue;
		}
		if (Shards > 1 && (Index++ % Shards) != Shard)
		{
			continue;
		}
		const TArray<UMaterialInterface*> Mats = SpeciesMaterials(Sp);
		const bool bBare = Sp.IsTree() && Sp.LosesLeaves();
		const FMeshOptions& Opt = Sp.IsTree() || (Sp.Layer == EPlantLayer::Shrub && Sp.HeightM > 2.f) ? TreeOpt : SmallOpt;
		for (int32 v = 0; v < ProcPlantSpecies::NumModels(Sp); ++v)
		{
			const FString Name = ProcPlantSpecies::ModelName(Sp, v);
			const bool bHave = MeshExists(Name) && (!bBare || MeshExists(Name + TEXT("_Bare")));
			if (bMissingOnly && bHave)
			{
				continue;
			}
			const double T1 = FPlatformTime::Seconds();
			FProcModel Model = ProcPlants::SpeciesModel(Sp, v);
			// A broken vertex would be drawn at the plant's foot: say which, so it gets fixed.
			for (int32 Sec = 0; Sec < Model.Sections.Num(); ++Sec)
			{
				const FProcModelSection& Part = Model.Sections[Sec];
				const int32 Bad = Part.Positions.IndexOfByPredicate([](const FVector3f& P) { return P.ContainsNaN(); });
				if (Bad != INDEX_NONE)
				{
					int32 Count = 0;
					for (const FVector3f& P : Part.Positions)
					{
						Count += P.ContainsNaN() ? 1 : 0;
					}
					UE_LOG(LogOceanWorldBuild, Warning, TEXT("Species model %s: %d of %d vertices are not numbers, the first is %d (section %d)"),
						*Name, Count, Part.Positions.Num(), Bad, Sec);
				}
			}
			Triangles += Model.NumTriangles();
			if (!bBareOnly)
			{
				UStaticMesh* Mesh = MakeMesh(Name, Model, Mats, Opt);
				Mesh->ClearFlags(RF_Standalone);
			}
			if (bBare)
			{
				// Without its leaves, blossom and fruit: drawn in winter, and far off while the leaves are thin.
				FProcModel Bare = Model;
				Bare.Sections.SetNum(1);
				UStaticMesh* BareMesh = MakeMesh(Name + TEXT("_Bare"), Bare, { Mats[0] }, Opt);
				BareMesh->ClearFlags(RF_Standalone);
			}
			++Built;
			UE_LOG(LogOceanWorldBuild, Display, TEXT("Species model %s (%s): %d triangles in %.1f s"), *Name, *Sp.Name, Model.NumTriangles(), FPlatformTime::Seconds() - T1);
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		}
		if (Sp.IsTree() && Sp.HasFruit() && !bBareOnly)
		{
			for (int32 i = 0; i < 2; ++i)
			{
				const FString Name = FString::Printf(TEXT("SM_OW_Fruit_%s_%d"), *Sp.Key, i);
				if (bMissingOnly && MeshExists(Name))
				{
					continue;
				}
				UStaticMesh* Mesh = MakeMesh(Name, ProcPlants::SpeciesFallenFruit(Sp, 4300u + uint32(i) * 17u), { NamedMaterial(TEXT("MI_OW_FallenFruit")) }, SmallOpt);
				Mesh->ClearFlags(RF_Standalone);
			}
		}
	}
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Built %d species models (%lld triangles) in %.0f s"), Built, Triangles, FPlatformTime::Seconds() - T0);
	return Built;
}

/** A soft reference to a generated mesh if it has been built (an empty one if not). */
TSoftObjectPtr<UStaticMesh> SoftMesh(const FString& Name)
{
	if (!MeshExists(Name))
	{
		return TSoftObjectPtr<UStaticMesh>();
	}
	return TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(FString(MeshDir) / Name + TEXT(".") + Name));
}

/** Every species' row (and the fruit trees' fallen fruit, and every conifer's cones), in the table's order. */
TArray<FProcFoliageType> SpeciesFoliage()
{
	TArray<FProcFoliageType> Rows;
	TSet<FString> Names;
	for (const FPlantSpecies& Sp : ProcPlantSpecies::All())
	{
		FProcFoliageType T;
		T.Name = Names.Contains(Sp.Name) ? Sp.Name + TEXT(" (") + Sp.Key + TEXT(")") : Sp.Name;
		Names.Add(T.Name);
		T.Species = Sp.Key;
		bool bAny = false;
		for (int32 v = 0; v < ProcPlantSpecies::NumModels(Sp); ++v)
		{
			const FString Name = ProcPlantSpecies::ModelName(Sp, v);
			T.SoftMeshes.Add(SoftMesh(Name));
			bAny |= !T.SoftMeshes.Last().IsNull();
			if (Sp.IsTree() && Sp.LosesLeaves())
			{
				T.SoftBareMeshes.Add(SoftMesh(Name + TEXT("_Bare")));
			}
		}
		if (!bAny)
		{
			UE_LOG(LogOceanWorldBuild, Warning, TEXT("Plants: no models of %s yet (-TreeModels -OnlyTrees=%s)"), *Sp.Name, *Sp.Key);
		}
		T.DensityPer100m2 = 1.f; // (how thick: the species' own, see ProcForest and ProcPlantPlacement)
		T.Ground = EProcGroundRule::NotRock;
		T.MinHeightM = 0.3f;
		T.MaxHeightM = 4000.f;
		if (Sp.IsTree())
		{
			const bool bCanopy = Sp.Layer == EPlantLayer::Canopy;
			T.ViewDistanceM = bCanopy ? 1500.f : 800.f;
			T.CellSizeM = bCanopy ? 300.f : 200.f;
			T.MaxSlopeDeg = 34.f;
			T.RandomTiltDeg = 4.f;
			T.SinkM = 0.4f;
			T.bCollision = true;
			T.WidthVariation = 0.15f;
			if (Sp.Form == EPlantForm::Dead)
			{
				T.TreeLife = EProcTreeLife::None;
			}
			else if (Sp.Habit == EPlantHabit::Deciduous || Sp.Habit == EPlantHabit::DeciduousNeedles)
			{
				T.TreeLife = (Sp.HasFruit() || Sp.FlowerColor != FLinearColor::Black) && Sp.Habit == EPlantHabit::Deciduous ? EProcTreeLife::Fruit : EProcTreeLife::Deciduous;
			}
			else
			{
				T.TreeLife = Sp.IsConifer() ? EProcTreeLife::Conifer : EProcTreeLife::Evergreen;
			}
		}
		else if (Sp.Layer == EPlantLayer::Shrub)
		{
			T.ViewDistanceM = Sp.HeightM > 2.f ? 450.f : 320.f;
			T.CellSizeM = 120.f;
			T.MaxSlopeDeg = 38.f;
			T.RandomTiltDeg = 6.f;
			T.AlignToSlope = 0.25f;
			T.SinkM = 0.08f;
			T.WidthVariation = 0.2f;
		}
		else
		{
			// Small plants: as far as they show.
			float View = 80.f;
			switch (Sp.Form)
			{
			case EPlantForm::Fern: View = 120.f; break;
			case EPlantForm::Grassy: View = Sp.SizeCm > 80.f ? 140.f : 90.f; break;
			case EPlantForm::BigLeaf: View = 110.f; break;
			case EPlantForm::WaterLily: View = 160.f; break;
			case EPlantForm::Moss:
			case EPlantForm::Litter:
			case EPlantForm::Ivy:
			case EPlantForm::Rosette: View = 60.f; break;
			default: View = Sp.SizeCm > 60.f ? 95.f : 80.f; break;
			}
			T.ViewDistanceM = View;
			T.CellSizeM = 40.f;
			T.MaxSlopeDeg = Sp.Form == EPlantForm::Moss || Sp.Form == EPlantForm::Ivy ? 60.f : 40.f;
			T.ScaleMin = 0.75f;
			T.ScaleMax = 1.25f;
			T.AlignToSlope = Sp.Form == EPlantForm::Moss || Sp.Form == EPlantForm::Litter || Sp.Form == EPlantForm::Ivy ? 1.f : 0.5f;
			T.RandomTiltDeg = 8.f;
			T.SinkM = Sp.Form == EPlantForm::Litter ? 0.01f : 0.03f;
			T.bCastShadow = Sp.SizeCm > 35.f && Sp.Form != EPlantForm::Moss && Sp.Form != EPlantForm::Litter;
			T.Ground = EProcGroundRule::Any;
			T.MinHeightM = Sp.Form == EPlantForm::WaterLily ? -50.f : 0.3f;
		}
		Rows.Add(T);
		// The fruit trees' fruit under them.
		if (Sp.IsTree() && Sp.HasFruit())
		{
			FProcFoliageType F;
			F.Name = T.Name + TEXT(" fallen fruit");
			F.Species = Sp.Key;
			F.Child = EProcFoliageChild::FallenFruit;
			F.Parent = T.Name;
			for (int32 i = 0; i < 2; ++i)
			{
				F.SoftMeshes.Add(SoftMesh(FString::Printf(TEXT("SM_OW_Fruit_%s_%d"), *Sp.Key, i)));
			}
			F.DensityPer100m2 = 1.f;
			F.ViewDistanceM = 70.f;
			F.CellSizeM = T.CellSizeM;
			F.bCastShadow = false;
			F.RandomTiltDeg = 0.f;
			F.SinkM = 0.f;
			F.MaxSlopeDeg = 90.f;
			Rows.Add(F);
		}
	}
	// Every conifer's cones (one row for all of them: ProcPlantPlacement::BuildChildCell).
	FProcFoliageType Cones;
	Cones.Name = TEXT("Cones");
	Cones.Child = EProcFoliageChild::Cones;
	for (int32 i = 0; i < 3; ++i)
	{
		Cones.SoftMeshes.Add(SoftMesh(FString::Printf(TEXT("SM_OW_Pinecone_%d"), i)));
	}
	Cones.DensityPer100m2 = 1.f;
	Cones.ViewDistanceM = 70.f;
	Cones.CellSizeM = 300.f;
	Cones.bCastShadow = false;
	Cones.RandomTiltDeg = 0.f;
	Cones.SinkM = 0.f;
	Cones.MaxSlopeDeg = 90.f;
	Rows.Add(Cones);
	return Rows;
}

/** The rows the species table takes over from (the old tree kinds, what lay round them, the old bushes and ferns). */
bool IsOldPlantRow(const FProcFoliageType& T)
{
	static const TSet<FString> Old = { TEXT("Broadleaf trees"), TEXT("Conifers"), TEXT("Snowy spruces"), TEXT("Willows"), TEXT("Poplars"),
		TEXT("Fruit trees"), TEXT("Olive trees"), TEXT("Canopy trees"), TEXT("Acacias"), TEXT("Dead trees"), TEXT("Coconut palms"),
		TEXT("Desert island palms"), TEXT("Date palms"), TEXT("Lowland evergreens"), TEXT("Pinecones"), TEXT("Lowland pinecones"),
		TEXT("Conifer seedlings"), TEXT("Lowland seedlings"), TEXT("Fallen fruit"), TEXT("Bushes"), TEXT("Ferns"), TEXT("Poplars and cypresses"),
		TEXT("Cedars") };
	return Old.Contains(T.Name);
}

/** The level's foliage table: the old plant rows out, the species' rows in (after the rest, which stay as they are). */
bool UpdateLevelPlants()
{
	UPackage* Package = LoadPackage(nullptr, LevelPackage, LOAD_None);
	UWorld* World = Package ? UWorld::FindWorldInPackage(Package) : nullptr;
	AProceduralOceanWorld* Ocean = nullptr;
	if (World)
	{
		for (AActor* A : World->PersistentLevel->Actors)
		{
			Ocean = Ocean ? Ocean : Cast<AProceduralOceanWorld>(A);
		}
	}
	if (!Ocean)
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Plants: no ocean world in %s (run -Build once first)"), LevelPackage);
		return false;
	}
	const int32 Before = Ocean->Foliage.Num();
	Ocean->Foliage.RemoveAll([](const FProcFoliageType& X) { return IsOldPlantRow(X) || !X.Species.IsEmpty() || (X.Child == EProcFoliageChild::Cones && X.SoftMeshes.Num() > 0); });
	const int32 Kept = Ocean->Foliage.Num();
	const TArray<FProcFoliageType> Rows = SpeciesFoliage();
	Ocean->Foliage.Append(Rows);
	World->WorldType = EWorldType::Editor;
	World->AddToRoot();
	if (!World->bIsWorldInitialized)
	{
		World->InitWorld(UWorld::InitializationValues().RequiresHitProxies(false).ShouldSimulatePhysics(false).EnableTraceCollision(false)
			.CreateNavigation(false).CreateAISystem(false).AllowAudioPlayback(false).CreatePhysicsScene(true));
		World->UpdateWorldComponents(true, false);
	}
	Ocean->MarkPackageDirty();
	const bool bSaved = SaveAsset(World);
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Level %s: %d foliage rows (was %d; %d kept, %d species rows)"), LevelPackage, Ocean->Foliage.Num(), Before, Kept, Rows.Num());
	World->CleanupWorld();
	World->RemoveFromRoot();
	return bSaved;
}
