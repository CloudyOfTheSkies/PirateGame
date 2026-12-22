#include "OceanNearTrunks.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "ProceduralMeshComponent.h"
#include "ProcWorldGenerator.h"

namespace
{
	/** Trunks are merged over squares this big. */
	constexpr double TrunkCellCm = 2400.0;
	/** A square whose middle is nearer than these has its trunks built finely, or roughly; further ones very roughly. */
	constexpr double FineCm = 3000.0, RoughCm = 5500.0, DetailSlackCm = 600.0;
	constexpr int32 MaxTasks = 6, MaxShowsPerFrame = 2;

	FIntPoint CellOf(const FVector& P)
	{
		return FIntPoint(FMath::FloorToInt32(P.X / TrunkCellCm), FMath::FloorToInt32(P.Y / TrunkCellCm));
	}

	/** How far the view is from a square, over the ground (cm). */
	double CellDistance(const FVector& View, const FIntPoint& Cell)
	{
		const double Dx = FMath::Max3(Cell.X * TrunkCellCm - View.X, View.X - (Cell.X + 1) * TrunkCellCm, 0.0);
		const double Dy = FMath::Max3(Cell.Y * TrunkCellCm - View.Y, View.Y - (Cell.Y + 1) * TrunkCellCm, 0.0);
		return FMath::Sqrt(Dx * Dx + Dy * Dy);
	}

	/** Rings of vertices round a stem, to be turned into triangles: Rings x (Sides + 1), the seam doubled. */
	struct FGrid
	{
		int32 Sides = 0;
		TArray<FVector> P;       // world
		TArray<FVector2D> UV;
		TArray<FColor> C;
		TArray<FVector> Centres; // one per ring

		void Add(const FVector& Pos, const FVector2D& Uv, const FColor& Col)
		{
			P.Add(Pos);
			UV.Add(Uv);
			C.Add(Col);
		}
	};

	FColor BarkColor(const FLinearColor& Bark, float Mult)
	{
		FColor C = FLinearColor(Bark.R * Mult, Bark.G * Mult, Bark.B * Mult).ToFColor(true);
		C.A = 0; // nothing of a trunk sways
		return C;
	}

	/** A uneven, broken bark: a few waves round the stem and up it, the same for the same seed. */
	struct FRough
	{
		float Ph[6];
		explicit FRough(FRandomStream& Rs)
		{
			for (float& F : Ph)
			{
				F = Rs.FRandRange(0.f, 2.f * PI);
			}
		}
		/** -1..1 at an angle round the stem and a height (cm). */
		float At(float Angle, float H) const
		{
			return 0.45f * FMath::Sin(3.f * Angle + H * 0.031f + Ph[0]) * FMath::Sin(H * 0.047f + Ph[1])
				+ 0.35f * FMath::Sin(7.f * Angle - H * 0.022f + Ph[2]) * FMath::Sin(H * 0.093f + Ph[3])
				+ 0.20f * FMath::Sin(13.f * Angle + Ph[4]) * FMath::Sin(H * 0.19f + Ph[5]);
		}
	};
}

FOceanNearTrunks::FOceanNearTrunks(AActor& InOwner, TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> InGen, TArray<TObjectPtr<UActorComponent>>& InKeep)
	: Owner(&InOwner)
	, Gen(MoveTemp(InGen))
	, Keep(InKeep)
{
	Collection.Reset(LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/OceanWorld/Materials/MPC_OW_Plants.MPC_OW_Plants")));
}

float FOceanNearTrunks::CutOf(const UStaticMesh* Mesh)
{
	const UStaticMeshSocket* Socket = Mesh ? Mesh->FindSocket(TEXT("BoleCut")) : nullptr;
	return Socket ? float(Socket->RelativeLocation.Z) : 0.f;
}

int32 FOceanNearTrunks::UniqueMaterial(const FString& BarkName)
{
	if (!BarkName.StartsWith(TEXT("MI_OW_Bark")))
	{
		return INDEX_NONE;
	}
	const FString Name = FString(TEXT("MI_OW_UniqueBark")) + BarkName.Mid(10);
	const int32 Known = MaterialNames.IndexOfByKey(Name);
	if (Known != INDEX_NONE)
	{
		return Known;
	}
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, *FString::Printf(TEXT("/Game/OceanWorld/Materials/%s.%s"), *Name, *Name));
	if (!Material)
	{
		return INDEX_NONE;
	}
	Materials.Emplace(Material);
	return MaterialNames.Add(Name);
}

