#include "OceanShips.h"

#include "OceanShipModels.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/CollisionProfile.h"

// ----------------------------------------------------------------------------------------------------
// The kinds of ship
// ----------------------------------------------------------------------------------------------------

namespace OceanShips
{
	static TArray<FOceanShipSpec> MakeSpecs()
	{
		TArray<FOceanShipSpec> Out;
		auto Add = [&Out](EOceanShipType Type, const TCHAR* Name, const TCHAR* Text) -> FOceanShipSpec&
		{
			FOceanShipSpec& S = Out.AddDefaulted_GetRef();
			S.Type = Type;
			S.Name = Name;
			S.Description = Text;
			return S;
		};
		{
			FOceanShipSpec& S = Add(EOceanShipType::Sloop, TEXT("Sloop"),
				TEXT("A single mast with a big fore-and-aft mainsail and headsails. Fast and nimble, she slips through shallow water where bigger, faster navy ships cannot follow."));
			S.TopSpeedKnots = 12.f; S.TurnDegPerSec = 11.f; S.ClosestToWindDeg = 45.f;
			S.Cannons = 10; S.Crew = 75; S.CargoTons = 90; S.Hull = 100;
			S.LengthM = 20.f; S.BeamM = 6.2f; S.DraftM = 2.4f; S.FreeboardM = 1.6f;
			S.MastAt = { 0.6f }; S.MastHeightM = { 22.f }; S.MastRig = { EOceanShipRig::ForeAndAft };
			S.GunPortsPerSide = 5; S.HullColor = FLinearColor(0.10f, 0.07f, 0.05f);
		}
		{
			FOceanShipSpec& S = Add(EOceanShipType::Schooner, TEXT("Schooner"),
				TEXT("Two masts and a narrow hull under a great spread of fore-and-aft sail: quick, weatherly, and the favourite of crews raiding along the coast."));
			S.TopSpeedKnots = 11.5f; S.TurnDegPerSec = 9.f; S.ClosestToWindDeg = 45.f;
			S.Cannons = 8; S.Crew = 75; S.CargoTons = 120; S.Hull = 110;
			S.LengthM = 26.f; S.BeamM = 6.4f; S.DraftM = 2.8f; S.FreeboardM = 1.7f;
			S.MastAt = { 0.68f, 0.38f }; S.MastHeightM = { 22.f, 25.f }; S.MastRig = { EOceanShipRig::ForeAndAft, EOceanShipRig::ForeAndAft };
			S.GunPortsPerSide = 4; S.HullColor = FLinearColor(0.05f, 0.09f, 0.08f);
		}
		{
			FOceanShipSpec& S = Add(EOceanShipType::Brigantine, TEXT("Brigantine"),
				TEXT("Two masts: square sails on the foremast and a fore-and-aft mainsail. Nearly as handy as a sloop, bigger, and able to carry far more."));
			S.TopSpeedKnots = 10.5f; S.TurnDegPerSec = 7.5f; S.ClosestToWindDeg = 52.f;
			S.Cannons = 14; S.Crew = 100; S.CargoTons = 180; S.Hull = 150;
			S.LengthM = 30.f; S.BeamM = 8.f; S.DraftM = 3.4f; S.FreeboardM = 2.f;
			S.MastAt = { 0.7f, 0.36f }; S.MastHeightM = { 26.f, 28.f }; S.MastRig = { EOceanShipRig::Square, EOceanShipRig::ForeAndAft };
			S.SternCastle = 0.18f; S.SternCastleM = 0.8f;
			S.GunPortsPerSide = 7; S.HullColor = FLinearColor(0.14f, 0.07f, 0.04f);
		}
		{
			FOceanShipSpec& S = Add(EOceanShipType::Frigate, TEXT("Frigate"),
				TEXT("Three square-rigged masts and a row of guns down each side: the big, hard-hitting flagship of the most feared captains."));
			S.TopSpeedKnots = 11.f; S.TurnDegPerSec = 5.f; S.ClosestToWindDeg = 60.f;
			S.Cannons = 32; S.Crew = 250; S.CargoTons = 400; S.Hull = 320;
			S.LengthM = 44.f; S.BeamM = 11.5f; S.DraftM = 4.8f; S.FreeboardM = 3.8f;
			S.MastAt = { 0.76f, 0.5f, 0.24f }; S.MastHeightM = { 36.f, 42.f, 30.f };
			// (A lateen mizzen with a square topsail over it, as frigates had in the early 1700s.)
			S.MastRig = { EOceanShipRig::Square, EOceanShipRig::Square, EOceanShipRig::Lateen };
			S.SternCastle = 0.3f; S.SternCastleM = 1.7f; S.Forecastle = 0.13f; S.ForecastleM = 1.5f;
			// One covered gun deck under the main deck, and four more guns a side on the quarterdeck.
			S.GunPortsPerSide = 12; S.GunDecks = 1; S.HullColor = FLinearColor(0.06f, 0.05f, 0.04f); S.StripeColor = FLinearColor(0.62f, 0.48f, 0.14f);
		}
		{
			FOceanShipSpec& S = Add(EOceanShipType::Galleon, TEXT("Galleon"),
				TEXT("A great high-sterned cargo ship with two rows of guns down each side and bunks for fifty below them. Built to carry treasure rather than to fight: slow, deep laden, and the prize every pirate hopes to take."));
			S.TopSpeedKnots = 7.5f; S.TurnDegPerSec = 3.5f; S.ClosestToWindDeg = 65.f;
			S.Cannons = 40; S.Crew = 200; S.CargoTons = 800; S.Hull = 380;
			S.LengthM = 50.f; S.BeamM = 14.f; S.DraftM = 6.f; S.FreeboardM = 5.6f;
			S.MastAt = { 0.74f, 0.5f, 0.22f }; S.MastHeightM = { 34.f, 40.f, 26.f };
			S.MastRig = { EOceanShipRig::Square, EOceanShipRig::Square, EOceanShipRig::Lateen };
			S.SternCastle = 0.36f; S.SternCastleM = 2.f; S.PoopDeck = 0.17f; S.PoopM = 1.9f; S.Forecastle = 0.17f; S.ForecastleM = 2.f;
			S.GunPortsPerSide = 10; S.GunDecks = 2; S.Bunks = 50;
			S.HullColor = FLinearColor(0.22f, 0.10f, 0.05f); S.StripeColor = FLinearColor(0.75f, 0.56f, 0.12f);
		}
		{
			FOceanShipSpec& S = Add(EOceanShipType::Rowboat, TEXT("Rowing boat"),
				TEXT("A little open boat pulled with two pairs of oars: a fisherman's, or a ship's jolly boat to row ashore in."));
			S.TopSpeedKnots = 4.f; S.TurnDegPerSec = 30.f; S.ClosestToWindDeg = 90.f;
			S.Cannons = 0; S.Crew = 4; S.CargoTons = 1; S.Hull = 10;
			S.LengthM = 4.2f; S.BeamM = 1.5f; S.DraftM = 0.3f; S.FreeboardM = 0.55f;
			S.HullColor = FLinearColor(0.34f, 0.22f, 0.12f); S.StripeColor = FLinearColor(0.80f, 0.78f, 0.70f);
		}
		{
			FOceanShipSpec& S = Add(EOceanShipType::Longboat, TEXT("Longboat"),
				TEXT("A big open boat with six oars a side and a lugsail on a mast she can strike: a ship's boat for landing parties, or a fishing boat."));
			S.TopSpeedKnots = 6.f; S.TurnDegPerSec = 18.f; S.ClosestToWindDeg = 70.f;
			S.Cannons = 0; S.Crew = 14; S.CargoTons = 4; S.Hull = 25;
			S.LengthM = 8.f; S.BeamM = 2.2f; S.DraftM = 0.55f; S.FreeboardM = 0.75f;
			S.HullColor = FLinearColor(0.28f, 0.17f, 0.09f); S.StripeColor = FLinearColor(0.55f, 0.13f, 0.09f);
		}
		return Out;
	}

