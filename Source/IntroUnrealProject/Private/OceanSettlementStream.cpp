#include "OceanSettlementStream.h"

#include "OceanBuildingKit.h"
#include "ProcWorldGenerator.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

DEFINE_LOG_CATEGORY_STATIC(LogOceanTowns, Log, All);

namespace
{
	// (The buildings are Nanite meshes: drawing them far off costs little more than the blocks standing in for them.)
	constexpr double NearCm = 300000.0;      // a settlement's own buildings within this of its edge...
	constexpr double LeaveNearCm = 340000.0; // ...until the view is this far off again
	constexpr double CollisionCm = 40000.0;  // and they are solid within this
	constexpr double MaxReachCm = 1200000.0;
	constexpr double RelistCm = 15000.0;
	constexpr int32 MaxLayoutTasks = 2;
	constexpr int32 MeshesPerFrame = 6;

	bool IsPaving(int32 Mesh)
	{
		const OceanBuildings::EKind K = OceanBuildings::Catalogue()[Mesh].Kind;
		return K == OceanBuildings::EKind::LaneCobble || K == OceanBuildings::EKind::LaneDirt;
	}
}

FOceanSettlementStream::FOceanSettlementStream(AActor& InOwner, TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> InGen,
	TArray<TObjectPtr<UActorComponent>>& InKeep, bool bInCollision)
	: Owner(&InOwner), Gen(InGen), Keep(InKeep), bAllowCollision(bInCollision)
{
}

