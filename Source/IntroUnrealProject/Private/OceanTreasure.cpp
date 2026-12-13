#include "OceanTreasure.h"

#include "ProcWorldGenerator.h"
#include "ProceduralOceanWorld.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

// ----------------------------------------------------------------------------------------------------
// Where the treasure is
// ----------------------------------------------------------------------------------------------------

namespace OceanTreasure
{
	FIntPoint CellOf(const FVector& Location)
	{
		return FIntPoint(FMath::FloorToInt32(Location.X / CellCm), FMath::FloorToInt32(Location.Y / CellCm));
	}

	bool SiteInCell(const FProcWorldGenerator& Gen, const FIntPoint& Cell, FOceanTreasureSite& Out)
	{
		const double X0 = Cell.X * CellCm, Y0 = Cell.Y * CellCm;
		// Near the equator only (the square's middle, then each spot tried).
		if (FMath::Abs(Gen.GetLatitudeDeg(X0 + CellCm * 0.5)) > BandDeg + 1.0)
		{
			return false;
		}
		FVector2D Min, Max;
		if (Gen.GetWorldBoundsCm(Min, Max) && (X0 < Min.X || Y0 < Min.Y || X0 + CellCm > Max.X || Y0 + CellCm > Max.Y))
		{
			return false;
		}
		FProcRandom Rng(FProcNoise::Hash(uint32(Gen.GetSettings().Seed), uint32(Cell.X), uint32(Cell.Y), 0x7EA5u));
		if (Rng.Unit() > 0.8f)
		{
			return false; // (not every island has one)
		}
		const float Yaw = Rng.Range(0.f, 360.f);
		const int32 Gold = 40 + 10 * Rng.RangeInt(0, 46);
		for (int32 Try = 0; Try < 32; ++Try)
		{
			// Every random number up front, so a rejected spot does not shift the rest.
			const double X = X0 + (0.05 + 0.9 * Rng.Unit()) * CellCm;
			const double Y = Y0 + (0.05 + 0.9 * Rng.Unit()) * CellCm;
			if (FMath::Abs(Gen.GetLatitudeDeg(X)) > BandDeg)
			{
				continue;
			}
			// Dry sand above the waves and below the hills: a beach, or a desert island.
			const double H = Gen.GetHeight(X, Y);
			if (H < 90.0 || H > 2500.0)
			{
				continue;
			}
			const FProcWorldSample S = Gen.Sample(X, Y);
			const bool bSandy = S.Sand > 0.45f || S.Weight(EProcBiome::DesertIsland) > 0.3f || S.Weight(EProcBiome::Beach) > 0.3f;
			if (!bSandy || S.Quicksand > 0.f)
			{
				continue;
			}
			if (Gen.GetNormal(X, Y, 150.0).Z < 0.95)
			{
				continue;
			}
			Out.Cell = Cell;
			Out.Location = FVector(X, Y, H);
			Out.Yaw = Yaw;
			Out.Gold = Gold;
			return true;
		}
		return false;
	}

	void SitesNear(const FProcWorldGenerator& Gen, const FVector2D& Center, double RadiusCm, TArray<FOceanTreasureSite>& Out)
	{
		const int32 X0 = FMath::FloorToInt32((Center.X - RadiusCm) / CellCm), X1 = FMath::FloorToInt32((Center.X + RadiusCm) / CellCm);
		const int32 Y0 = FMath::FloorToInt32((Center.Y - RadiusCm) / CellCm), Y1 = FMath::FloorToInt32((Center.Y + RadiusCm) / CellCm);
		for (int32 Cy = Y0; Cy <= Y1; ++Cy)
		{
			for (int32 Cx = X0; Cx <= X1; ++Cx)
			{
				FOceanTreasureSite S;
				if (SiteInCell(Gen, FIntPoint(Cx, Cy), S) && FVector2D::Distance(FVector2D(S.Location), Center) <= RadiusCm)
				{
					Out.Add(S);
				}
			}
		}
	}