	void DeckBoats(EOceanShipType Type, TArray<EOceanShipType>& Out)
	{
		Out.Reset();
		switch (Type)
		{
		case EOceanShipType::Schooner: Out = { EOceanShipType::Rowboat }; break;
		case EOceanShipType::Brigantine: Out = { EOceanShipType::Longboat }; break;
		case EOceanShipType::Frigate: Out = { EOceanShipType::Longboat, EOceanShipType::Rowboat }; break;
		case EOceanShipType::Galleon: Out = { EOceanShipType::Longboat, EOceanShipType::Longboat }; break;
		default: break;
		}
	}

	const TArray<FOceanShipSpec>& All()
	{
		static const TArray<FOceanShipSpec> Specs = MakeSpecs();
		return Specs;
	}

	const FOceanShipSpec& Spec(EOceanShipType Type)
	{
		const TArray<FOceanShipSpec>& Specs = All();
		return Specs[FMath::Clamp(int32(Type), 0, Specs.Num() - 1)];
	}
}

// ----------------------------------------------------------------------------------------------------
// The model: static meshes made by the asset step -Ships (OceanShipModels.h), loaded by path
// ----------------------------------------------------------------------------------------------------

namespace
{
	UStaticMesh* ShipMesh(const FString& Name)
	{
		return LoadObject<UStaticMesh>(nullptr, *OceanShipModels::MeshPath(Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
	}

	/** One material for every ship (the buildings' own, with its "Night" for the windows and lanterns). */
	TWeakObjectPtr<UMaterialInstanceDynamic> GShipMID;
	float GShipNight = 0.f;
	UMaterialInterface* ShipMaterial()
	{
		if (UMaterialInstanceDynamic* M = GShipMID.Get())
		{
			return M;
		}
		static const TCHAR* Path = TEXT("/Game/OceanWorld/Materials/M_OW_Buildings.M_OW_Buildings");
		UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Base)
		{
			return nullptr;
		}
		UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Base, GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterialInstanceDynamic::StaticClass(), TEXT("MID_OW_Ships")));
		M->SetScalarParameterValue(TEXT("Night"), GShipNight);
		GShipMID = M;
		return M;
	}
}