FOceanNearTrunks::FModelTrunk FOceanNearTrunks::ModelOf(UStaticMesh* Mesh)
{
	if (const FModelTrunk* Known = Models.Find(Mesh->GetFName()))
	{
		return *Known;
	}
	FModelTrunk M;
	const UStaticMeshSocket* Cut = Mesh->FindSocket(TEXT("BoleCut"));
	const UStaticMeshSocket* Colour = Mesh->FindSocket(TEXT("BoleColour"));
	const TArray<FStaticMaterial>& Mats = Mesh->GetStaticMaterials();
	if (Cut && Colour && Mats.Num() > 0 && Mats[0].MaterialInterface)
	{
		M.Material = UniqueMaterial(Mats[0].MaterialInterface->GetName());
		M.Centre = Cut->RelativeLocation;
		M.Dir = Cut->RelativeRotation.RotateVector(FVector::UpVector).GetSafeNormal();
		M.Radius = float(Cut->RelativeScale.X);
		M.RootTop = float(Cut->RelativeScale.Y);
		M.Buttress = float(Cut->RelativeScale.Z);
		const FVector Rgb = Colour->RelativeLocation / 100.0;
		M.Bark = FLinearColor(float(Rgb.X), float(Rgb.Y), float(Rgb.Z));
		M.CutZ = M.Material != INDEX_NONE ? float(Cut->RelativeLocation.Z) : 0.f;
	}
	return Models.Add(Mesh->GetFName(), M);
}

void FOceanNearTrunks::Gather(const FVector& View, const TArray<UInstancedStaticMeshComponent*>& Trees)
{
	CellTrees.Reset();
	for (const UInstancedStaticMeshComponent* C : Trees)
	{
		if (!IsValid(C) || !C->GetStaticMesh() || C->Bounds.GetBox().ComputeSquaredDistanceToPoint(View) > FMath::Square(BuildCm))
		{
			continue;
		}
		const FModelTrunk M = ModelOf(C->GetStaticMesh());
		const int32 Floats = C->NumCustomDataFloats;
		if (M.CutZ <= 0.f || Floats < 4)
		{
			continue;
		}
		for (int32 i = 0; i < C->GetInstanceCount(); ++i)
		{
			FTree Tree;
			if (!C->GetInstanceTransform(i, Tree.T, true))
			{
				continue;
			}
			const FVector At = Tree.T.GetLocation();
			const FVector Scale = Tree.T.GetScale3D();
			if (FVector::DistSquared(At, View) > FMath::Square(BuildCm) || M.Radius * 0.5 * (Scale.X + Scale.Y) < MinRadiusCm)
			{
				continue;
			}
			Tree.M = M;
			Tree.Random = C->PerInstanceSMCustomData.IsValidIndex(i * Floats + 3) ? C->PerInstanceSMCustomData[i * Floats + 3] : 0.5f;
			Tree.Key = GetTypeHash(FIntPoint(FMath::RoundToInt32(At.X), FMath::RoundToInt32(At.Y)));
			CellTrees.FindOrAdd(CellOf(At)).Add(MoveTemp(Tree));
		}
	}

	// Which squares need building (again): a new one, one with other trees, or one now near enough to be built finer.
	for (auto It = Cells.CreateIterator(); It; ++It)
	{
		if (!CellTrees.Contains(It.Key()))
		{
			FCell& Cell = It.Value();
			if (Cell.Mesh)
			{
				Keep.Remove(Cell.Mesh);
				Cell.Mesh->DestroyComponent();
			}
			Trunks -= Cell.Trunks;
			It.RemoveCurrent();
		}
	}
	for (const TPair<FIntPoint, TArray<FTree>>& Pair : CellTrees)
	{
		FCell& Cell = Cells.FindOrAdd(Pair.Key);
		const FVector Middle((Pair.Key.X + 0.5) * TrunkCellCm, (Pair.Key.Y + 0.5) * TrunkCellCm, Pair.Value[0].T.GetLocation().Z);
		const double Away = FVector::Dist(View, Middle);
		int32 Detail = Away < FineCm ? 2 : (Away < RoughCm ? 1 : 0);
		if (Detail < Cell.Detail && Away < (Cell.Detail == 2 ? FineCm : RoughCm) + DetailSlackCm)
		{
			Detail = Cell.Detail;
		}
		Cell.Detail = Detail;
		uint32 Sum = 0;
		bool bAllBuilt = true;
		for (const FTree& Tree : Pair.Value)
		{
			const FVector Scale = Tree.T.GetScale3D();
			Sum += HashCombine(Tree.Key, HashCombine(GetTypeHash(FMath::RoundToInt32(Scale.Z * 200.0)), GetTypeHash(FMath::RoundToInt32(Tree.M.Centre.Z))));
			bAllBuilt &= Cell.Built.Contains(Tree.Key);
		}
		Cell.Wanted = HashCombine(Sum, uint32(Detail) + 1u);
		Cell.bReady = bAllBuilt;
	}
}

