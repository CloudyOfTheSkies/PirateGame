#include "ProcRiverWater.h"
#include "ProcLandTiles.h"
#include "ProcWorldGenerator.h"
#include "ProceduralMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

DEFINE_LOG_CATEGORY_STATIC(LogProcRiverWater, Log, All);

FProcRiverWater::FProcRiverWater(AActor& InOwner, TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> InGen, TArray<TObjectPtr<UActorComponent>>& InKeep, UMaterialInterface* Fallback)
	: Owner(&InOwner), Gen(InGen), Keep(InKeep)
{
	UMaterialInterface* M = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/OceanWorld/Materials/M_OW_River.M_OW_River"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!M)
	{
		UE_LOG(LogProcRiverWater, Warning, TEXT("M_OW_River is missing (run the asset commandlet with -Rivers): the rivers and lakes use the sea's material"));
		M = Fallback;
	}
	Material.Reset(M);
}

int32 FProcRiverWater::NumShown() const
{
	int32 N = 0;
	for (const TPair<FIntVector, FCell>& P : Cells)
	{
		N += P.Value.Comp ? 1 : 0;
	}
	return N;
}

void FProcRiverWater::Free(FCell& Cell)
{
	if (Cell.Comp)
	{
		Cell.Comp->ClearAllMeshSections();
		Cell.Comp->SetVisibility(false);
		Pool.Add(Cell.Comp);
		Cell.Comp = nullptr;
	}
}

void FProcRiverWater::Release()
{
	for (TPair<FIntVector, FCell>& P : Cells)
	{
		Free(P.Value);
	}
	Cells.Reset();
	for (UProceduralMeshComponent* C : Pool)
	{
		if (IsValid(C))
		{
			Keep.Remove(C);
			C->DestroyComponent();
		}
	}
	Pool.Reset();
	// (Builds still running finish on their own; nothing is done with them.)
	Pending.Reset();
	Queue.Reset();
}

void FProcRiverWater::Apply(const FIntVector& Key, const FProcWaterMesh& Mesh)
{
	FCell& Cell = Cells.FindOrAdd(Key);
	Free(Cell);
	AActor* A = Owner.Get();
	if (!A || Mesh.Triangles.Num() == 0 || !Material.IsValid())
	{
		return;
	}
	UProceduralMeshComponent* C = nullptr;
	while (Pool.Num() > 0 && !C)
	{
		C = Pool.Pop();
		C = IsValid(C) ? C : nullptr;
	}
	if (!C)
	{
		C = NewObject<UProceduralMeshComponent>(A, NAME_None, RF_Transient);
		C->SetMobility(EComponentMobility::Movable);
		C->SetUsingAbsoluteLocation(true);
		C->SetUsingAbsoluteRotation(true);
		C->SetUsingAbsoluteScale(true);
		C->SetCanEverAffectNavigation(false);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCastShadow(false);
		C->bAffectDistanceFieldLighting = false;
		C->bVisibleInRayTracing = false;
		C->SetupAttachment(A->GetRootComponent());
		C->RegisterComponent();
		Keep.Add(C);
	}
	TArray<FVector> Normals;
	Normals.Init(FVector::UpVector, Mesh.Vertices.Num());
	TArray<FProcMeshTangent> Tangents;
	Tangents.Reserve(Mesh.TangentX.Num());
	for (const FVector3f& T : Mesh.TangentX)
	{
		Tangents.Add(FProcMeshTangent(FVector(T), false));
	}
	const TArray<FVector2D> None;
	C->SetWorldLocation(Mesh.Origin);
	C->CreateMeshSection(0, Mesh.Vertices, Mesh.Triangles, Normals, Mesh.UV0, Mesh.UV1, None, None, Mesh.Colors, Tangents, false);
	C->SetMaterial(0, Material.Get());
	C->SetVisibility(true);
	Cell.Comp = C;
}

void FProcRiverWater::Update(const FVector& View, double RenderDistanceCm)
{
	const FProcLandTiles* Tiles = Gen.IsValid() ? Gen->GetLandTiles() : nullptr;
	if (!Tiles)
	{
		return;
	}
	// Finished builds go on screen, a couple a frame.
	int32 Applied = 0;
	for (auto It = Pending.CreateIterator(); It && Applied < 3; ++It)
	{
		if (!It->Value.IsCompleted())
		{
			continue;
		}
		TSharedPtr<FProcWaterMesh> M = It->Value.GetResult();
		const FIntVector Key = It->Key;
		It.RemoveCurrent();
		if (M.IsValid() && Cells.Contains(Key))
		{
			Apply(Key, *M);
			++Applied;
		}
	}

	// Which squares are wanted (looked at again once the view has moved on a little).
	const double CellCm = FProcLandTiles::WaterCellM * 100.0;
	if (FVector::DistSquared2D(View, LastView) > FMath::Square(20000.0) || RenderDistanceCm != LastReachCm)
	{
		LastView = View;
		LastReachCm = RenderDistanceCm;
		TSet<FIntVector> Want;
		auto Gather = [&](double Reach, int32 Near)
		{
			const int32 X0 = FMath::FloorToInt32((View.X - Reach) / CellCm), X1 = FMath::FloorToInt32((View.X + Reach) / CellCm);
			const int32 Y0 = FMath::FloorToInt32((View.Y - Reach) / CellCm), Y1 = FMath::FloorToInt32((View.Y + Reach) / CellCm);
			for (int32 Y = Y0; Y <= Y1; ++Y)
			{
				for (int32 X = X0; X <= X1; ++X)
				{
					const double Dx = FMath::Max3(X * CellCm - View.X, 0.0, View.X - (X + 1) * CellCm);
					const double Dy = FMath::Max3(Y * CellCm - View.Y, 0.0, View.Y - (Y + 1) * CellCm);
					if (Dx * Dx + Dy * Dy <= Reach * Reach)
					{
						Want.Add(FIntVector(X, Y, Near));
					}
				}
			}
		};
		Gather(RenderDistanceCm, 0);
		Gather(StreamReachCm, 1);
		for (auto It = Cells.CreateIterator(); It; ++It)
		{
			if (!Want.Contains(It->Key))
			{
				Free(It->Value);
				Pending.Remove(It->Key);
				It.RemoveCurrent();
			}
		}
		Queue.Reset();
		for (const FIntVector& K : Want)
		{
			if (!Cells.Contains(K))
			{
				Queue.Add(K);
			}
		}
		// Nearest last (popped first); the small streams before the far squares at the same distance.
		auto Dist = [&](const FIntVector& K) { return FVector2D::Distance(FVector2D((K.X + 0.5) * CellCm, (K.Y + 0.5) * CellCm), FVector2D(View)) - K.Z * 50000.0; };
		Queue.Sort([&](const FIntVector& A, const FIntVector& B) { return Dist(A) > Dist(B); });
	}
	// Start a few builds at a time (they share the workers with the terrain).
	while (Queue.Num() > 0 && Pending.Num() < 3)
	{
		const FIntVector Key = Queue.Pop(EAllowShrinking::No);
		Cells.FindOrAdd(Key);
		TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> G = Gen;
		Pending.Add(Key, UE::Tasks::Launch(UE_SOURCE_LOCATION, [G, Key]()
		{
			TSharedPtr<FProcWaterMesh> M = MakeShared<FProcWaterMesh>();
			if (const FProcLandTiles* T = G->GetLandTiles())
			{
				T->BuildWaterMesh(FIntPoint(Key.X, Key.Y), Key.Z == 1, *M);
			}
			return M;
		}, LowLevelTasks::ETaskPriority::BackgroundNormal));
	}
}