void AOceanShip::SetNight(float Night)
{
	if (FMath::Abs(Night - GShipNight) < 0.01f)
	{
		return;
	}
	GShipNight = Night;
	if (UMaterialInstanceDynamic* M = GShipMID.Get())
	{
		M->SetScalarParameterValue(TEXT("Night"), Night);
	}
}

AOceanShip::AOceanShip()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	Hull = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Hull"));
	RootComponent = Hull;
	Hull->SetMobility(EComponentMobility::Movable);
	// The decks, rails and sides to walk on and swim against (the mesh's own simple collision).
	Hull->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	Hull->SetCanEverAffectNavigation(false);
	Hull->bCastDynamicShadow = true;
}

void AOceanShip::SetShipType(EOceanShipType InType, bool bInFurled)
{
	Type = InType;
	bFurled = bInFurled;
	Orders.Sail = bFurled ? 0 : 2;
	BuildModel();
}

void AOceanShip::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	BuildModel();
}

void AOceanShip::BuildModel()
{
	using namespace OceanShipModels;
	for (UStaticMeshComponent* C : Rigs)
	{
		if (C)
		{
			C->DestroyComponent();
		}
	}
	Rigs.Reset();
	RigAngle.Reset();
	for (TObjectPtr<UStaticMeshComponent>* C : { &Headsails, &Flag, &Wheel })
	{
		if (*C)
		{
			(*C)->DestroyComponent();
			*C = nullptr;
		}
	}
	UMaterialInterface* Mat = ShipMaterial();
	UStaticMesh* HullMesh = ShipMesh(HullName(Type));
	bHasModel = HullMesh != nullptr;
	if (!bHasModel)
	{
		static bool bWarned = false;
		UE_CLOG(!bWarned, LogTemp, Warning, TEXT("OceanShip: no ship meshes in %s (run the asset step -Ships)"), MeshDir);
		bWarned = true;
	}
	Hull->SetStaticMesh(HullMesh);
	if (Mat)
	{
		Hull->SetMaterial(0, Mat);
	}
	const FLayout& Lay = Layout(Type);
	auto Part = [&](const FVector& At, bool bShadow)
	{
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
		C->SetMobility(EComponentMobility::Movable);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCanEverAffectNavigation(false);
		C->bCastDynamicShadow = bShadow;
		C->SetupAttachment(Hull);
		C->SetRelativeLocation(At);
		if (Mat)
		{
			C->SetMaterial(0, Mat);
		}
		if (GetWorld())
		{
			C->RegisterComponent();
		}
		return C;
	};
	for (int32 r = 0; r < Lay.NumRigs; ++r)
	{
		Rigs.Add(Part(Lay.RigFoot.IsValidIndex(r) ? Lay.RigFoot[r] : FVector::ZeroVector, true));
		RigAngle.Add(0.0);
	}
	if (Lay.bHeadsails)
	{
		Headsails = Part(FVector::ZeroVector, true);
	}
	if (Lay.FlagScale > 0.0)
	{
		// The black flag at the masthead under sail; at anchor or tied up, a merchant's red ensign at the stern.
		Flag = Part(bFurled ? Lay.EnsignStaff : Lay.Masthead, false);
		Flag->SetStaticMesh(ShipMesh(FlagName(!bFurled)));
		Flag->SetRelativeScale3D(FVector(Lay.FlagScale));
	}
	Wheel = Part(Lay.Wheel, false);
	Wheel->SetStaticMesh(ShipMesh(Lay.bTiller ? TillerName() : WheelName()));
	Wheel->SetRelativeScale3D(FVector(Lay.WheelScale));
	SailMeshes.Reset();
	if (bHasModel)
	{
		for (int32 s = 0; s < int32(ESailSet::Count); ++s)
		{
			for (int32 r = 0; r < Lay.NumRigs; ++r)
			{
				SailMeshes.Add(ShipMesh(RigName(Type, r, ESailSet(s))));
			}
			if (Lay.bHeadsails)
			{
				SailMeshes.Add(ShipMesh(HeadsailsName(Type, ESailSet(s))));
			}
		}
	}
	SailNow = 255;
	ShowSails(Orders.Sail);
}