void FOceanNearTrunks::Update(const FVector& View, TFunctionRef<void(TArray<UInstancedStaticMeshComponent*>&)> GetTrees, bool bTreesChanged)
{
	if (!Owner.IsValid() || !Gen.IsValid())
	{
		return;
	}
	bDirty |= bTreesChanged;
	const double Now = FPlatformTime::Seconds();
	if (FVector::DistSquared(View, LastView) > FMath::Square(400.0) || (bDirty && Now - LastGather > 0.25))
	{
		TArray<UInstancedStaticMeshComponent*> Trees;
		GetTrees(Trees);
		Gather(View, Trees);
		LastView = View;
		LastGather = Now;
		bDirty = false;
	}

	// Put up what the workers have finished, then give them the nearest squares still waiting.
	int32 Running = 0, Shown = 0;
	TArray<TPair<double, FIntPoint>> Waiting;
	for (TPair<FIntPoint, FCell>& Pair : Cells)
	{
		FCell& Cell = Pair.Value;
		if (Cell.Task.IsSet())
		{
			if (!Cell.Task->IsCompleted() || Shown >= MaxShowsPerFrame)
			{
				++Running;
				continue;
			}
			const TSharedPtr<FCellMesh> Built = Cell.Task->GetResult();
			Cell.Task.Reset();
			Show(Cell, *Built);
			++Shown;
			Cell.Signature = Cell.TaskSignature;
			Cell.Built = Built->Keys;
			Trunks += Built->Trunks - Cell.Trunks;
			Cell.Trunks = Built->Trunks;
			bool bAllBuilt = true;
			if (const TArray<FTree>* Current = CellTrees.Find(Pair.Key))
			{
				for (const FTree& Tree : *Current)
				{
					bAllBuilt &= Cell.Built.Contains(Tree.Key);
				}
			}
			Cell.bReady = bAllBuilt;
		}
		if (Cell.Signature != Cell.Wanted)
		{
			Waiting.Emplace(CellDistance(View, Pair.Key), Pair.Key);
		}
	}
	Waiting.Sort([](const TPair<double, FIntPoint>& A, const TPair<double, FIntPoint>& B) { return A.Key < B.Key; });
	for (int32 i = 0; i < Waiting.Num() && Running < MaxTasks; ++i, ++Running)
	{
		FCell& Cell = Cells[Waiting[i].Value];
		const TArray<FTree>* CellList = CellTrees.Find(Waiting[i].Value);
		if (!CellList)
		{
			continue;
		}
		Cell.TaskSignature = Cell.Wanted;
		Cell.Task.Emplace(UE::Tasks::Launch(UE_SOURCE_LOCATION,
			[Generator = Gen, Key = Waiting[i].Value, List = *CellList, Detail = Cell.Detail, Num = Materials.Num()]()
			{
				return BuildCell(*Generator, Key, List, Detail, Num);
			}, UE::Tasks::ETaskPriority::BackgroundHigh));
	}

	// How far round the view every tree has its own trunk (the material swaps the models' feet out that far).
	double Ready = SwapCm;
	for (const TPair<FIntPoint, FCell>& Pair : Cells)
	{
		if (!Pair.Value.bReady)
		{
			Ready = FMath::Min(Ready, CellDistance(View, Pair.Key) - 100.0);
		}
	}
	Ready = FMath::Min(Ready, BuildCm - FVector::Dist(View, LastView));
	SetReady(float(FMath::Max(Ready, 0.0)));
}

void FOceanNearTrunks::SetReady(float Cm)
{
	ReadyCm = Cm;
	if (Cm == SetCm || (Cm > 0.f && FMath::Abs(Cm - SetCm) < 20.f))
	{
		return;
	}
	if (Owner.IsValid() && Collection.IsValid())
	{
		UKismetMaterialLibrary::SetScalarParameterValue(Owner.Get(), Collection.Get(), TEXT("TrunkReady"), Cm);
		SetCm = Cm;
	}
}

void FOceanNearTrunks::Show(FCell& Cell, const FCellMesh& Built)
{
	AActor* Actor = Owner.Get();
	if (!Cell.Mesh)
	{
		Cell.Mesh = NewObject<UProceduralMeshComponent>(Actor, NAME_None, RF_Transient);
		Cell.Mesh->SetMobility(EComponentMobility::Movable);
		Cell.Mesh->SetUsingAbsoluteLocation(true);
		Cell.Mesh->SetUsingAbsoluteRotation(true);
		Cell.Mesh->SetUsingAbsoluteScale(true);
		Cell.Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision); // (the models' trunks collide)
		Cell.Mesh->SetCanEverAffectNavigation(false);
		Cell.Mesh->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
		Cell.Mesh->SetupAttachment(Actor->GetRootComponent());
		Cell.Mesh->RegisterComponent();
		Keep.Add(Cell.Mesh);
	}
	Cell.Mesh->ClearAllMeshSections();
	Cell.Mesh->SetWorldLocation(Built.Origin);
	for (int32 s = 0; s < Built.Sections.Num(); ++s)
	{
		const FMeshData& D = Built.Sections[s];
		if (D.I.Num() > 0 && Materials.IsValidIndex(s))
		{
			Cell.Mesh->CreateMeshSection(s, D.V, D.I, D.N, D.UV0, D.UV1, D.UV2, D.UV3, D.C, D.Tan, false);
			Cell.Mesh->SetMaterial(s, Materials[s].Get());
		}
	}
}

