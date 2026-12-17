//#include "BlobEnemy.h"
//
//#include "BlobSquishWave.h"
//#include "Components/SphereComponent.h"
//#include "Components/StaticMeshComponent.h"
//#include "Engine/StaticMesh.h"
//#include "Engine/World.h"
//#include "GameFramework/Pawn.h"
//#include "GameFramework/PlayerController.h"
//#include "Kismet/GameplayStatics.h"
//#include "Materials/MaterialInstanceDynamic.h"
//#include "Materials/MaterialInterface.h"
//#include "Misc/App.h"
//#include "Sound/SoundAttenuation.h"
//#include "UObject/ConstructorHelpers.h"
//
//ABlobEnemy::ABlobEnemy()
//{
//	PrimaryActorTick.bCanEverTick = true;
//
//	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
//	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ShapeMaterial(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
//
//	// Root is the overlap sphere at the blob's centre, so moving the actor always updates overlaps.
//	Hitbox = CreateDefaultSubobject<USphereComponent>(TEXT("Hitbox"));
//	RootComponent = Hitbox;
//	Hitbox->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
//	Hitbox->SetCollisionObjectType(ECC_WorldDynamic);
//	Hitbox->SetCollisionResponseToAllChannels(ECR_Ignore);
//	Hitbox->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
//	Hitbox->SetGenerateOverlapEvents(true);
//	Hitbox->ShapeColor = FColor::Magenta;
//
//	SquashPivot = CreateDefaultSubobject<USceneComponent>(TEXT("SquashPivot"));
//	SquashPivot->SetupAttachment(Hitbox);
//
//	auto MakeSphere = [&](const TCHAR* Name) {
//		UStaticMeshComponent* Mesh = CreateDefaultSubobject<UStaticMeshComponent>(Name);
//		Mesh->SetupAttachment(SquashPivot);
//		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
//		Mesh->SetGenerateOverlapEvents(false);
//		if (SphereMesh.Succeeded()) { Mesh->SetStaticMesh(SphereMesh.Object); }
//		if (ShapeMaterial.Succeeded()) { Mesh->SetMaterial(0, ShapeMaterial.Object); }
//		return Mesh;
//	};
//	Body = MakeSphere(TEXT("Body"));
//	LeftEye = MakeSphere(TEXT("LeftEye"));
//	RightEye = MakeSphere(TEXT("RightEye"));
//	LeftEye->SetCastShadow(false);
//	RightEye->SetCastShadow(false);
//
//	UpdateLayout();
//}
//
//void ABlobEnemy::UpdateLayout()
//{
//	const float R = BlobRadius;
//	Hitbox->SetSphereRadius(R * 0.92f);
//	SquashPivot->SetRelativeLocation(FVector(0.f, 0.f, -R)); // feet: squash happens onto the ground
//	Body->SetRelativeLocation(FVector(0.f, 0.f, R));
//	Body->SetRelativeScale3D(FVector(R / 50.f)); // engine sphere has radius 50
//
//	// Two slightly tall eyes, half sunk into the front of the body.
//	const float EyeRadius = R * 0.16f;
//	EyeBaseScale = FVector(EyeRadius / 50.f, EyeRadius / 50.f, EyeRadius * 1.3f / 50.f);
//	LeftEyeBase = FVector(R * 0.84f, -R * 0.33f, R * 1.28f);
//	RightEyeBase = FVector(R * 0.84f, R * 0.33f, R * 1.28f);
//	LeftEye->SetRelativeLocation(LeftEyeBase);
//	RightEye->SetRelativeLocation(RightEyeBase);
//	LeftEye->SetRelativeScale3D(EyeBaseScale);
//	RightEye->SetRelativeScale3D(EyeBaseScale);
//}
//
//FLinearColor ABlobEnemy::MakeBrightColor(FRandomStream& Stream)
//{
//	// Any hue, high saturation, full brightness.
//	return FLinearColor(Stream.FRandRange(0.f, 360.f), Stream.FRandRange(0.75f, 1.f), 1.f).HSVToLinearRGB();
//}
//
//void ABlobEnemy::ApplyColors(const FLinearColor& Color)
//{
//	CurrentColor = Color;
//	BodyMaterial = Body->CreateDynamicMaterialInstance(0);
//	if (BodyMaterial)
//	{
//		BodyMaterial->SetVectorParameterValue(TEXT("Color"), Color);
//	}
//	EyeMaterial = LeftEye->CreateDynamicMaterialInstance(0);
//	if (EyeMaterial)
//	{
//		EyeMaterial->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.01f, 0.01f, 0.015f));
//		RightEye->SetMaterial(0, EyeMaterial);
//	}
//}
//
//void ABlobEnemy::OnConstruction(const FTransform& Transform)
//{
//	Super::OnConstruction(Transform);
//	UpdateLayout();
//
//	// Editor preview: a stable bright colour per placed blob (a new one is rolled when play starts).
//	FRandomStream Preview(GetTypeHash(GetFName()));
//	ApplyColors(bRandomColor ? MakeBrightColor(Preview) : BodyColor);
//}
//
//void ABlobEnemy::BeginPlay()
//{
//	Super::BeginPlay();
//
//	Rand.GenerateNewSeed();
//	UpdateLayout();
//	ApplyColors(bRandomColor ? MakeBrightColor(Rand) : BodyColor);
//
//	// Settle onto whatever is below.
//	FVector Feet = GetActorLocation() - FVector(0.f, 0.f, BlobRadius);
//	FVector Ground;
//	const float SavedDrop = MaxDropDown;
//	MaxDropDown = 5000.f;
//	if (FindGround(Feet, Ground))
//	{
//		Feet = Ground;
//		SetActorLocation(Feet + FVector(0.f, 0.f, BlobRadius));
//	}
//	MaxDropDown = SavedDrop;
//
//	Home = Feet;
//	State = StartBehavior == EBlobStartBehavior::Chase ? EBlobState::Chase : EBlobState::Wander;
//	DesiredYaw = GetActorRotation().Yaw;
//	RestTimer = CurrentRestTime = Rand.FRandRange(0.1f, WanderRestTime + 0.4f); // desync blobs
//	BlinkTimer = Rand.FRandRange(MinBlinkInterval, MaxBlinkInterval);
//	LifeTime = Rand.FRandRange(0.f, 10.f);
//
//	SquishAttenuation = NewObject<USoundAttenuation>(this);
//	FSoundAttenuationSettings& Att = SquishAttenuation->Attenuation;
//	Att.bAttenuate = true;
//	Att.bSpatialize = true;
//	Att.AttenuationShape = EAttenuationShape::Sphere;
//	Att.AttenuationShapeExtents = FVector(300.f);
//	Att.FalloffDistance = 2500.f;
//
//	Hitbox->OnComponentBeginOverlap.AddDynamic(this, &ABlobEnemy::OnHitboxBeginOverlap);
//}
//
//APawn* ABlobEnemy::FindPlayerPawn() const
//{
//	const APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
//	return PC ? PC->GetPawn() : nullptr;
//}
//
//bool ABlobEnemy::CanSee(const APawn* Target) const
//{
//	const FVector EyePos = GetActorLocation() + FVector(0.f, 0.f, BlobRadius * 0.3f);
//	const FVector ToTarget = Target->GetActorLocation() - EyePos;
//	const float Dist = ToTarget.Size();
//	if (Dist > SightRadius)
//	{
//		return false;
//	}
//	if (Dist > NoticeRadius)
//	{
//		const float CosAngle = FVector::DotProduct(GetActorForwardVector().GetSafeNormal2D(), ToTarget.GetSafeNormal2D());
//		if (CosAngle < FMath::Cos(FMath::DegreesToRadians(SightHalfAngle)))
//		{
//			return false; // outside its field of view
//		}
//	}
//	FCollisionQueryParams Params(SCENE_QUERY_STAT(BlobSight), false, this);
//	Params.AddIgnoredActor(Target);
//	FHitResult Hit;
//	return !GetWorld()->LineTraceSingleByChannel(Hit, EyePos, Target->GetActorLocation(), ECC_Visibility, Params);
//}
//
//void ABlobEnemy::UpdateAwareness(APawn* Target)
//{
//	const bool bRelentless = StartBehavior == EBlobStartBehavior::Chase;
//	if (!Target)
//	{
//		if (State == EBlobState::Chase && !bRelentless)
//		{
//			State = EBlobState::Wander;
//			Home = GetActorLocation() - FVector(0.f, 0.f, BlobRadius);
//			bHasWanderGoal = false;
//		}
//		return;
//	}
//
//	if (State == EBlobState::Wander)
//	{
//		if (CanSee(Target))
//		{
//			State = EBlobState::Chase;
//			NoticeTime = 0.f; // eyes go wide
//			PlayAlert();
//			if (!bInAir)
//			{
//				bSurpriseHop = true; // a startled jump in place before giving chase
//				RestTimer = FMath::Min(RestTimer, 0.12f);
//				CurrentRestTime = FMath::Max(CurrentRestTime, 0.12f);
//			}
//			const FVector To = Target->GetActorLocation() - GetActorLocation();
//			DesiredYaw = To.Rotation().Yaw;
//		}
//	}
//	else if (!bRelentless && FVector::Dist(Target->GetActorLocation(), GetActorLocation()) > LoseSightRadius)
//	{
//		State = EBlobState::Wander;
//		Home = GetActorLocation() - FVector(0.f, 0.f, BlobRadius);
//		bHasWanderGoal = false;
//	}
//}
//
//bool ABlobEnemy::FindGround(const FVector& Around, FVector& OutGround) const
//{
//	const FVector Start = Around + FVector(0.f, 0.f, MaxStepUp + 5.f);
//	const FVector End = Around - FVector(0.f, 0.f, MaxDropDown);
//	FCollisionQueryParams Params(SCENE_QUERY_STAT(BlobGround), false, this);
//	FHitResult Hit;
//	if (GetWorld()->LineTraceSingleByObjectType(Hit, Start, End, FCollisionObjectQueryParams(ECC_WorldStatic), Params))
//	{
//		OutGround = FVector(Around.X, Around.Y, Hit.ImpactPoint.Z);
//		return true;
//	}
//	return false;
//}
//
//bool ABlobEnemy::FindFooting(const FVector& Around, FVector& OutGround) const
//{
//	if (!FindGround(Around, OutGround))
//	{
//		return false;
//	}
//	// Probe a ring around the landing spot: every probe must find ground at about the same height,
//	// otherwise the spot is too close to an edge (or a wall) to land on safely.
//	constexpr float LevelTolerance = 30.f;
//	for (int32 i = 0; i < 8 && EdgeMargin > 0.f; ++i)
//	{
//		const float Angle = i * PI / 4.f;
//		const FVector Probe(OutGround.X + FMath::Cos(Angle) * EdgeMargin, OutGround.Y + FMath::Sin(Angle) * EdgeMargin, OutGround.Z);
//		FVector ProbeGround;
//		if (!FindGround(Probe, ProbeGround) || FMath::Abs(ProbeGround.Z - OutGround.Z) > LevelTolerance)
//		{
//			return false;
//		}
//	}
//	return true;
//}
//
//bool ABlobEnemy::PickWanderGoal()
//{
//	const FVector Feet = GetActorLocation() - FVector(0.f, 0.f, BlobRadius);
//	for (int32 Try = 0; Try < 10; ++Try)
//	{
//		const float Angle = Rand.FRandRange(0.f, 2.f * PI);
//		const float Dist = Rand.FRandRange(0.3f, 1.f) * WanderRadius;
//		const FVector Candidate(Home.X + FMath::Cos(Angle) * Dist, Home.Y + FMath::Sin(Angle) * Dist, Feet.Z);
//		FVector Ground;
//		if (FindFooting(Candidate, Ground))
//		{
//			WanderGoal = Ground;
//			bHasWanderGoal = true;
//			return true;
//		}
//	}
//	return false;
//}
//
//void ABlobEnemy::StartHop(APawn* Target)
//{
//	const FVector Feet = GetActorLocation() - FVector(0.f, 0.f, BlobRadius);
//	FVector Dest = Feet;
//	float Height = HopHeight;
//
//	if (bSurpriseHop)
//	{
//		bSurpriseHop = false;
//		Height = HopHeight * 1.5f; // startled jump straight up
//	}
//	else if (State == EBlobState::Chase && Target)
//	{
//		FVector Dir = Target->GetActorLocation() - Feet;
//		Dir.Z = 0.f;
//		const float Dist = Dir.Size();
//		if (Dist > 1.f)
//		{
//			Dir /= Dist;
//			const float Step = ChaseSpeed * (HopDuration + ChaseRestTime);
//			Dest = Feet + Dir * FMath::Min(Step, Dist);
//			DesiredYaw = Dir.Rotation().Yaw;
//		}
//		Height = ChaseHopHeight;
//	}
//	else
//	{
//		if (!bHasWanderGoal)
//		{
//			PickWanderGoal();
//		}
//		if (bHasWanderGoal)
//		{
//			FVector Dir = WanderGoal - Feet;
//			Dir.Z = 0.f;
//			const float Dist = Dir.Size();
//			if (Dist > 1.f)
//			{
//				Dir /= Dist;
//				const float Step = WanderSpeed * (HopDuration + WanderRestTime);
//				Dest = Feet + Dir * FMath::Min(Step, Dist);
//				DesiredYaw = Dir.Rotation().Yaw;
//			}
//		}
//		Height = HopHeight * Rand.FRandRange(0.8f, 1.15f);
//	}
//
//	// Only ever land on safe footing: never over or off an edge.
//	FVector Ground = Feet;
//	const FVector Travel(Dest.X - Feet.X, Dest.Y - Feet.Y, 0.f);
//	const float Reach = Travel.Size();
//	if (Reach > 1.f)
//	{
//		const FVector Dir = Travel / Reach;
//		bool bFound = FindFooting(Dest, Ground);
//		if (!bFound && State == EBlobState::Chase && Target)
//		{
//			// A gap between us and the player: leap to the nearest safe spot on the far side.
//			const float ToTarget = FVector::Dist2D(Target->GetActorLocation(), Feet);
//			for (float Leap = Reach + 25.f; !bFound && Leap < MaxLeapDistance + 25.f; Leap += 25.f)
//			{
//				const float Distance = FMath::Min(Leap, MaxLeapDistance);
//				if (Distance > ToTarget + 2.f * BlobRadius)
//				{
//					break; // never leap past the player
//				}
//				if (FindFooting(Feet + Dir * Distance, Ground))
//				{
//					bFound = true;
//					Height = ChaseHopHeight * 1.6f;
//				}
//			}
//		}
//		// Otherwise go as far as is safe: right up to an edge, but not over it.
//		for (int32 Tenth = 9; Tenth >= 1 && !bFound; --Tenth)
//		{
//			bFound = FindFooting(Feet + Dir * (Reach * Tenth / 10.f), Ground);
//		}
//		if (!bFound)
//		{
//			Ground = Feet; // nowhere safe: hop in place
//			bHasWanderGoal = false;
//		}
//	}
//
//	HopStart = Feet;
//	HopEnd = Ground;
//	HopTime = 0.f;
//	CurrentHopHeight = Height;
//	bInAir = true;
//	PlaySquish(false);
//}
//
//void ABlobEnemy::Land()
//{
//	SetActorLocation(HopEnd + FVector(0.f, 0.f, BlobRadius));
//	bInAir = false;
//	TimeSinceLanding = 0.f;
//	++LandCount;
//
//	if (State == EBlobState::Chase)
//	{
//		RestTimer = ChaseRestTime;
//	}
//	else
//	{
//		RestTimer = WanderRestTime * Rand.FRandRange(0.6f, 1.6f);
//		if (bHasWanderGoal && FVector::Dist2D(HopEnd, WanderGoal) < 30.f)
//		{
//			bHasWanderGoal = false;
//			if (WanderRadius > 0.f && Rand.FRand() < 0.35f)
//			{
//				// Arrived: pause and look around for a moment. (A blob with no wander radius guards its spot facing forward.)
//				RestTimer += Rand.FRandRange(0.4f, 1.2f);
//				DesiredYaw += Rand.FRandRange(-80.f, 80.f);
//			}
//		}
//	}
//	CurrentRestTime = RestTimer;
//	PlaySquish(true);
//}
//
//void ABlobEnemy::Tick(float DeltaSeconds)
//{
//	Super::Tick(DeltaSeconds);
//
//	LifeTime += DeltaSeconds;
//	NoticeTime += DeltaSeconds;
//	TouchCooldown -= DeltaSeconds;
//	TimeSinceAlert += DeltaSeconds;
//
//	APawn* Target = FindPlayerPawn();
//	UpdateAwareness(Target);
//
//	if (bInAir)
//	{
//		HopTime += DeltaSeconds;
//		const float Alpha = HopTime / HopDuration;
//		if (Alpha >= 1.f)
//		{
//			Land();
//		}
//		else
//		{
//			FVector Feet = FMath::Lerp(HopStart, HopEnd, Alpha);
//			Feet.Z += 4.f * CurrentHopHeight * Alpha * (1.f - Alpha); // parabola
//			SetActorLocation(Feet + FVector(0.f, 0.f, BlobRadius));
//		}
//	}
//	else
//	{
//		TimeSinceLanding += DeltaSeconds;
//		RestTimer -= DeltaSeconds;
//		if (State == EBlobState::Chase && Target)
//		{
//			DesiredYaw = (Target->GetActorLocation() - GetActorLocation()).Rotation().Yaw; // keep eyes on the player
//		}
//		if (RestTimer <= 0.f)
//		{
//			StartHop(Target);
//		}
//	}
//
//	const FRotator Current = GetActorRotation();
//	SetActorRotation(FMath::RInterpTo(Current, FRotator(0.f, DesiredYaw, 0.f), DeltaSeconds, 8.f));
//
//	UpdateSquashStretch(DeltaSeconds);
//	UpdateEyes(DeltaSeconds, Target);
//}
//
//void ABlobEnemy::UpdateSquashStretch(float DeltaSeconds)
//{
//	FVector Scale = FVector::OneVector;
//	if (bInAir)
//	{
//		// Stretch along the direction of travel: tall when rising or falling fast, round at the top.
//		const float Alpha = FMath::Clamp(HopTime / HopDuration, 0.f, 1.f);
//		const float VerticalSpeed = (HopEnd.Z - HopStart.Z) / HopDuration + 4.f * CurrentHopHeight * (1.f - 2.f * Alpha) / HopDuration;
//		const float MaxSpeed = FMath::Max(4.f * CurrentHopHeight / HopDuration, 1.f);
//		const float Stretch = 1.f + StretchAmount * FMath::Clamp(FMath::Abs(VerticalSpeed) / MaxSpeed, 0.f, 1.f);
//		const float Thin = 1.f / FMath::Sqrt(Stretch); // keep the volume roughly the same
//		Scale = FVector(Thin, Thin, Stretch);
//	}
//	else
//	{
//		// Jelly wobble after landing.
//		float Squash = SquashAmount * FMath::Exp(-6.f * TimeSinceLanding) * FMath::Cos(18.f * TimeSinceLanding);
//		// Crouch just before jumping.
//		constexpr float AnticipationTime = 0.14f;
//		if (RestTimer < AnticipationTime)
//		{
//			const float K = 1.f - FMath::Max(RestTimer, 0.f) / AnticipationTime;
//			Squash += SquashAmount * 0.6f * K * K;
//		}
//		// Gentle breathing so it never looks frozen.
//		Squash += 0.03f * FMath::Sin(LifeTime * 3.2f);
//		Scale = FVector(1.f + Squash * 0.6f, 1.f + Squash * 0.6f, 1.f - Squash);
//	}
//	SquashPivot->SetRelativeScale3D(Scale);
//}
//
//void ABlobEnemy::UpdateEyes(float DeltaSeconds, const APawn* Target)
//{
//	// Blink: eyes squeeze shut and open again. Sometimes a quick double blink.
//	if (BlinkTime < 0.f)
//	{
//		BlinkTimer -= DeltaSeconds;
//		if (BlinkTimer <= 0.f)
//		{
//			BlinkTime = 0.f;
//		}
//	}
//	else
//	{
//		BlinkTime += DeltaSeconds;
//		if (BlinkTime >= BlinkDuration)
//		{
//			BlinkTime = -1.f;
//			BlinkTimer = Rand.FRand() < 0.2f ? 0.18f : Rand.FRandRange(MinBlinkInterval, FMath::Max(MinBlinkInterval, MaxBlinkInterval));
//		}
//	}
//	const float Lid = BlinkTime >= 0.f ? FMath::Sin(PI * FMath::Clamp(BlinkTime / BlinkDuration, 0.f, 1.f)) : 0.f;
//	const float Open = 1.f - 0.9f * Lid;
//
//	// Eyes pop wide for a moment when it spots the player.
//	const float Wide = 1.f + 0.35f * FMath::Exp(-4.f * NoticeTime);
//
//	// Eyes glance toward the player; idle eyes drift a little.
//	FVector Look = FVector::ZeroVector;
//	if (Target && State == EBlobState::Chase)
//	{
//		const FVector Local = GetActorTransform().InverseTransformVectorNoScale(Target->GetActorLocation() - GetActorLocation()).GetSafeNormal();
//		Look = FVector(0.f, Local.Y, Local.Z) * BlobRadius * 0.07f;
//	}
//	else
//	{
//		Look = FVector(0.f, FMath::Sin(LifeTime * 0.7f), 0.5f * FMath::Sin(LifeTime * 0.43f)) * BlobRadius * 0.04f;
//	}
//
//	const FVector EyeScale = EyeBaseScale * FVector(Wide, Wide, Wide * Open);
//	LeftEye->SetRelativeLocation(LeftEyeBase + Look);
//	RightEye->SetRelativeLocation(RightEyeBase + Look);
//	LeftEye->SetRelativeScale3D(EyeScale);
//	RightEye->SetRelativeScale3D(EyeScale);
//}
//
//void ABlobEnemy::PlaySquish(bool bLanding)
//{
//	++SquishPlayCount;
//	if (!FApp::CanEverRenderAudio() || !GetWorld())
//	{
//		return; // headless / no audio
//	}
//
//	// Take-offs are softer than landings, and bigger hops land harder.
//	float Volume = SquishVolume * (bLanding ? 1.f : 0.5f);
//	if (bLanding)
//	{
//		Volume *= FMath::GetMappedRangeValueClamped(FVector2f(20.f, 120.f), FVector2f(0.6f, 1.1f), CurrentHopHeight);
//	}
//	// Bigger blobs sound deeper; every squish is a little different.
//	const float SizePitch = FMath::Clamp(FMath::Sqrt(45.f / FMath::Max(BlobRadius, 1.f)), 0.6f, 1.6f);
//	const float Pitch = SizePitch * Rand.FRandRange(0.92f, 1.12f);
//	const FVector Where = GetActorLocation() - FVector(0.f, 0.f, BlobRadius);
//
//	USoundBase* Sound = SquishSound;
//	if (!Sound)
//	{
//		Sound = UBlobSquishWave::CreateSquish(this, bLanding, Rand.RandRange(0, 2));
//	}
//	UGameplayStatics::PlaySoundAtLocation(this, Sound, Where, Volume, Pitch, 0.f, SquishAttenuation);
//}
//
//void ABlobEnemy::PlayAlert()
//{
//	if (TimeSinceAlert < AlertCooldown)
//	{
//		return;
//	}
//	TimeSinceAlert = 0.f;
//	++AlertPlayCount;
//	if (!FApp::CanEverRenderAudio() || !GetWorld())
//	{
//		return; // headless / no audio
//	}
//
//	// Comes from its mouth rather than its feet; bigger blobs chirp lower, like the squish.
//	const float SizePitch = FMath::Clamp(FMath::Sqrt(45.f / FMath::Max(BlobRadius, 1.f)), 0.6f, 1.6f);
//	const float Pitch = SizePitch * Rand.FRandRange(0.96f, 1.06f);
//	USoundBase* Sound = AlertSound;
//	if (!Sound)
//	{
//		Sound = UBlobSquishWave::CreateAlert(this, Rand.RandRange(0, 1));
//	}
//	UGameplayStatics::PlaySoundAtLocation(this, Sound, GetActorLocation(), AlertVolume, Pitch, 0.f, SquishAttenuation);
//}
//
//void ABlobEnemy::OnHitboxBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
//	UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
//{
//	// Only the player: a pawn driven by a PlayerController (doesn't rely on a PlayerState existing).
//	APawn* Pawn = Cast<APawn>(OtherActor);
//	const AController* Controller = Pawn ? Pawn->GetController() : nullptr;
//	if (!Controller || !Controller->IsPlayerController() || TouchCooldown > 0.f)
//	{
//		return;
//	}
//	TouchCooldown = 1.f;
//
//	if (UFunction* DeathFunc = Pawn->FindFunction(DeathFunctionName))
//	{
//		TArray<uint8> Params;
//		Params.SetNumZeroed(DeathFunc->ParmsSize);
//		Pawn->ProcessEvent(DeathFunc, Params.Num() > 0 ? Params.GetData() : nullptr);
//	}
//	else
//	{
//		UE_LOG(LogTemp, Warning, TEXT("BlobEnemy: %s has no function named %s"), *Pawn->GetName(), *DeathFunctionName.ToString());
//	}
//
//	OnTouchedPlayer.Broadcast(Pawn);
//	OnTouchedPlayerNative.Broadcast(this, Pawn);
//}