	bool FindNearest(const FProcWorldGenerator& Gen, const FVector& From, FOceanTreasureSite& Out, int32 MaxRings)
	{
		// Outside the band: start looking where it begins, straight towards the equator.
		FVector Start = From;
		const double Lat = Gen.GetLatitudeDeg(From.X);
		if (FMath::Abs(Lat) > BandDeg)
		{
			Start.X = Gen.GetXAtLatitudeCm(Lat > 0.0 ? BandDeg - 0.5 : -BandDeg + 0.5);
		}
		const FIntPoint C = CellOf(Start);
		bool bAny = false;
		double Best = 1e300;
		for (int32 R = 0; R <= MaxRings; ++R)
		{
			for (int32 Dy = -R; Dy <= R; ++Dy)
			{
				for (int32 Dx = -R; Dx <= R; ++Dx)
				{
					if (FMath::Max(FMath::Abs(Dx), FMath::Abs(Dy)) != R)
					{
						continue; // (only the ring's own squares)
					}
					FOceanTreasureSite S;
					if (SiteInCell(Gen, C + FIntPoint(Dx, Dy), S))
					{
						const double D = FVector::Dist2D(S.Location, From);
						if (D < Best)
						{
							Best = D;
							Out = S;
							bAny = true;
						}
					}
				}
			}
			// A ring further out cannot hold a nearer one than the best so far (give or take a square).
			if (bAny && (R - 1) * CellCm > FVector::Dist2D(Out.Location, Start))
			{
				break;
			}
		}
		return bAny;
	}
}

// ----------------------------------------------------------------------------------------------------
// The hunt
// ----------------------------------------------------------------------------------------------------