void AOceanShip::ShowSails(uint8 Sail)
{
	using namespace OceanShipModels;
	Sail = FMath::Min<uint8>(Sail, 2);
	if (Sail == SailNow)
	{
		return;
	}
	SailNow = Sail;
	const ESailSet Set = ESailSet(Sail);
	// (From the meshes held for her; by path only if they were never found.)
	const int32 Per = Rigs.Num() + (Headsails ? 1 : 0);
	auto Held = [&](int32 Index, const FString& Name) -> UStaticMesh*
	{
		const int32 i = int32(Sail) * Per + Index;
		return SailMeshes.IsValidIndex(i) && SailMeshes[i] ? SailMeshes[i].Get() : ShipMesh(Name);
	};
	for (int32 r = 0; r < Rigs.Num(); ++r)
	{
		if (Rigs[r])
		{
			Rigs[r]->SetStaticMesh(Held(r, RigName(Type, r, Set)));
		}
	}
	if (Headsails)
	{
		Headsails->SetStaticMesh(Held(Rigs.Num(), HeadsailsName(Type, Set)));
	}
}

FVector AOceanShip::GetHelmSpot() const
{
	return OceanShipModels::Layout(Type).Helm;
}

void AOceanShip::GetBoardingSpots(TArray<FVector>& Out) const
{
	// Between the masts (clear of them and the hatches on the centreline), the middle of the ship first, a man's height
	// over the deck: dropped there, a sailor lands on the planks.
	const OceanShipModels::FHull H(Type);
	const FTransform& Xf = GetActorTransform();
	if (H.bBoat)
	{
		// Just over her thwarts amidships: dropped there, a sailor lands among them.
		for (const double T : { 0.42, 0.55, 0.3 })
		{
			Out.Add(Xf.TransformPosition(FVector(H.X(T), 0.0, H.Top(T) + 110.0)));
		}
		return;
	}
	TArray<float> Masts = GetSpec().MastAt;
	Masts.Sort();
	TArray<double> Ts;
	for (int32 i = 0; i + 1 < Masts.Num(); ++i)
	{
		Ts.Add(0.5 * (Masts[i] + Masts[i + 1]));
	}
	Ts.Add(Masts.Num() > 0 ? FMath::Max(double(Masts[0]) - 0.07, 0.2) : 0.5);
	Ts.Add(Masts.Num() > 0 ? FMath::Min(double(Masts.Last()) + 0.07, 0.8) : 0.4);
	Ts.Sort([](double A, double Bt) { return FMath::Abs(A - 0.5) < FMath::Abs(Bt - 0.5); });
	for (const double T : Ts)
	{
		const double Z = H.DeckZ(T) + 150.0;
		for (const double Side : { 0.3, -0.3, 0.0 })
		{
			Out.Add(Xf.TransformPosition(FVector(H.X(T), Side * H.HalfAtZ(T, H.DeckZ(T)), Z)));
		}
	}
}
