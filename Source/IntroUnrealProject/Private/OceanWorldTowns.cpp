// The world actor's side of the settlements (OceanSettlements.h): streaming them round the view, the welcome, their
// people, and the /town command.

#include "ProceduralOceanWorld.h"
#include "OceanSettlements.h"
#include "OceanSettlementStream.h"
#include "OceanSkyCycle.h"
#include "OceanTownsfolk.h"
#include "PirateLook.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"

DEFINE_LOG_CATEGORY_STATIC(LogOceanTownLife, Log, All);

namespace
{
	const TCHAR* Compass(const FVector2D& D)
	{
		// X is north, Y is east.
		static const TCHAR* Names[] = { TEXT("north"), TEXT("north-east"), TEXT("east"), TEXT("south-east"), TEXT("south"), TEXT("south-west"), TEXT("west"), TEXT("north-west") };
		const double A = FMath::Atan2(D.Y, D.X); // 0 north, +90 east
		const int32 i = (FMath::RoundToInt32(A / (PI / 4.0)) + 8) % 8;
		return Names[i];
	}

	int32 PeopleFor(EOceanSettlementTier T, FRandomStream& R)
	{
		switch (T)
		{
		case EOceanSettlementTier::Hamlet: return R.RandRange(2, 3);
		case EOceanSettlementTier::Village: return R.RandRange(4, 6);
		case EOceanSettlementTier::Town: return R.RandRange(6, 9);
		default: return R.RandRange(10, 14);
		}
	}
}

void AProceduralOceanWorld::UpdateSettlements(const FVector& View)
{
	static const bool bNoTowns = FParse::Param(FCommandLine::Get(), TEXT("OceanWorldNoTowns"));
	if (Settlements.IsValid() && !Settlements->Uses(Generator.Get()))
	{
		Settlements->Release();
		Settlements.Reset();
	}
	if (!Settlements.IsValid() && Generator.IsValid() && !bNoTowns)
	{
		Settlements = MakeShared<FOceanSettlementStream>(*this, Generator, SettlementComponents, !IsEditorPreview());
	}
	if (!Settlements.IsValid())
	{
		return;
	}
	// (Windows and lanterns light up as the daylight goes.)
	const float Night = SkyCycle ? 1.f - FMath::SmoothStep(0.04f, 0.4f, SkyCycle->GetDaylight()) : 0.f;
	Settlements->Update(View, RenderDistanceCm(), Night);
}

bool AProceduralOceanWorld::GetSettlementHere(FOceanSettlement& Out) const
{
	FVector Loc;
	FRotator View;
	double D = 0.0;
	return Settlements.IsValid() && GetPlayerPosition(Loc, View) && Settlements->GetNearest(Loc, Out, D) && D < Out.RadiusCm;
}

void AProceduralOceanWorld::ClearTownsfolk()
{
	for (const TWeakObjectPtr<AOceanTownsfolk>& T : Townsfolk)
	{
		if (AOceanTownsfolk* A = T.Get())
		{
			A->Destroy();
		}
	}
	Townsfolk.Reset();
	TownsfolkFor = 0;
}

