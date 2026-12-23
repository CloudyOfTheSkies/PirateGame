#include "OceanPlantLoader.h"

#include "ProceduralOceanWorld.h"
#include "ProcPlantSpecies.h"
#include "ProcWorldGenerator.h"
#include "Engine/StaticMesh.h"

namespace OceanPlantLoad
{
	/** How far round the view the climates are looked at (the trees are drawn to about 1.5 km). */
	constexpr double ReachCm = 220000.0;
	/** Looked at again when the view has moved this far. */
	constexpr double RecheckCm = 40000.0;
	/** A row not wanted for this long is let go of. */
	constexpr double ForgetSeconds = 30.0;
}

void FOceanPlantLoader::WantedNear(const TArray<FProcFoliageType>& Foliage, const FProcWorldGenerator& Gen, const FVector& View, TArray<uint8>& Out)
{
	Out.SetNumZeroed(Foliage.Num());
	// The climates over a 5 x 5 look round the view (the sea counts as if an island stood there, at sea level).
	struct FPoint { float T; float Wet; };
	TArray<FPoint, TInlineAllocator<25>> Points;
	for (int32 j = 0; j < 5; ++j)
	{
		for (int32 i = 0; i < 5; ++i)
		{
			const double X = View.X + (i - 2) * OceanPlantLoad::ReachCm * 0.5;
			const double Y = View.Y + (j - 2) * OceanPlantLoad::ReachCm * 0.5;
			const FProcWorldSample Smp = Gen.Sample(X, Y);
			Points.Add({ Gen.MeanTempC(X, FMath::Max(Smp.HeightCm * 0.01, 0.0)), FMath::Clamp(1.f - Smp.Dryness, 0.f, 1.f) });
		}
	}
	float Realms[EPlantRealm::Count];
	ProcPlantSpecies::RealmsAt(Gen, View.X, View.Y, Realms);
	const bool bSouth = Gen.GetLatitudeDeg(View.X) < 0.0;
	auto Grows = [&](const FPlantSpecies& Sp)
	{
		if ((Sp.Hemi > 0 && bSouth) || (Sp.Hemi < 0 && !bSouth))
		{
			return false;
		}
		float RealmW = 0.f;
		for (int32 r = 0; r < EPlantRealm::Count; ++r)
		{
			RealmW += (Sp.Realms & (1 << r)) ? Realms[r] : 0.f;
		}
		if (RealmW <= 0.01f)
		{
			return false;
		}
		for (const FPoint& P : Points)
		{
			if (P.T > Sp.MinTempC - 2.5f && P.T < Sp.MaxTempC + 2.5f && P.Wet > Sp.MinWet - 0.12f && P.Wet < Sp.MaxWet + 0.12f)
			{
				return true;
			}
		}
		return false;
	};
	bool bAnyConifer = false;
	TArray<int32> ConeRows;
	for (int32 i = 0; i < Foliage.Num(); ++i)
	{
		const FProcFoliageType& T = Foliage[i];
		if (T.Species.IsEmpty())
		{
			if (T.Child == EProcFoliageChild::Cones && T.SoftMeshes.Num() > 0)
			{
				ConeRows.Add(i); // (every conifer's cones: wanted where any conifer is)
			}
			else
			{
				Out[i] = 1;
			}
			continue;
		}
		const FPlantSpecies* Sp = ProcPlantSpecies::Find(T.Species);
		Out[i] = Sp && Grows(*Sp) ? 1 : 0;
		bAnyConifer |= Out[i] && Sp && Sp->Fruit == EPlantFruit::Cone && T.Child == EProcFoliageChild::None;
	}
	for (int32 i : ConeRows)
	{
		Out[i] = bAnyConifer ? 1 : 0;
	}
}

