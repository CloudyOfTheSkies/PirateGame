#include "OceanSandKickComponent.h"

#include "OceanWeather.h"
#include "ProcWorldGenerator.h"
#include "ProceduralOceanWorld.h"
#include "ProceduralMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace OceanSandKickImpl
{
	/** A kick's grains are all down and settled by then (s): its section is hidden. */
	constexpr float KickLife = 3.5f;
	/** The ball of a foot is down below this height over the ground (cm) and up above the other (a little hysteresis). */
	constexpr double DownCm = 5.0, UpCm = 10.0;
	/** The grains' mesh is moved to the player when he gets this far from it (cm). */
	constexpr double RebaseCm = 2500.0;

	const FName KickPos(TEXT("KickPos")), KickVel(TEXT("KickVel")), KickNormal(TEXT("KickNormal")), KickLook(TEXT("KickLook")), SandColor(TEXT("SandColor"));

	// The sands' colours (linear): a golden beach, orange desert dunes, a desert island's white coral sand.
	const FLinearColor Beach(0.67f, 0.51f, 0.26f), Desert(0.61f, 0.32f, 0.12f), Coral(0.82f, 0.74f, 0.6f);
}

UOceanSandKickComponent::UOceanSandKickComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork; // (after the animation: it reads where his feet are)
}

void UOceanSandKickComponent::Watch(USkeletalMeshComponent* InMesh)
{
	Mesh = InMesh;
	Feet[0].Ball = TEXT("ball_l");
	Feet[1].Ball = TEXT("ball_r");
	if (InMesh)
	{
		AddTickPrerequisiteComponent(InMesh);
	}
}

void UOceanSandKickComponent::SampleGround(const AProceduralOceanWorld* OceanWorld, const FVector& At)
{
	using namespace OceanSandKickImpl;
	const FProcWorldGenerator* Gen = OceanWorld->GetGenerator();
	const UOceanWeather* W = OceanWorld->GetWeather();
	if (!Gen)
	{
		SandHere = 0.f;
		return;
	}
	LastSampleAt = At;
	SampleWait = 0.2f;
	const FProcWorldSample S = Gen->Sample(At.X, At.Y);
	const FVector Normal = Gen->GetNormal(At.X, At.Y, 100.0);
	const FProcGroundCover Cover = Gen->GetGroundCover(S, Normal);
	GroundZ = S.HeightCm;
	SandHere = FMath::Clamp(Cover.Sand * (1.f - Cover.Snow), 0.f, 1.f);
	SandColour = FMath::Lerp(Beach, Desert, FMath::Clamp(S.Weight(EProcBiome::Desert) * 1.3f, 0.f, 1.f));
	SandColour = FMath::Lerp(SandColour, Coral, 0.6f * S.Weight(EProcBiome::DesertIsland) * (1.f - S.IslandCore));
	// Wet: where the waves wash up (just above the water), and after rain.
	WaterZ = W ? W->GetSurfaceAt(At.X, At.Y) : -1e9;
	const float Wash = W ? FMath::Clamp(float(1.0 - (GroundZ - (W->GetTideZ() + 30.0)) / 60.0), 0.f, 1.f) : 0.f;
	WetHere = FMath::Clamp(FMath::Max(Wash, W ? W->GetWetness() : 0.f), 0.f, 1.f);
}

void UOceanSandKickComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	using namespace OceanSandKickImpl;
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	USkeletalMeshComponent* M = Mesh.Get();
	ACharacter* Char = Cast<ACharacter>(GetOwner());
	UCharacterMovementComponent* Move = Char ? Char->GetCharacterMovement() : nullptr;
	if (!M || !Move || DeltaTime <= 0.f || bMeshFailed)
	{
		return;
	}
	Clock += FMath::Min(DeltaTime, 0.25f);
	AProceduralOceanWorld* OceanWorld = OceanWorldRef.Get();
	if (!OceanWorld)
	{
		for (TActorIterator<AProceduralOceanWorld> It(GetWorld()); It; ++It)
		{
			OceanWorld = *It;
			OceanWorldRef = OceanWorld;
			break;
		}
		if (!OceanWorld)
		{
			return;
		}
	}
	const FVector Loc = Char->GetActorLocation();
	SampleWait -= DeltaTime;
	if (SampleWait <= 0.f || FVector::DistSquared2D(Loc, LastSampleAt) > 80.0 * 80.0)
	{
		SampleGround(OceanWorld, Loc);
	}
	const FVector Velocity = Char->GetVelocity();
	const FVector Flat(Velocity.X, Velocity.Y, 0.0);
	const double Speed = Flat.Size();

	// On sand: walking on the ground itself (not a pier, a deck or a floor), out of the water.
	const FHitResult& Floor = Move->CurrentFloor.HitResult;
	const bool bOnGround = Move->IsMovingOnGround() && Move->CurrentFloor.IsWalkableFloor() && Floor.GetActor() == OceanWorld
		&& FMath::Abs(Floor.ImpactPoint.Z - GroundZ) < 60.0;
	const bool bOnSand = bOnGround && SandHere > 0.3f && GroundZ > WaterZ + 3.0;
	const FVector GroundAt = bOnGround ? FVector(Floor.ImpactPoint) : FVector(Loc.X, Loc.Y, GroundZ);
	const FVector Normal = bOnGround ? FVector(Floor.ImpactNormal).GetSafeNormal() : FVector::UpVector;
	// Wet sand: fewer grains, slower.
	const float Dry = 1.f - 0.6f * WetHere;

	// --- A landing from a jump or a fall: a ring of sand round both feet ---
	if (bWasFalling && Move->IsMovingOnGround() && bOnSand && FallSpeed > 250.f)
	{
		const float Hard = FMath::Clamp(FallSpeed / 900.f, 0.25f, 1.f);
		for (const FFoot& F : Feet)
		{
			const FVector P = M->GetBoneLocation(F.Ball);
			const FVector OnGround = P - Normal * FVector::DotProduct(P - GroundAt, Normal);
			Kick(OnGround, Normal * FMath::Min(FallSpeed * 0.3f, 330.f) * Dry + Flat * 0.3, Normal, Hard * SandHere * Dry, 1.f);
		}
	}
	bWasFalling = Move->IsFalling();
	FallSpeed = bWasFalling ? float(FMath::Max(-Velocity.Z, 0.0)) : 0.f;

	// --- The feet: pushing off flicks sand back, coming down splashes a little out ---
	for (FFoot& F : Feet)
	{
		const FVector P = M->GetBoneLocation(F.Ball);
		const double H = FVector::DotProduct(P - GroundAt, Normal);
		const FVector OnGround = P - Normal * H;
		if (F.bDown && H > UpCm)
		{
			F.bDown = false;
			if (bOnSand && Speed > 60.0)
			{
				// (Running throws more, further: a walk only a little.)
				const float Pace = FMath::Clamp(float(Speed) / 600.f, 0.f, 1.f);
				const FVector Throw = (-Flat * 0.55 + Normal * (Speed * 0.3 + 70.0)) * Dry;
				Kick(OnGround, Throw, Normal, SandHere * Dry * FMath::Lerp(0.2f, 1.f, Pace), 0.45f);
			}
		}
		else if (!F.bDown && H < DownCm)
		{
			F.bDown = true;
			if (bOnSand && Speed > 60.0)
			{
				const float Pace = FMath::Clamp(float(Speed) / 600.f, 0.f, 1.f);
				Kick(OnGround, (Flat * 0.25 + Normal * (Speed * 0.1 + 40.0)) * Dry, Normal, SandHere * Dry * FMath::Lerp(0.1f, 0.4f, Pace), 1.f);
			}
		}
	}

	// --- The grains ---
	if (!Grains)
	{
		return;
	}
	if (FVector::DistSquared(Loc, Anchor) > RebaseCm * RebaseCm)
	{
		// (The kicks are sent from the mesh's own place, so their numbers stay small: move it to him, and send them again.)
		Anchor = Loc;
		Grains->SetWorldLocation(Anchor);
		for (int32 s = 0; s < NumKicks; ++s)
		{
			SendKick(s);
		}
	}
	for (int32 s = 0; s < NumKicks; ++s)
	{
		const bool bLive = Clock - Slots[s].Born < KickLife;
		if (Grains->IsMeshSectionVisible(s) != bLive)
		{
			Grains->SetMeshSectionVisible(s, bLive);
		}
		if (bLive && MIDs.IsValidIndex(s) && MIDs[s])
		{
			MIDs[s]->SetVectorParameterValue(KickLook, FLinearColor(GrainSizeCm, 0.05f + 0.3f * Slots[s].Wet, Slots[s].Wet, float(Clock)));
		}
	}
}

void UOceanSandKickComponent::Kick(const FVector& At, const FVector& Velocity, const FVector& Normal, float Share, float Spread)
{
	if (Share < 0.02f)
	{
		return;
	}
	if (!Grains)
	{
		CreateMesh();
		if (!Grains)
		{
			return;
		}
	}
	const int32 S = NextSlot;
	NextSlot = (NextSlot + 1) % NumKicks;
	FKick& K = Slots[S];
	K.At = At;
	K.Velocity = Velocity;
	K.Normal = Normal;
	K.Born = float(Clock);
	K.Share = FMath::Clamp(Share, 0.f, 1.f);
	K.Spread = Spread;
	K.Wet = WetHere;
	++Kicks;
	GrainsThrown += FMath::RoundToInt32(K.Share * GrainsPerKick);
	SendKick(S);
}