void AProceduralOceanWorld::UpdateTownLife(float DeltaSeconds)
{
	UpdateLandingHold();
	if (!Settlements.IsValid() || !Generator.IsValid())
	{
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now < NextTownCheck)
	{
		return;
	}
	NextTownCheck = Now + 0.5;
	FVector Loc;
	FRotator View;
	if (!GetPlayerPosition(Loc, View))
	{
		return;
	}
	FOceanSettlement S;
	double D = 1e30;
	const bool bAny = Settlements->GetNearest(Loc, S, D);
	HereId = bAny && D < S.RadiusCm ? S.Id : 0;

	// A welcome on the way in (once each time).
	if (bAny && D < S.RadiusCm * 0.8 && WelcomedTo != S.Id)
	{
		WelcomedTo = S.Id;
		if (!bTourActive)
		{
			ShowMessage(FString::Printf(TEXT("Welcome to %s"), *S.Describe()), EOceanMessage::Info, 5.f);
		}
		UE_LOG(LogOceanTownLife, Log, TEXT("The player came into %s"), *S.Describe());
	}
	if (WelcomedTo != 0 && (!bAny || S.Id != WelcomedTo || D > S.RadiusCm * 1.3))
	{
		WelcomedTo = 0;
	}

	// Its people: out once its buildings stand (and are solid), gone again when the player has left.
	if (TownsfolkFor != 0 && (!bAny || S.Id != TownsfolkFor || D > S.RadiusCm + 25000.0))
	{
		UE_LOG(LogOceanTownLife, Log, TEXT("The townsfolk go in (%d)"), Townsfolk.Num());
		ClearTownsfolk();
	}
	for (int32 i = Townsfolk.Num() - 1; i >= 0; --i)
	{
		AOceanTownsfolk* A = Townsfolk[i].Get();
		if (!A || A->GetActorLocation().Z < -20000.0 || FVector::Dist2D(A->GetActorLocation(), Loc) > 50000.0)
		{
			if (A)
			{
				A->Destroy();
			}
			Townsfolk.RemoveAt(i);
		}
	}
	static const bool bNoPeople = FParse::Param(FCommandLine::Get(), TEXT("OceanWorldNoTownsfolk"));
	if (bNoPeople || !bAny || TownsfolkFor != 0 || D > S.RadiusCm + 5000.0 || !Settlements->IsBuilt(S.Id, true))
	{
		return;
	}
	const TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe> Layout = Settlements->GetLayout(S.Id);
	ACharacter* Player = PlayerMeshAppliedTo.Get();
	if (!Layout.IsValid() || Layout->Paths.Num() == 0 || !Player || !Player->GetMesh() || !Player->GetMesh()->GetSkeletalMeshAsset())
	{
		return;
	}
	USkeletalMeshComponent* Body = Player->GetMesh();
	USkeletalMesh* Mesh = Body->GetSkeletalMeshAsset();
	UClass* Anim = Body->GetAnimClass();
	const FTransform Offset = Body->GetRelativeTransform();
	float Radius = 34.f, HalfHeight = 92.f;
	if (const UCapsuleComponent* Cap = Player->GetCapsuleComponent())
	{
		Cap->GetUnscaledCapsuleSize(Radius, HalfHeight);
	}
	FRandomStream R(int32(S.Seed ^ 0x70F0u));
	const int32 Count = PeopleFor(S.Tier, R);
	TownsfolkFor = S.Id;
	for (int32 i = 0; i < Count; ++i)
	{
		const int32 Lane = R.RandRange(0, Layout->Paths.Num() - 1);
		const TPair<FVector, FVector>& Path = Layout->Paths[Lane];
		FVector P = FMath::Lerp(Path.Key, Path.Value, R.FRandRange(0.1f, 0.9f));
		if (FVector::Dist2D(P, Loc) < 300.0)
		{
			continue; // (not on top of the player)
		}
		P.Z = Generator->GetHeight(P.X, P.Y) + HalfHeight + 20.0;
		FActorSpawnParameters Sp;
		Sp.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
		Sp.ObjectFlags |= RF_Transient;
		AOceanTownsfolk* T = GetWorld()->SpawnActor<AOceanTownsfolk>(AOceanTownsfolk::StaticClass(), FTransform(FRotator(0.f, R.FRandRange(0.f, 360.f), 0.f), P), Sp);
		if (!T)
		{
			continue;
		}
		T->GetCapsuleComponent()->SetCapsuleSize(Radius, HalfHeight);
		// Townsfolk's clothes: like the pirates', but plainer (no officer's epaulettes or bicornes, few hooks).
		FPirateLook Look = FPirateLook::Random(R);
		Look.bEpaulettes = false;
		Look.Headwear = Look.Headwear == 2 ? (R.FRand() < 0.5f ? 0 : 4) : Look.Headwear;
		Look.bHook = R.FRand() < 0.03f;
		Look.EyePatch = R.FRand() < 0.05f ? 1 : 0;
		T->Setup(Mesh, Anim, Offset, Look, Layout->Paths, Lane, S.Seed + uint32(i) * 7919u);
		T->SettlementId = S.Id;
		Townsfolk.Add(T);
	}
	UE_LOG(LogOceanTownLife, Log, TEXT("%d townsfolk out in %s"), Townsfolk.Num(), *S.Describe());
}