void FOceanNearTrunks::Release()
{
	for (TPair<FIntPoint, FCell>& Pair : Cells)
	{
		if (IsValid(Pair.Value.Mesh))
		{
			Keep.Remove(Pair.Value.Mesh);
			Pair.Value.Mesh->DestroyComponent();
		}
	}
	Cells.Reset();
	CellTrees.Reset();
	Trunks = 0;
	SetReady(0.f);
	LastView = FVector(1e30);
}

TSharedPtr<FOceanNearTrunks::FCellMesh> FOceanNearTrunks::BuildCell(const FProcWorldGenerator& InGen, const FIntPoint& Cell, const TArray<FTree>& Trees,
	int32 Detail, int32 NumMaterials)
{
	TSharedPtr<FCellMesh> Out = MakeShared<FCellMesh>();
	Out->Origin = FVector((Cell.X + 0.5) * TrunkCellCm, (Cell.Y + 0.5) * TrunkCellCm, Trees.Num() > 0 ? Trees[0].T.GetLocation().Z : 0.0);
	Out->Sections.SetNum(NumMaterials);
	for (const FTree& Tree : Trees)
	{
		if (Out->Sections.IsValidIndex(Tree.M.Material))
		{
			AddTrunk(InGen, Tree, Out->Origin, Detail, Out->Sections[Tree.M.Material]);
			Out->Keys.Add(Tree.Key);
			++Out->Trunks;
		}
	}
	return Out;
}