UOceanTreasureHunt::UOceanTreasureHunt()
{
	PrimaryComponentTick.bCanEverTick = false;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Material(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	CubeMesh = Cube.Object;
	CylinderMesh = Cylinder.Object;
	ShapeMaterial = Material.Object;
}

void UOceanTreasureHunt::SetProgress(const TArray<FVector>& InFound, int32 InGold)
{
	Found = InFound;
	Gold = FMath::Max(InGold, 0);
	FoundCells.Reset();
	for (const FVector& F : Found)
	{
		FoundCells.Add(OceanTreasure::CellOf(F));
	}
	// The marks are made again as they are (dug or not).
	ClearMarks();
	LastScan = FVector(1e30);
}

bool UOceanTreasureHunt::IsFound(const FIntPoint& Cell) const
{
	return FoundCells.Contains(Cell);
}

UMaterialInstanceDynamic* UOceanTreasureHunt::Paint(const FLinearColor& Color)
{
	const uint32 Key = Color.ToFColor(false).DWColor();
	if (UMaterialInstanceDynamic** Found_ = PaintByColor.Find(Key))
	{
		return *Found_;
	}
	UMaterialInstanceDynamic* M = ShapeMaterial ? UMaterialInstanceDynamic::Create(ShapeMaterial, this) : nullptr;
	if (M)
	{
		M->SetVectorParameterValue(TEXT("Color"), Color);
		Paints.Add(M);
	}
	PaintByColor.Add(Key, M);
	return M;
}

UStaticMeshComponent* UOceanTreasureHunt::AddPart(UStaticMesh* Mesh, UMaterialInstanceDynamic* PaintMat, const FTransform& T)
{
	AActor* Owner = GetOwner();
	if (!Owner || !Mesh)
	{
		return nullptr;
	}
	UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(Owner, NAME_None, RF_Transient);
	C->SetStaticMesh(Mesh);
	C->SetMobility(EComponentMobility::Movable);
	C->SetUsingAbsoluteLocation(true);
	C->SetUsingAbsoluteRotation(true);
	C->SetUsingAbsoluteScale(true);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetCanEverAffectNavigation(false);
	C->bAffectDistanceFieldLighting = false;
	if (PaintMat)
	{
		C->SetMaterial(0, PaintMat);
	}
	C->SetupAttachment(Owner->GetRootComponent());
	C->SetWorldTransform(T);
	C->RegisterComponent();
	PartComponents.Add(C);
	return C;
}

void UOceanTreasureHunt::BuildMark(FMark& Mark)
{
	FreeMark(Mark);
	const FOceanTreasureSite& S = Mark.Site;
	const FQuat Turn(FVector::UpVector, FMath::DegreesToRadians(S.Yaw));
	auto At = [&](const FVector& Local) { return S.Location + Turn.RotateVector(Local); };
	// (The engine's cube is 1 m on a side and the cylinder 1 m across and 1 m tall, both round their middles.)
	if (!Mark.bDug)
	{
		// X marks the spot: two planks of driftwood painted red, crossed on the sand, and a few shells round them.
		UMaterialInstanceDynamic* Red = Paint(FLinearColor(0.42f, 0.05f, 0.03f));
		for (int32 k = 0; k < 2; ++k)
		{
			const FQuat Q = Turn * FQuat(FVector::UpVector, FMath::DegreesToRadians(k == 0 ? 45.f : -45.f));
			Mark.Parts.Add(AddPart(CubeMesh, Red, FTransform(Q, S.Location + FVector(0, 0, 3.0 + k * 1.5), FVector(1.7, 0.2, 0.05))));
		}
		UMaterialInstanceDynamic* Shell = Paint(FLinearColor(0.85f, 0.78f, 0.68f));
		for (int32 k = 0; k < 4; ++k)
		{
			const float A = (k * 90.f + 20.f) * PI / 180.f;
			Mark.Parts.Add(AddPart(CylinderMesh, Shell, FTransform(Turn, At(FVector(FMath::Cos(A) * 110.0, FMath::Sin(A) * 110.0, 1.5)), FVector(0.1, 0.08, 0.03))));
		}
	}
	else
	{
		// Dug up: the chest, open and half in its hole, with what the player left of the gold shining in it.
		UMaterialInstanceDynamic* Wood = Paint(FLinearColor(0.20f, 0.09f, 0.035f));
		UMaterialInstanceDynamic* Brass = Paint(FLinearColor(0.62f, 0.42f, 0.10f));
		UMaterialInstanceDynamic* GoldPaint = Paint(FLinearColor(1.0f, 0.70f, 0.18f));
		const double Sunk = -18.0;
		Mark.Parts.Add(AddPart(CubeMesh, Wood, FTransform(Turn, At(FVector(0, 0, Sunk + 22.5)), FVector(0.9, 0.6, 0.45))));
		for (int32 k = 0; k < 2; ++k)
		{
			Mark.Parts.Add(AddPart(CubeMesh, Brass, FTransform(Turn, At(FVector(k == 0 ? -30.0 : 30.0, 0, Sunk + 22.5)), FVector(0.07, 0.62, 0.47))));
		}
		// The lid, swung back on its hinge along the top of the back.
		const FQuat Open = FQuat(FVector::ForwardVector, FMath::DegreesToRadians(-110.f));
		const FVector Hinge(0.0, 30.0, Sunk + 45.0);
		Mark.Parts.Add(AddPart(CubeMesh, Wood, FTransform(Turn * Open, At(Hinge + Open.RotateVector(FVector(0.0, -30.0, 5.0))), FVector(0.9, 0.6, 0.1))));
		Mark.Parts.Add(AddPart(CylinderMesh, GoldPaint, FTransform(Turn, At(FVector(0, 0, Sunk + 43.0)), FVector(0.8, 0.5, 0.05))));
		FProcRandom R(FProcNoise::Hash(uint32(S.Cell.X), uint32(S.Cell.Y), 0xC01Eu));
		for (int32 k = 0; k < 9; ++k)
		{
			const FVector P(R.Range(-90.f, 90.f), R.Range(-90.f, 90.f), 1.0);
			if (FMath::Abs(P.X) < 50.0 && FMath::Abs(P.Y) < 40.0)
			{
				continue; // (not under the chest)
			}
			Mark.Parts.Add(AddPart(CylinderMesh, GoldPaint, FTransform(Turn, At(P), FVector(0.07, 0.07, 0.012))));
		}
	}
	Mark.Parts.Remove(nullptr);
}

void UOceanTreasureHunt::FreeMark(FMark& Mark)
{
	for (UStaticMeshComponent* C : Mark.Parts)
	{
		if (IsValid(C))
		{
			PartComponents.Remove(C);
			C->DestroyComponent();
		}
	}
	Mark.Parts.Reset();
}

void UOceanTreasureHunt::ClearMarks()
{
	for (TPair<FIntPoint, FMark>& M : Marks)
	{
		FreeMark(M.Value);
	}
	Marks.Reset();
	DiggingCell = FIntPoint(MAX_int32, MAX_int32);
	DigProgress = 0.f;
}

void UOceanTreasureHunt::UpdateHunt(const FProcWorldGenerator& Gen, const FVector& Feet, bool bOnFoot, bool bDigHeld, bool bDigPressed, float DeltaSeconds)
{
	AProceduralOceanWorld* OceanWorld = Cast<AProceduralOceanWorld>(GetOwner());
	const double Now = FPlatformTime::Seconds();
	const double Lat = Gen.GetLatitudeDeg(Feet.X);
	const bool bInBand = FMath::Abs(Lat) <= OceanTreasure::BandDeg + 2.0;

	// The marks within a kilometre and a half (looked for again every few hundred metres, or every few seconds).
	if (FVector::Dist2D(Feet, LastScan) > 30000.0 || Now - LastScanTime > 4.0)
	{
		LastScan = Feet;
		LastScanTime = Now;
		TArray<FOceanTreasureSite> Near;
		if (bInBand)
		{
			OceanTreasure::SitesNear(Gen, FVector2D(Feet), 150000.0, Near);
		}
		TSet<FIntPoint> Keep;
		for (const FOceanTreasureSite& S : Near)
		{
			Keep.Add(S.Cell);
			FMark& M = Marks.FindOrAdd(S.Cell);
			const bool bDug = IsFound(S.Cell);
			if (M.Parts.Num() == 0 || M.bDug != bDug)
			{
				M.Site = S;
				M.bDug = bDug;
				BuildMark(M);
			}
		}
		for (auto It = Marks.CreateIterator(); It; ++It)
		{
			if (!Keep.Contains(It->Key))
			{
				FreeMark(It->Value);
				It.RemoveCurrent();
			}
		}
	}

	// The undug mark nearest the player's feet.
	FMark* Nearest = nullptr;
	double NearestD = 1e30;
	for (TPair<FIntPoint, FMark>& M : Marks)
	{
		const double D = FVector::Dist2D(M.Value.Site.Location, Feet);
		if (!M.Value.bDug && D < NearestD)
		{
			NearestD = D;
			Nearest = &M.Value;
		}
	}
	const bool bInReach = Nearest && NearestD <= OceanTreasure::DigReachCm && FMath::Abs(Feet.Z - Nearest->Site.Location.Z) < 300.0;
	constexpr int32 MsgKey = 0x7EA5;
	if (!bInReach || !bDigHeld || !bOnFoot)
	{
		DigProgress = 0.f;
		DiggingCell = FIntPoint(MAX_int32, MAX_int32);
	}
	if (bInReach && bOnFoot && bDigHeld)
	{
		if (DiggingCell != Nearest->Site.Cell)
		{
			DiggingCell = Nearest->Site.Cell;
			DigProgress = 0.f;
		}
		DigProgress += DeltaSeconds / OceanTreasure::DigSeconds;
		if (DigProgress < 1.f)
		{
			if (OceanWorld)
			{
				OceanWorld->ShowMessage(FString::Printf(TEXT("Digging... %d%%"), FMath::Clamp(FMath::FloorToInt32(DigProgress * 100.f), 0, 99)), EOceanMessage::Info, 0.3f, MsgKey);
			}
			return;
		}
		// Up it comes.
		const FOceanTreasureSite Site = Nearest->Site;
		Found.Add(Site.Location);
		FoundCells.Add(Site.Cell);
		Gold += Site.Gold;
		Nearest->bDug = true;
		BuildMark(*Nearest);
		DigProgress = 0.f;
		DiggingCell = FIntPoint(MAX_int32, MAX_int32);
		if (OceanWorld)
		{
			OceanWorld->ShowMessage(FString::Printf(TEXT("Buried treasure! A chest of %d gold doubloons.\nYou have %d doubloons now (%d %s found)."), Site.Gold, Gold, Found.Num(),
				Found.Num() == 1 ? TEXT("chest") : TEXT("chests")), EOceanMessage::Good, 6.f, MsgKey);
			OceanWorld->SaveProgress();
		}
		return;
	}
	if (!OceanWorld)
	{
		return;
	}
	if (bDigPressed && !bInReach)
	{
		// Digging where there is nothing: say where the treasure is.
		if (!bOnFoot)
		{
			OceanWorld->ShowMessage(TEXT("Stand on dry land to dig."), EOceanMessage::Warning, 3.f, MsgKey);
		}
		else if (bInBand)
		{
			OceanWorld->ShowMessage(TEXT("Nothing buried here. Look for an X of red driftwood on the sand."), EOceanMessage::Warning, 4.f, MsgKey);
		}
		else
		{
			OceanWorld->ShowMessage(FString::Printf(TEXT("Treasure lies buried on the islands near the equator,\nwithin %d degrees of it. You are at %s."),
				int32(OceanTreasure::BandDeg), *Gen.FormatLatLong(Feet.X, Feet.Y)), EOceanMessage::Info, 6.f, MsgKey);
		}
		return;
	}
	// Close to a mark: a hint, now and then.
	if (Nearest && NearestD < 900.0 && Now - LastHintTime > 6.0)
	{
		LastHintTime = Now;
		OceanWorld->ShowMessage(TEXT("X marks the spot! Stand on it and hold E to dig."), EOceanMessage::Good, 4.f, MsgKey);
	}
}