bool FOceanSettlementStream::LoadMeshes()
{
	if (bTriedMeshes)
	{
		return Meshes.Num() > 0;
	}
	bTriedMeshes = true;
	const TArray<OceanBuildings::FMeshDef>& Cat = OceanBuildings::Catalogue();
	int32 Missing = 0;
	for (const OceanBuildings::FMeshDef& D : Cat)
	{
		UStaticMesh* M = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/OceanWorld/Meshes/%s.%s"), *D.Name, *D.Name), nullptr, LOAD_NoWarn);
		Missing += M ? 0 : 1;
		Meshes.Emplace(M);
	}
	for (int32 s = 0; s < OceanBuildings::NumFarShapes; ++s)
	{
		const FString Name = OceanBuildings::FarMeshName(s);
		FarMeshes.Emplace(LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/OceanWorld/Meshes/%s.%s"), *Name, *Name), nullptr, LOAD_NoWarn));
	}
	UMaterialInterface* Near = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/OceanWorld/Materials/M_OW_Buildings.M_OW_Buildings"), nullptr, LOAD_NoWarn);
	UMaterialInterface* Far = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/OceanWorld/Materials/M_OW_FarBuildings.M_OW_FarBuildings"), nullptr, LOAD_NoWarn);
	if (Missing == Cat.Num() || !Near)
	{
		UE_LOG(LogOceanTowns, Warning, TEXT("The settlements' buildings are missing: no towns are drawn (build them with -run=OceanWorld -Settlements)"));
		Meshes.Reset();
		return false;
	}
	if (Missing > 0)
	{
		UE_LOG(LogOceanTowns, Warning, TEXT("%d of the %d building meshes are missing (rebuild them with -run=OceanWorld -Settlements)"), Missing, Cat.Num());
	}
	NearMID.Reset(UMaterialInstanceDynamic::Create(Near, Owner.Get()));
	if (Far)
	{
		FarMID.Reset(UMaterialInstanceDynamic::Create(Far, Owner.Get()));
	}
	UE_LOG(LogOceanTowns, Log, TEXT("Settlements: %d building meshes, %d far shapes"), Cat.Num() - Missing, FarMeshes.Num());
	return true;
}

UInstancedStaticMeshComponent* FOceanSettlementStream::NewComponent(UStaticMesh* Mesh, bool bFar)
{
	AActor* A = Owner.Get();
	UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(A, NAME_None, RF_Transient);
	C->SetStaticMesh(Mesh);
	C->SetMobility(EComponentMobility::Movable);
	C->SetUsingAbsoluteLocation(true);
	C->SetUsingAbsoluteRotation(true);
	C->SetUsingAbsoluteScale(true);
	C->SetCanEverAffectNavigation(false);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->bReceivesDecals = false;
	if (bFar)
	{
		// (Hundreds of tiny blocks far off: out of the ray tracing scene and Lumen's cards, as the far trees are.)
		C->SetNumCustomDataFloats(4);
		C->bVisibleInRayTracing = false;
		C->bAffectDynamicIndirectLighting = false;
		C->bAffectDistanceFieldLighting = false;
		C->SetCastContactShadow(false);
		if (FarMID.IsValid())
		{
			C->SetMaterial(0, FarMID.Get());
		}
	}
	else if (NearMID.IsValid())
	{
		C->SetMaterial(0, NearMID.Get());
	}
	C->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
	C->SetupAttachment(A->GetRootComponent());
	C->RegisterComponent();
	Keep.Add(C);
	return C;
}

void FOceanSettlementStream::FreeNear(FTown& T)
{
	for (UInstancedStaticMeshComponent* C : T.Comps)
	{
		if (IsValid(C))
		{
			C->ClearInstances();
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			C->SetVisibility(false);
			Pool.FindOrAdd(Meshes.IndexOfByPredicate([C](const TStrongObjectPtr<UStaticMesh>& M) { return M.Get() == C->GetStaticMesh(); })).Add(C);
		}
	}
	T.Comps.Reset();
	T.bNearDone = false;
	T.bCollision = false;
}

void FOceanSettlementStream::BuildNear(FTown& T, int32 Budget)
{
	if (T.ByMesh.Num() == 0 && T.Layout.IsValid())
	{
		TMap<int32, TArray<FTransform>> Group;
		for (const FOceanPlaced& P : T.Layout->Placed)
		{
			if (Meshes.IsValidIndex(P.Mesh) && Meshes[P.Mesh].IsValid())
			{
				Group.FindOrAdd(P.Mesh).Add(P.Transform);
			}
		}
		for (TPair<int32, TArray<FTransform>>& It : Group)
		{
			T.ByMesh.Emplace(It.Key, MoveTemp(It.Value));
		}
	}
	while (Budget-- > 0 && T.Comps.Num() < T.ByMesh.Num())
	{
		const TPair<int32, TArray<FTransform>>& Group = T.ByMesh[T.Comps.Num()];
		UInstancedStaticMeshComponent* C = nullptr;
		if (TArray<UInstancedStaticMeshComponent*>* Spare = Pool.Find(Group.Key))
		{
			while (Spare->Num() > 0 && !C)
			{
				C = Spare->Pop();
				C = IsValid(C) ? C : nullptr;
			}
		}
		if (!C)
		{
			C = NewComponent(Meshes[Group.Key].Get(), false);
		}
		C->SetVisibility(true);
		C->SetWorldLocation(T.Site.Center);
		const bool bPaving = IsPaving(Group.Key);
		C->SetCastShadow(!bPaving);
		C->AddInstances(Group.Value, false, true);
		if (T.bCollision && !bPaving)
		{
			C->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		}
		T.Comps.Add(C);
	}
	if (T.Comps.Num() >= T.ByMesh.Num() && !T.bNearDone)
	{
		T.bNearDone = true;
		int32 N = 0;
		for (const auto& G : T.ByMesh)
		{
			N += G.Value.Num();
		}
		UE_LOG(LogOceanTowns, Log, TEXT("Built %s: %d pieces of %d meshes, %.1f km away"), *T.Site.Describe(), N, T.ByMesh.Num(), FMath::Max(T.DistCm, 0.0) / 100000.0);
	}
}

void FOceanSettlementStream::SetCollision(FTown& T, bool bOn)
{
	T.bCollision = bOn;
	for (int32 i = 0; i < T.Comps.Num(); ++i)
	{
		UInstancedStaticMeshComponent* C = T.Comps[i];
		if (IsValid(C) && T.ByMesh.IsValidIndex(i) && !IsPaving(T.ByMesh[i].Key))
		{
			C->SetCollisionEnabled(bOn ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
		}
	}
}

void FOceanSettlementStream::RebuildFar()
{
	bFarDirty = false;
	if (FarComps.Num() == 0)
	{
		for (int32 s = 0; s < FarMeshes.Num(); ++s)
		{
			FarComps.Add(FarMeshes[s].IsValid() ? NewComponent(FarMeshes[s].Get(), true) : nullptr);
		}
	}
	TArray<TArray<FTransform>> Xf;
	TArray<TArray<FVector4f>> Data;
	Xf.SetNum(FarComps.Num());
	Data.SetNum(FarComps.Num());
	const TArray<OceanBuildings::FMeshDef>& Cat = OceanBuildings::Catalogue();
	FVector Anchor = FVector::ZeroVector;
	bool bAnchor = false;
	for (const TPair<uint64, FTown>& It : Towns)
	{
		const FTown& T = It.Value;
		if (!T.bInFar || !T.Layout.IsValid())
		{
			continue;
		}
		if (!bAnchor)
		{
			Anchor = T.Site.Center;
			bAnchor = true;
		}
		for (const FOceanPlaced& P : T.Layout->Placed)
		{
			if (!Cat.IsValidIndex(P.Mesh))
			{
				continue;
			}
			for (const OceanBuildings::FFarPart& Part : Cat[P.Mesh].Far)
			{
				if (!Xf.IsValidIndex(Part.Shape))
				{
					continue;
				}
				// (Each building's far colour wanders a little, as its paint does.)
				const float Tint = 0.9f + 0.2f * float((P.Mesh * 7919 + Xf[Part.Shape].Num() * 104729) % 97) / 97.f;
				Xf[Part.Shape].Add(Part.Local * P.Transform);
				Data[Part.Shape].Add(FVector4f(Part.Color.R * Tint, Part.Color.G * Tint, Part.Color.B * Tint, Part.Windows));
			}
		}
	}
	FarInstances = 0;
	for (int32 s = 0; s < FarComps.Num(); ++s)
	{
		UInstancedStaticMeshComponent* C = FarComps[s];
		if (!IsValid(C))
		{
			continue;
		}
		C->ClearInstances();
		if (Xf[s].Num() == 0)
		{
			C->SetVisibility(false);
			continue;
		}
		C->SetVisibility(true);
		C->SetWorldLocation(Anchor);
		C->SetCullDistances(0, int32(FMath::Min(LastReachCm, 2.0e9)));
		C->AddInstances(Xf[s], false, true);
		for (int32 i = 0; i < Data[s].Num(); ++i)
		{
			const float V[4] = { Data[s][i].X, Data[s][i].Y, Data[s][i].Z, Data[s][i].W };
			C->SetCustomData(i, MakeArrayView(V, 4), false);
		}
		C->MarkRenderStateDirty();
		FarInstances += Xf[s].Num();
	}
}

void FOceanSettlementStream::Update(const FVector& View, double RenderDistanceCm, float Night)
{
	AActor* A = Owner.Get();
	const FOceanSettlementMap* Map = Gen.IsValid() ? Gen->GetSettlements() : nullptr;
	if (!A || !Map || !LoadMeshes())
	{
		return;
	}
	LastView = View;
	const double Reach = FMath::Min(RenderDistanceCm, MaxReachCm);
	if (Reach != LastReachCm)
	{
		LastReachCm = Reach;
		LastListView = FVector(1e30);
		bFarDirty = true;
	}

	// Which settlements are in reach: looked over on a worker thread when the view has moved on.
	if (bListing && ListTask.IsCompleted())
	{
		bListing = false;
		const TArray<FOceanSettlement>& Found = ListTask.GetResult();
		TSet<uint64> Seen;
		for (const FOceanSettlement& S : Found)
		{
			Seen.Add(S.Id);
			if (!Towns.Contains(S.Id))
			{
				FTown& T = Towns.Add(S.Id);
				T.Site = S;
				T.Layout = Map->FindLayout(S.Id);
				if (T.Layout.IsValid())
				{
					T.Site.Center = T.Layout->Middle;
				}
			}
		}
		for (auto It = Towns.CreateIterator(); It; ++It)
		{
			FTown& T = It.Value();
			if (!Seen.Contains(It.Key()) && !T.bNear && !T.bPending)
			{
				bFarDirty |= T.bInFar;
				It.RemoveCurrent();
			}
		}
	}
	if (!bListing && FVector::DistSquared2D(View, LastListView) > RelistCm * RelistCm)
	{
		LastListView = View;
		bListing = true;
		TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> G = Gen;
		const FVector2D V2(View);
		const double R = Reach;
		ListTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, [G, V2, R]()
		{
			TArray<FOceanSettlement> Near, Out;
			G->GetSettlements()->SitesTouching(FBox2D(V2 - FVector2D(R, R), V2 + FVector2D(R, R)), Near);
			for (FOceanSettlement& S : Near)
			{
				if (FVector2D::Distance(FVector2D(S.Center), V2) < R + S.RadiusCm)
				{
					Out.Add(MoveTemp(S));
				}
			}
			return Out;
		}, UE::Tasks::ETaskPriority::BackgroundNormal);
	}

	// Their layouts, worked out on worker threads, nearest first.
	for (auto It = LayoutTasks.CreateIterator(); It; ++It)
	{
		if (!It.Value().IsCompleted())
		{
			continue;
		}
		if (FTown* T = Towns.Find(It.Key()))
		{
			T->Layout = It.Value().GetResult();
			T->Site.Center = T->Layout.IsValid() ? T->Layout->Middle : T->Site.Center;
			T->bPending = false;
			bFarDirty = true;
		}
		It.RemoveCurrent();
	}
	if (LayoutTasks.Num() < MaxLayoutTasks)
	{
		FTown* Best = nullptr;
		double BestD = 1e300;
		for (TPair<uint64, FTown>& It : Towns)
		{
			FTown& T = It.Value;
			const double D = FVector::Dist2D(View, T.Site.Center);
			if (!T.Layout.IsValid() && !T.bPending && D < BestD)
			{
				Best = &T;
				BestD = D;
			}
		}
		if (Best)
		{
			Best->bPending = true;
			TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> G = Gen;
			const FOceanSettlement S = Best->Site;
			LayoutTasks.Add(S.Id, UE::Tasks::Launch(UE_SOURCE_LOCATION, [G, S]() { return G->GetSettlements()->GetLayout(S); }));
		}
	}

	// Near: their own buildings (a few meshes a frame), solid close to; further off, in the far blocks.
	int32 Budget = MeshesPerFrame;
	for (TPair<uint64, FTown>& It : Towns)
	{
		FTown& T = It.Value;
		T.DistCm = FVector::Dist2D(View, T.Site.Center) - T.Site.RadiusCm;
		if (!T.Layout.IsValid())
		{
			continue;
		}
		if (!T.bNear && T.DistCm < NearCm)
		{
			T.bNear = true;
			T.bCollision = bAllowCollision && T.DistCm < CollisionCm;
		}
		else if (T.bNear && T.DistCm > LeaveNearCm)
		{
			FreeNear(T);
			T.bNear = false;
		}
		if (T.bNear)
		{
			if (!T.bNearDone)
			{
				BuildNear(T, Budget);
				Budget = FMath::Max(Budget - 1, 1);
			}
			const bool bWantCollision = bAllowCollision && T.DistCm < CollisionCm;
			if (bWantCollision != T.bCollision)
			{
				SetCollision(T, bWantCollision);
			}
		}
		// In the far blocks until its own buildings are all up.
		const bool bFar = !(T.bNear && T.bNearDone);
		if (bFar != T.bInFar)
		{
			T.bInFar = bFar;
			bFarDirty = true;
		}
	}
	if (bFarDirty)
	{
		RebuildFar();
	}

	// Lights at night.
	if (FMath::Abs(Night - AppliedNight) > 0.01f)
	{
		AppliedNight = Night;
		if (NearMID.IsValid())
		{
			NearMID->SetScalarParameterValue(TEXT("Night"), Night);
		}
		if (FarMID.IsValid())
		{
			FarMID->SetScalarParameterValue(TEXT("Night"), Night);
		}
	}
}

bool FOceanSettlementStream::IsSettled() const
{
	if (Meshes.Num() == 0)
	{
		return true;
	}
	if (bListing || LayoutTasks.Num() > 0 || LastListView.X > 1e29)
	{
		return false;
	}
	for (const TPair<uint64, FTown>& It : Towns)
	{
		if (!It.Value.Layout.IsValid() || (It.Value.bNear && !It.Value.bNearDone))
		{
			return false;
		}
	}
	return true;
}

bool FOceanSettlementStream::GetNearest(const FVector& At, FOceanSettlement& Out, double& OutDistCm) const
{
	double Best = 1e300;
	for (const TPair<uint64, FTown>& It : Towns)
	{
		const double D = FVector::Dist2D(At, It.Value.Site.Center);
		if (D < Best)
		{
			Best = D;
			Out = It.Value.Site;
		}
	}
	OutDistCm = Best;
	return Best < 1e299;
}

TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe> FOceanSettlementStream::GetLayout(uint64 Id) const
{
	const FTown* T = Towns.Find(Id);
	return T ? T->Layout : nullptr;
}

bool FOceanSettlementStream::IsBuilt(uint64 Id, bool bWithCollision) const
{
	const FTown* T = Towns.Find(Id);
	return T && T->bNear && T->bNearDone && (!bWithCollision || T->bCollision);
}

void FOceanSettlementStream::ForEachLaidOut(TFunctionRef<void(const FOceanSettlement&, const FOceanSettlementLayout&, double)> Fn) const
{
	for (const TPair<uint64, FTown>& It : Towns)
	{
		if (It.Value.Layout.IsValid())
		{
			Fn(It.Value.Site, *It.Value.Layout, It.Value.DistCm);
		}
	}
}

FOceanSettlementStream::FStats FOceanSettlementStream::GetStats() const
{
	FStats S;
	for (const TPair<uint64, FTown>& It : Towns)
	{
		const FTown& T = It.Value;
		++S.InReach;
		S.Near += T.bNear ? 1 : 0;
		S.Far += T.bInFar ? 1 : 0;
		S.Components += T.Comps.Num();
		for (int32 i = 0; i < T.Comps.Num() && i < T.ByMesh.Num(); ++i)
		{
			S.NearInstances += T.ByMesh[i].Value.Num();
		}
	}
	S.FarInstances = FarInstances;
	return S;
}

void FOceanSettlementStream::Release()
{
	auto Kill = [this](UInstancedStaticMeshComponent* C)
	{
		if (IsValid(C))
		{
			Keep.Remove(C);
			C->DestroyComponent();
		}
	};
	for (TPair<uint64, FTown>& It : Towns)
	{
		for (UInstancedStaticMeshComponent* C : It.Value.Comps)
		{
			Kill(C);
		}
	}
	for (TPair<int32, TArray<UInstancedStaticMeshComponent*>>& It : Pool)
	{
		for (UInstancedStaticMeshComponent* C : It.Value)
		{
			Kill(C);
		}
	}
	for (UInstancedStaticMeshComponent* C : FarComps)
	{
		Kill(C);
	}
	Towns.Reset();
	Pool.Reset();
	FarComps.Reset();
	LayoutTasks.Reset();
	bListing = false;
}