void AProceduralOceanWorld::RunTownCommand(const TArray<FString>& Words, TArray<FString>& Out)
{
	FVector Loc;
	FRotator View;
	if (!GetPlayerPosition(Loc, View))
	{
		Out.Add(TEXT("!There is no player to look from."));
		return;
	}
	const FOceanSettlementMap* Map = Generator->GetSettlements();
	if (!Map)
	{
		Out.Add(TEXT("!This world has no settlements."));
		return;
	}
	bool bGo = false;
	uint32 Mask = 0xF;
	for (int32 i = 1; i < Words.Num(); ++i)
	{
		const FString W = Words[i].ToLower();
		if (W == TEXT("go") || W == TEXT("tp"))
		{
			bGo = true;
		}
		for (int32 t = 0; t < int32(EOceanSettlementTier::Count); ++t)
		{
			const FString Name = FOceanSettlement::TierName(EOceanSettlementTier(t));
			if (W == Name || W == Name + TEXT("s") || (t == 3 && W == TEXT("cities")))
			{
				Mask = 1u << t;
			}
		}
	}
	const FVector2D From(Loc);
	auto Where = [&](const FOceanSettlement& S)
	{
		const FVector2D D = FVector2D(S.Center) - From;
		return FString::Printf(TEXT("%s, %.1f km %s at %s"), *S.Describe(), D.Size() / 100000.0, Compass(D), *Generator->FormatLatLong(S.Center.X, S.Center.Y));
	};
	if (!bGo)
	{
		FOceanSettlement Here;
		if (GetSettlementHere(Here))
		{
			Out.Add(FString::Printf(TEXT("You are in %s."), *Here.Describe()));
		}
		for (int32 t = 0; t < int32(EOceanSettlementTier::Count); ++t)
		{
			if (!(Mask & (1u << t)))
			{
				continue;
			}
			FOceanSettlement S;
			const double Search = t == 3 ? 80000000.0 : (t == 2 ? 30000000.0 : 5000000.0);
			if (Map->FindNearest(From, 1u << t, Search, S))
			{
				Out.Add(TEXT("The nearest ") + FString(FOceanSettlement::TierName(EOceanSettlementTier(t))) + TEXT(": ") + Where(S));
			}
			else
			{
				Out.Add(FString::Printf(TEXT("No %s within %.0f km."), FOceanSettlement::TierName(EOceanSettlementTier(t)), Search / 100000.0));
			}
		}
		Out.Add(TEXT("(/town go takes you to the nearest; /town go city, or hamlet, village or town)"));
		return;
	}
	FOceanSettlement S;
	if (!Map->FindNearest(From, Mask, 100000000.0, S))
	{
		Out.Add(TEXT("!No settlement of that kind found within 1,000 km."));
		return;
	}
	// Its layout now (a moment for a city), to stand in its square or main street.
	const TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe> Layout = Map->GetLayout(S);
	const FVector At = Layout.IsValid() ? Layout->Arrival : S.Center;
	const FString Text = Where(S);
	TeleportPlayer(At + FVector(0, 0, 60), true);
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		const FVector2D Look = (FVector2D(S.Center) - FVector2D(At)).GetSafeNormal();
		PC->SetControlRotation(FRotator(-8.f, Look.IsNearlyZero() ? View.Yaw : FMath::RadiansToDegrees(FMath::Atan2(Look.Y, Look.X)), 0.f));
	}
	Out.Add(TEXT("Took you to ") + Text + TEXT("."));
	UE_LOG(LogOceanTownLife, Log, TEXT("/town go: %s (arrival %s)"), *Text, *At.ToString());
}