void UOceanSandKickComponent::SendKick(int32 Slot)
{
	using namespace OceanSandKickImpl;
	if (!MIDs.IsValidIndex(Slot) || !MIDs[Slot])
	{
		return;
	}
	const FKick& K = Slots[Slot];
	UMaterialInstanceDynamic* MID = MIDs[Slot];
	const FVector P = K.At - Anchor;
	MID->SetVectorParameterValue(KickPos, FLinearColor(float(P.X), float(P.Y), float(P.Z), K.Born));
	MID->SetVectorParameterValue(KickVel, FLinearColor(float(K.Velocity.X), float(K.Velocity.Y), float(K.Velocity.Z), K.Share));
	MID->SetVectorParameterValue(KickNormal, FLinearColor(float(K.Normal.X), float(K.Normal.Y), float(K.Normal.Z), K.Spread));
	MID->SetVectorParameterValue(KickLook, FLinearColor(GrainSizeCm, 0.05f + 0.3f * K.Wet, K.Wet, float(Clock)));
	MID->SetVectorParameterValue(SandColor, SandColour);
}

void UOceanSandKickComponent::CreateMesh()
{
	UMaterialInterface* Mat = GrainMaterial.LoadSynchronous();
	AActor* Owner = GetOwner();
	if (!Mat || !Owner)
	{
		bMeshFailed = true;
		UE_LOG(LogTemp, Warning, TEXT("Sand: no %s (run the OceanWorld commandlet with -RainWet); no sand kicked up"), *GrainMaterial.ToSoftObjectPath().ToString());
		return;
	}
	// Every grain is a quad squashed to a point at its own spot in an 80 cm box (the spot is one of its random numbers);
	// UV1 has two more: x anything, y spread evenly over 0..1, which grains a weaker kick throws.
	Grains = NewObject<UProceduralMeshComponent>(Owner, TEXT("SandGrains"));
	Grains->SetUsingAbsoluteLocation(true);
	Grains->SetUsingAbsoluteRotation(true);
	Grains->SetUsingAbsoluteScale(true);
	Grains->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Grains->SetCastShadow(false);
	Grains->SetCanEverAffectNavigation(false);
	Grains->bAffectDistanceFieldLighting = false;
	Grains->bAffectDynamicIndirectLighting = false;
	Grains->bVisibleInRayTracing = false;
	Grains->bVisibleInReflectionCaptures = false;
	Grains->bVisibleInRealTimeSkyCaptures = false;
	Grains->SetupAttachment(Owner->GetRootComponent());
	Grains->RegisterComponent();
	Anchor = Owner->GetActorLocation();
	Grains->SetWorldLocation(Anchor);
	FRandomStream R(7193);
	const int32 N = FMath::Max(GrainsPerKick, 16);
	for (int32 s = 0; s < NumKicks; ++s)
	{
		TArray<FVector> Verts;
		TArray<int32> Tris;
		TArray<FVector> Normals;
		TArray<FVector2D> UV0, UV1;
		Verts.Reserve(N * 4);
		Tris.Reserve(N * 6);
		Normals.Init(FVector::UpVector, N * 4);
		UV0.Reserve(N * 4);
		UV1.Reserve(N * 4);
		for (int32 i = 0; i < N; ++i)
		{
			const FVector P(R.FRandRange(-40.f, 40.f), R.FRandRange(-40.f, 40.f), R.FRandRange(-40.f, 40.f));
			const FVector2D Rand(R.FRand(), (i + R.FRand()) / N);
			const int32 Base = Verts.Num();
			const FVector2D Corners[4] = { FVector2D(0, 0), FVector2D(1, 0), FVector2D(1, 1), FVector2D(0, 1) };
			for (int32 c = 0; c < 4; ++c)
			{
				Verts.Add(P);
				UV0.Add(Corners[c]);
				UV1.Add(Rand);
			}
			Tris.Append({ Base, Base + 1, Base + 2, Base, Base + 2, Base + 3 });
		}
		Grains->CreateMeshSection_LinearColor(s, Verts, Tris, Normals, UV0, UV1, TArray<FVector2D>(), TArray<FVector2D>(), TArray<FLinearColor>(),
			TArray<FProcMeshTangent>(), false);
		UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(Mat, this);
		Grains->SetMaterial(s, MID);
		Grains->SetMeshSectionVisible(s, false);
		MIDs.Add(MID);
	}
	// (The grains fly a metre or two from kicks up to RebaseCm from the mesh's place: far past the 80 cm box.)
	Grains->SetBoundsScale(100.f);
	UE_LOG(LogTemp, Log, TEXT("Sand: %d kicks of up to %d grains ready"), NumKicks, N);
}