bool FOceanPlantLoader::Update(TArray<FProcFoliageType>& Foliage, const FProcWorldGenerator& Gen, const FVector& View, double NowSeconds)
{
	bool bChanged = false;
	// Rows whose models came in.
	for (auto It = Loading.CreateIterator(); It; ++It)
	{
		if (!It->Value.IsValid() || It->Value->HasLoadCompleted() || It->Value->WasCanceled())
		{
			if (Foliage.IsValidIndex(It->Key))
			{
				FProcFoliageType& T = Foliage[It->Key];
				T.Meshes.Reset();
				T.BareMeshes.Reset();
				bool bAny = false;
				for (const TSoftObjectPtr<UStaticMesh>& M : T.SoftMeshes)
				{
					UStaticMesh* Mesh = M.Get();
					T.Meshes.Add(Mesh);
					bAny |= Mesh != nullptr;
				}
				for (const TSoftObjectPtr<UStaticMesh>& M : T.SoftBareMeshes)
				{
					T.BareMeshes.Add(M.Get());
				}
				if (!bAny)
				{
					T.Meshes.Reset(); // (none built yet: the row stays empty)
					Failed.Add(It->Key);
				}
				bChanged = true;
			}
			It.RemoveCurrent();
		}
	}

	// Which rows grow near here (looked at again as the view moves on).
	if (LastGen != &Gen || LastRows != Foliage.Num())
	{
		Reset();
		LastGen = &Gen;
		LastRows = Foliage.Num();
	}
	if (FVector::Dist2D(View, LastView) > OceanPlantLoad::RecheckCm)
	{
		LastView = View;
		TArray<uint8> Now;
		WantedNear(Foliage, Gen, View, Now);
		Wanted = MoveTemp(Now);
		UnwantedSince.SetNum(Foliage.Num());
		for (int32 i = 0; i < Foliage.Num(); ++i)
		{
			if (Wanted[i])
			{
				UnwantedSince[i] = 0.0;
			}
			else if (UnwantedSince[i] <= 0.0)
			{
				UnwantedSince[i] = NowSeconds;
			}
		}
		bChanged = true;
	}

	// Load the wanted rows that are not in yet.
	for (int32 i = 0; i < Foliage.Num() && i < Wanted.Num(); ++i)
	{
		FProcFoliageType& T = Foliage[i];
		if (!Wanted[i] || T.SoftMeshes.Num() == 0 || T.Meshes.Num() > 0 || Loading.Contains(i) || Failed.Contains(i))
		{
			continue;
		}
		TArray<FSoftObjectPath> Paths;
		for (const TSoftObjectPtr<UStaticMesh>& M : T.SoftMeshes)
		{
			if (!M.IsNull())
			{
				Paths.Add(M.ToSoftObjectPath());
			}
		}
		for (const TSoftObjectPtr<UStaticMesh>& M : T.SoftBareMeshes)
		{
			if (!M.IsNull())
			{
				Paths.Add(M.ToSoftObjectPath());
			}
		}
		if (Paths.Num() == 0)
		{
			continue;
		}
		Loading.Add(i, Streamable.RequestAsyncLoad(Paths, FStreamableDelegate(), FStreamableManager::AsyncLoadHighPriority));
	}
	return bChanged;
}

void FOceanPlantLoader::RowsToForget(const TArray<FProcFoliageType>& Foliage, TArray<int32>& Out, double NowSeconds) const
{
	for (int32 i = 0; i < Foliage.Num() && i < Wanted.Num() && i < UnwantedSince.Num(); ++i)
	{
		if (!Wanted[i] && Foliage[i].SoftMeshes.Num() > 0 && Foliage[i].Meshes.Num() > 0 && UnwantedSince[i] > 0.0 &&
			NowSeconds - UnwantedSince[i] > OceanPlantLoad::ForgetSeconds)
		{
			Out.Add(i);
		}
	}
}

void FOceanPlantLoader::Forgot(int32 TypeIndex)
{
	if (UnwantedSince.IsValidIndex(TypeIndex))
	{
		UnwantedSince[TypeIndex] = 0.0;
	}
}

void FOceanPlantLoader::Reset()
{
	for (TPair<int32, TSharedPtr<FStreamableHandle>>& L : Loading)
	{
		if (L.Value.IsValid())
		{
			L.Value->CancelHandle();
		}
	}
	Loading.Reset();
	Failed.Reset();
	Wanted.Reset();
	UnwantedSince.Reset();
	LastView = FVector(1e30);
	LastGen = nullptr;
	LastRows = -1;
}

int32 FOceanPlantLoader::NumLoaded(const TArray<FProcFoliageType>& Foliage) const
{
	int32 N = 0;
	for (const FProcFoliageType& T : Foliage)
	{
		N += T.SoftMeshes.Num() > 0 && T.Meshes.Num() > 0 ? 1 : 0;
	}
	return N;
}