void FOceanNearTrunks::AddTrunk(const FProcWorldGenerator& InGen, const FTree& Tree, const FVector& Origin, int32 Detail, FMeshData& Out)
{
	const FModelTrunk& M = Tree.M;
	const FTransform& T = Tree.T;
	const FVector Base = T.GetLocation();
	const FVector Scale = T.GetScale3D();
	const double Ground = InGen.GetHeight(Base.X, Base.Y);

	// Where the model's trunk goes on: the cut's middle, its way up there, and the two half widths of its ring.
	const FVector Cut = T.TransformPosition(M.Centre);
	const FVector CutDir = T.TransformVector(M.Dir).GetSafeNormal();
	FVector ModelU = FVector::CrossProduct(M.Dir, FVector::ForwardVector).GetSafeNormal();
	ModelU = ModelU.IsNearlyZero() ? FVector::RightVector : ModelU;
	const FVector ModelV = FVector::CrossProduct(M.Dir, ModelU);
	const FVector TopU = T.TransformVector(ModelU * M.Radius), TopV = T.TransformVector(ModelV * M.Radius);
	const float Ru = float(TopU.Size()), Rv = float(TopV.Size());
	const float Rc = 0.5f * (Ru + Rv);
	const float H = float(FMath::Max(Cut.Z - Ground, 80.0));

	// The tree's own shape, the same each time it is built.
	FRandomStream Rs(int32(Tree.Key * 2654435761u));
	auto Horizontal = [&Rs]()
	{
		const float A = Rs.FRandRange(0.f, 2.f * PI);
		return FVector(FMath::Cos(A), FMath::Sin(A), 0.0);
	};
	const FVector P0 = FVector(Base.X, Base.Y, Ground) + Horizontal() * (Rc * Rs.FRandRange(0.f, 0.6f));
	const FVector T0 = (FVector::UpVector + Horizontal() * Rs.FRandRange(0.f, 0.3f)).GetSafeNormal();
	const double Len = FVector::Dist(P0, Cut);
	const FVector Sweep = Horizontal() * (FMath::Square(Rs.FRand()) * (0.06f * H + 0.45f * Rc));
	const FVector Snake = Horizontal() * (Rs.FRand() * 0.035f * H);
	const float Twist = Rs.FRandRange(-1.4f, 1.4f) * (Rs.FRand() < 0.12f ? 2.5f : 1.f);
	const float Rb = Rc * Rs.FRandRange(1.12f, 1.34f);
	const float Oval = Rs.FRandRange(0.f, 0.13f), OvalAt = Rs.FRandRange(0.f, 2.f * PI);
	const float Three = Rs.FRandRange(0.f, 0.08f), ThreeAt = Rs.FRandRange(0.f, 2.f * PI);
	const bool bFluted = Rs.FRand() < 0.22f;
	const int32 Flutes = Rs.RandRange(5, 10);
	const float Flute = bFluted ? Rs.FRandRange(0.03f, 0.085f) : 0.f;
	const FRough Rough(Rs);
	const float RoughAmp = Rs.FRandRange(0.02f, 0.06f);
	const float Moss = Rs.FRand() < 0.35f ? Rs.FRandRange(0.3f, 0.8f) : 0.f;

	struct FBurl
	{
		float At, Angle, Size, Amp;
	};
	TArray<FBurl, TInlineAllocator<3>> Burls;
	const float BurlChance = Rs.FRand() + (Rc > 35.f ? 0.25f : 0.f);
	for (int32 i = BurlChance > 1.f ? 3 : (BurlChance > 0.8f ? 2 : (BurlChance > 0.5f ? 1 : 0)); i > 0; --i)
	{
		Burls.Add({ float(Rs.FRandRange(0.08f, 0.8f)), float(Rs.FRandRange(0.f, 2.f * PI)), float(Rc * Rs.FRandRange(0.4f, 0.95f)), float(Rs.FRandRange(0.16f, 0.46f)) });
	}

	struct FLobe
	{
		float Yaw, Size, Reach, Height, Width;
	};
	TArray<FLobe, TInlineAllocator<8>> Lobes;
	const int32 NumLobes = Rs.RandRange(4, 7);
	const float Yaw0 = Rs.FRandRange(0.f, 2.f * PI);
	const float B = FMath::Clamp(M.Buttress, 0.f, 1.5f);
	float Collar = 1.f;
	for (int32 i = 0; i < NumLobes; ++i)
	{
		FLobe L;
		L.Yaw = Yaw0 + 2.f * PI * (i + Rs.FRandRange(-0.3f, 0.3f)) / NumLobes;
		L.Size = i == 0 ? 1.1f : Rs.FRandRange(0.55f, 1.1f);
		L.Reach = Rb * Rs.FRandRange(0.5f, 0.95f) * L.Size * (1.f + 1.5f * B);
		L.Height = FMath::Min((Rb * Rs.FRandRange(1.5f, 2.6f) + 14.f) * L.Size * (1.f + 1.4f * B), H * 0.7f);
		L.Width = Rs.FRandRange(0.25f, 0.4f) * (1.f - 0.4f * FMath::Min(B, 1.f));
		Collar = FMath::Max(Collar, L.Height);
		Lobes.Add(L);
	}

	// The stem's middle line, from the ground to the cut (both ends and their ways up as they must be).
	auto Line = [&](float t)
	{
		const double t2 = t * t, t3 = t2 * t;
		FVector P = P0 * (2.0 * t3 - 3.0 * t2 + 1.0) + T0 * (Len * (t3 - 2.0 * t2 + t)) + Cut * (-2.0 * t3 + 3.0 * t2) + CutDir * (Len * (t3 - t2));
		const float S = FMath::Sin(PI * t);
		return P + Sweep * (S * S) + Snake * (FMath::Sin(2.f * PI * t) * S);
	};

	// Ring heights above the ground: close together up the root flare, further apart above.
	TArray<float, TInlineAllocator<64>> Heights;
	const float FlareTop = FMath::Min(Collar, H * 0.6f);
	if (Detail >= 2)
	{
		Heights = { -28.f, -8.f, 0.f };
		for (float F : { 0.07f, 0.15f, 0.25f, 0.38f, 0.54f, 0.75f, 1.f })
		{
			Heights.Add(FlareTop * F);
		}
	}
	else if (Detail == 1)
	{
		Heights = { -20.f, 0.f, FlareTop * 0.2f, FlareTop * 0.55f, FlareTop };
	}
	else
	{
		Heights = { -15.f, 0.f, FlareTop * 0.5f };
	}
	const float Step = Detail >= 2 ? FMath::Clamp(Rc * 1.6f, 22.f, 60.f) : (Detail == 1 ? FMath::Clamp(Rc * 4.f, 80.f, 200.f) : FMath::Max(H * 0.34f, 120.f));
	const float From = Heights.Last();
	const int32 Above = FMath::Max(1, FMath::CeilToInt32((H - From) / Step));
	for (int32 i = 1; i <= Above; ++i)
	{
		Heights.Add(From + (H - From) * float(i) / Above);
	}
	Heights.Add(H + 14.f); // into the model's trunk, so nothing shows between

	const int32 Sides = Detail >= 2 ? (Rc > 30.f ? 28 : 20) : (Detail == 1 ? 10 : 7);
	const float Around = FMath::Max(1.f, FMath::RoundToFloat(2.f * PI * M.Radius * 1.2f * 0.01f));
	const float VTop = M.CutZ * 0.01f;
	const float ScaleZ = float(FMath::Max(Scale.Z, 0.05));
	const float Spiral = Twist / (2.f * PI) * 0.6f;

	// The frame round the stem, carried down from the cut's own so the two meet.
	const int32 NumRings = Heights.Num();
	TArray<FVector, TInlineAllocator<64>> Centres, Us, Vs;
	Centres.SetNum(NumRings);
	Us.SetNum(NumRings);
	Vs.SetNum(NumRings);
	for (int32 i = 0; i < NumRings; ++i)
	{
		const float h = Heights[i];
		if (h > H)
		{
			Centres[i] = Cut + CutDir * (h - H);
		}
		else if (h <= 0.f)
		{
			Centres[i] = P0 + FVector(0.0, 0.0, h);
		}
		else
		{
			Centres[i] = Line(h / H);
		}
	}
	{
		FVector U = TopU.GetSafeNormal(), V = TopV.GetSafeNormal(), Dir = CutDir;
		for (int32 i = NumRings - 1; i >= 0; --i)
		{
			const FVector Way = (Centres[FMath::Min(i + 1, NumRings - 1)] - Centres[FMath::Max(i - 1, 0)]).GetSafeNormal();
			const FVector Next = i >= NumRings - 2 ? CutDir : Way;
			const FQuat Turn = FQuat::FindBetweenNormals(Dir, Next);
			U = Turn.RotateVector(U);
			V = Turn.RotateVector(V);
			Dir = Next;
			Us[i] = U;
			Vs[i] = V;
		}
	}

	FGrid Grid;
	Grid.Sides = Sides;
	for (int32 i = 0; i < NumRings; ++i)
	{
		const float h = Heights[i];
		const float t = FMath::Clamp(h / H, 0.f, 1.f);
		const float AboveGround = FMath::Max(h, 0.f);
		const float Own = 1.f - FMath::SmoothStep(0.72f, 0.99f, t); // the irregular shape fades out to the cut's ring
		float R = Rc + (Rb - Rc) * FMath::Pow(1.f - t, 1.6f);
		if (h > H)
		{
			R = Rc * 0.9f;
		}
		const float Eu = FMath::Lerp(1.f, Ru / Rc, t * t), Ev = FMath::Lerp(1.f, Rv / Rc, t * t);
		Grid.Centres.Add(Centres[i]);
		for (int32 s = 0; s <= Sides; ++s)
		{
			const float A = 2.f * PI * (s % Sides) / Sides;
			const float Phi = A + Twist * (1.f - t);
			float Shape = Oval * FMath::Cos(2.f * (Phi - OvalAt)) + Three * FMath::Cos(3.f * (Phi - ThreeAt))
				+ RoughAmp * Rough.At(Phi, AboveGround);
			if (bFluted && Detail >= 2)
			{
				Shape += Flute * (FMath::Abs(FMath::Sin(0.5f * Flutes * Phi)) * 2.f - 1.f);
			}
			float Knot = 0.f;
			for (const FBurl& Burl : Burls)
			{
				const float Dh = (h - Burl.At * H) / Burl.Size;
				const float Da = FMath::FindDeltaAngleRadians(Burl.Angle, Phi) * Rc / Burl.Size;
				Knot += Burl.Amp * FMath::Exp(-(Dh * Dh + Da * Da)) * (1.f + 0.35f * Rough.At(Phi * 3.f, h * 4.f));
			}
			float Flare = 0.f;
			for (const FLobe& L : Lobes)
			{
				const float D = FMath::FindDeltaAngleRadians(L.Yaw, A) / L.Width;
				Flare += L.Reach * FMath::Pow(FMath::Clamp(1.f - AboveGround / L.Height, 0.f, 1.f), 2.2f) * FMath::Exp(-D * D);
			}
			const float Radius = R * (1.f + (Shape + Knot) * Own) + Flare;
			// (The flare spreads over the ground all round, so it is measured flat, not in the leaning stem's frame.)
			const float Flat = 1.f - FMath::Clamp(AboveGround / Collar, 0.f, 1.f);
			const FVector Lean = Us[i] * (FMath::Cos(A) * Eu) + Vs[i] * (FMath::Sin(A) * Ev);
			const FVector Level = FVector(Lean.X, Lean.Y, 0.0).GetSafeNormal() * Lean.Size();
			FVector Pos = Centres[i] + FMath::Lerp(Lean, Level, Flat) * Radius;

			float Shade = 0.93f + 0.13f * Rough.At(Phi * 2.f + 1.f, AboveGround * 2.3f) - 0.3f * FMath::Min(Knot, 0.4f);
			Shade *= h < 30.f ? 0.82f : 1.f;
			FLinearColor Bark = M.Bark;
			if (Moss > 0.f && h < 160.f)
			{
				// Moss up the shaded (north) side of the foot.
				const float North = FMath::Clamp(-float(Lean.X) + 0.4f * Rough.At(Phi * 4.f, h * 3.f), 0.f, 1.f);
				Bark = FMath::Lerp(Bark, FLinearColor(0.055f, 0.085f, 0.018f), Moss * North * (1.f - FMath::Max(h, 0.f) / 160.f));
			}
			Grid.Add(Pos, FVector2D(Around * (float(s) / Sides + Spiral * (1.f - t)), VTop - (H - h) / ScaleZ * 0.01f), BarkColor(Bark, Shade));
		}
	}

	auto Emit = [&](const FGrid& G)
	{
		const int32 Row = G.Sides + 1;
		const int32 Rings = G.P.Num() / Row;
		const int32 First = Out.V.Num();
		for (int32 i = 0; i < Rings; ++i)
		{
			for (int32 s = 0; s <= G.Sides; ++s)
			{
				const int32 k = i * Row + s;
				const FVector& P = G.P[k];
				const FVector Round = G.P[i * Row + (s + 1) % G.Sides] - G.P[i * Row + (s + G.Sides - 1) % G.Sides];
				const FVector Up = G.P[FMath::Min(i + 1, Rings - 1) * Row + s] - G.P[FMath::Max(i - 1, 0) * Row + s];
				const FVector Radial = P - G.Centres[i];
				FVector N = FVector::CrossProduct(Round, Up).GetSafeNormal();
				if (N.IsNearlyZero())
				{
					N = Radial.IsNearlyZero() ? Up.GetSafeNormal() : Radial.GetSafeNormal();
				}
				else if (FVector::DotProduct(N, Radial) < 0.0)
				{
					N = -N;
				}
				const FVector Tangent = (Round - N * FVector::DotProduct(Round, N)).GetSafeNormal();
				Out.V.Add(P - Origin);
				Out.N.Add(N);
				Out.UV0.Add(G.UV[k]);
				// (The material decides by these whether this tree's trunk is near enough to show: see M_OW_Vegetation.)
				Out.UV1.Add(FVector2D(P.X - Base.X, P.Y - Base.Y));
				Out.UV2.Add(FVector2D(P.Z - Base.Z, 0.0));
				Out.UV3.Add(FVector2D(Tree.Random, 0.0));
				Out.C.Add(G.C[k]);
				Out.Tan.Add(FProcMeshTangent(Tangent, FVector::DotProduct(FVector::CrossProduct(N, Tangent), Up) < 0.0));
			}
		}
		auto Tri = [&](int32 A, int32 B2, int32 C)
		{
			const FVector Face = FVector::CrossProduct(Out.V[C] - Out.V[A], Out.V[B2] - Out.V[A]);
			const bool bAsIs = FVector::DotProduct(Face, Out.N[A] + Out.N[B2] + Out.N[C]) >= 0.0;
			Out.I.Add(A);
			Out.I.Add(bAsIs ? B2 : C);
			Out.I.Add(bAsIs ? C : B2);
		};
		for (int32 i = 0; i + 1 < Rings; ++i)
		{
			for (int32 s = 0; s < G.Sides; ++s)
			{
				const int32 A = First + i * Row + s;
				Tri(A, A + Row, A + 1);
				Tri(A + 1, A + Row, A + Row + 1);
			}
		}
	};
	Emit(Grid);

	// A round stem along a few points, ending in a splintered break if Jag is above 0.
	auto Stem = [&](TConstArrayView<FVector> P, TConstArrayView<float> R, int32 Round, float Jag, const FLinearColor& Bark)
	{
		FGrid G;
		G.Sides = Round;
		FVector Way = (P[1] - P[0]).GetSafeNormal();
		FVector U, V;
		Way.FindBestAxisVectors(U, V);
		double Along = 0.0;
		for (int32 i = 0; i < P.Num(); ++i)
		{
			const FVector Next = (P[FMath::Min(i + 1, P.Num() - 1)] - P[FMath::Max(i - 1, 0)]).GetSafeNormal();
			const FQuat Turn = FQuat::FindBetweenNormals(Way, Next);
			U = Turn.RotateVector(U);
			V = Turn.RotateVector(V);
			Way = Next;
			Along += i > 0 ? FVector::Dist(P[i], P[i - 1]) : 0.0;
			G.Centres.Add(P[i]);
			const float Wraps = FMath::Max(1.f, FMath::RoundToFloat(2.f * PI * R[0] * 0.01f));
			for (int32 s = 0; s <= Round; ++s)
			{
				const float A = 2.f * PI * (s % Round) / Round;
				const float Knob = 1.f + 0.12f * Rough.At(A, float(Along));
				FVector Pos = P[i] + (U * FMath::Cos(A) + V * FMath::Sin(A)) * (R[i] * Knob);
				if (Jag > 0.f && i == P.Num() - 1)
				{
					Pos += Way * (Jag * FMath::Frac(float(s % Round) * 0.618f + Twist));
				}
				G.Add(Pos, FVector2D(Wraps * float(s) / Round, float(Along) * 0.01f),
					BarkColor(Bark, (Jag > 0.f && i == P.Num() - 1 ? 1.9f : 0.94f) + 0.1f * Rough.At(A * 2.f, float(Along))));
			}
		}
		Emit(G);
		if (Jag > 0.f)
		{
			// The broken wood across the end.
			const FVector Tip = P.Last();
			const int32 Ring = (P.Num() - 1) * (Round + 1);
			const int32 First = Out.V.Num();
			auto AddCap = [&](const FVector& Pos, const FColor& Col)
			{
				Out.V.Add(Pos - Origin);
				Out.N.Add(Way);
				Out.UV0.Add(FVector2D(0.5, 0.5));
				Out.UV1.Add(FVector2D(Pos.X - Base.X, Pos.Y - Base.Y));
				Out.UV2.Add(FVector2D(Pos.Z - Base.Z, 0.0));
				Out.UV3.Add(FVector2D(Tree.Random, 0.0));
				Out.C.Add(Col);
				Out.Tan.Add(FProcMeshTangent(U, false));
			};
			const FColor Wood = BarkColor(FLinearColor(0.28f, 0.17f, 0.08f), Rs.FRandRange(0.7f, 1.1f));
			AddCap(Tip + Way * (Jag * 0.3f), Wood);
			for (int32 s = 0; s <= Round; ++s)
			{
				AddCap(G.P[Ring + s], Wood);
			}
			for (int32 s = 0; s < Round; ++s)
			{
				const int32 A = First, B2 = First + 1 + s, C = First + 2 + s;
				const bool bAsIs = FVector::DotProduct(FVector::CrossProduct(Out.V[C] - Out.V[A], Out.V[B2] - Out.V[A]), Way) >= 0.0;
				Out.I.Add(A);
				Out.I.Add(bAsIs ? B2 : C);
				Out.I.Add(bAsIs ? C : B2);
			}
		}
	};

	if (Detail == 0)
	{
		return;
	}

	// The roots themselves, out of the biggest ridges and over the ground.
	if (Rc >= 9.f)
	{
		const int32 Segments = Detail >= 2 ? 10 : 5;
		int32 Grown = 0;
		for (const FLobe& L : Lobes)
		{
			if (Detail == 1 && Grown >= 3)
			{
				break;
			}
			if (L.Size < 0.7f && Rs.FRand() < 0.5f)
			{
				continue;
			}
			++Grown;
			const float R0 = FMath::Max(Rb * 0.55f, 7.f) * FMath::Lerp(0.55f, 1.f, L.Size);
			const float Length = FMath::Clamp(Rc * Rs.FRandRange(4.5f, 7.f), 80.f, 300.f) * L.Size;
			const float Bend = Rs.FRandRange(-0.8f, 0.8f), Wander = Rs.FRandRange(0.1f, 0.32f), Ph = Rs.FRandRange(0.f, 2.f * PI);
			TArray<FVector, TInlineAllocator<12>> P;
			TArray<float, TInlineAllocator<12>> R;
			FVector At = P0 + FVector(FMath::Cos(L.Yaw), FMath::Sin(L.Yaw), 0.0) * (Rb * 0.55f);
			for (int32 k = 0; k <= Segments; ++k)
			{
				const float t = float(k) / Segments;
				const float Yaw = L.Yaw + Bend * t * t + Wander * FMath::Sin(t * 7.f + Ph);
				const float Radius = R0 * FMath::Lerp(1.f, 0.14f, FMath::Pow(t, 0.8f));
				const float Near = FMath::Max(0.f, 1.f - t / 0.4f);
				const float Dive = FMath::Pow(FMath::Max(0.f, (t - 0.5f) / 0.5f), 1.8f);
				// Half buried, higher at the trunk, deep in the ground at the end.
				At.Z = InGen.GetHeight(At.X, At.Y) + Radius * 0.3f + L.Height * 0.2f * Near * Near
					+ R0 * 0.25f * FMath::Sin(t * 12.f + Ph) * FMath::Sin(PI * t) - Dive * (R0 * 0.7f + 24.f);
				P.Add(At);
				R.Add(Radius);
				At += FVector(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.0) * (Length / Segments);
			}
			Stem(P, R, Detail >= 2 ? 8 : 5, 0.f, M.Bark);
		}
	}

	// Broken limbs: stubs a storm or the shade took.
	if (H > 200.f && Rs.FRand() < 0.4f)
	{
		for (int32 i = Rs.RandRange(1, 2); i > 0; --i)
		{
			const float t = Rs.FRandRange(0.35f, 0.9f);
			const FVector Out2 = Horizontal();
			const FVector Dir = (Out2 + FVector::UpVector * Rs.FRandRange(0.1f, 1.1f)).GetSafeNormal();
			const float R0 = Rc * Rs.FRandRange(0.18f, 0.36f);
			const float Length = Rc * Rs.FRandRange(1.f, 2.2f) + Rs.FRandRange(10.f, 45.f);
			const FVector Root = Line(t) + Out2 * (Rc * 0.55f);
			const FVector Points[] = { Root, Root + Dir * (Length * 0.55f), Root + (Dir + FVector::UpVector * 0.25f).GetSafeNormal() * Length };
			const float Radii[] = { R0 * 1.25f, R0 * 0.85f, R0 * 0.65f };
			Stem(Points, Radii, Detail >= 2 ? 8 : 5, R0 * 0.9f, M.Bark);
		}
	}

	// Now and then a second stem from the same foot, snapped off long ago.
	if (Rc < 32.f && H > 250.f && Rs.FRand() < 0.14f)
	{
		const FVector Way = Horizontal();
		const float R0 = Rc * Rs.FRandRange(0.38f, 0.6f);
		const float Top = H * Rs.FRandRange(0.28f, 0.7f);
		const FVector From2 = P0 + Way * (Rb * 0.6f) + FVector(0.0, 0.0, -10.0);
		const FVector Mid = From2 + Way * (R0 * 2.2f) + FVector(0.0, 0.0, Top * 0.45f);
		const FVector End = Mid + Way * (R0 * Rs.FRandRange(0.6f, 2.f)) + FVector(0.0, 0.0, Top * 0.55f);
		const FVector Points[] = { From2, FMath::Lerp(From2, Mid, 0.45) + Way * (R0 * 0.7f), Mid, End };
		const float Radii[] = { R0 * 1.3f, R0, R0 * 0.85f, R0 * 0.65f };
		Stem(Points, Radii, Detail >= 2 ? 10 : 6, R0 * 1.4f, M.Bark);
	}
}
