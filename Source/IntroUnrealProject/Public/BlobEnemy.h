//#pragma once
//
//#include "CoreMinimal.h"
//#include "GameFramework/Actor.h"
//#include "BlobEnemy.generated.h"
//
//class USceneComponent;
//class USphereComponent;
//class UStaticMeshComponent;
//class UMaterialInstanceDynamic;
//class USoundBase;
//class USoundAttenuation;
//
///** What the blob does as soon as play starts. */
//UENUM(BlueprintType)
//enum class EBlobStartBehavior : uint8
//{
//	/** Hop around near where it was placed until it sees the player. */
//	Wander,
//	/** Head straight for the player from the start and never give up. */
//	Chase
//};
//
//UENUM(BlueprintType)
//enum class EBlobState : uint8
//{
//	Wander,
//	Chase
//};
//
//DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FBlobTouchedPlayerSignature, AActor*, Player);
//DECLARE_MULTICAST_DELEGATE_TwoParams(FBlobTouchedPlayerNative, class ABlobEnemy*, AActor*);
//
///**
// * A squishy, hopping blob enemy. A bright, randomly coloured sphere with two dark eyes
// * that blink. It hops (with squash and stretch and a squishy sound on take-off and landing),
// * wanders until the player comes into view, then chases. Touching the player calls the
// * player's Death function.
// */
//UCLASS(Blueprintable)
//class INTROUNREALPROJECT_API ABlobEnemy : public AActor
//{
//	GENERATED_BODY()
//
//public:
//	ABlobEnemy();
//
//	virtual void OnConstruction(const FTransform& Transform) override;
//	virtual void Tick(float DeltaSeconds) override;
//
//	// ---------------- Behaviour ----------------
//
//	/** Start by wandering, or chase the player immediately. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Behaviour")
//	EBlobStartBehavior StartBehavior = EBlobStartBehavior::Wander;
//
//	/** How far it can see the player while wandering. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Behaviour", meta = (ClampMin = "0", Units = "cm"))
//	float SightRadius = 1200.f;
//
//	/** Half-angle of its field of view (60 = a 120 degree cone in front of its eyes). */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Behaviour", meta = (ClampMin = "0", ClampMax = "180", Units = "deg"))
//	float SightHalfAngle = 60.f;
//
//	/** It notices the player this close no matter which way it faces. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Behaviour", meta = (ClampMin = "0", Units = "cm"))
//	float NoticeRadius = 250.f;
//
//	/** While chasing (after spotting the player while wandering), it gives up beyond this distance. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Behaviour", meta = (ClampMin = "0", Units = "cm"))
//	float LoseSightRadius = 2000.f;
//
//	/** How far from its home spot it wanders. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Behaviour", meta = (ClampMin = "0", Units = "cm"))
//	float WanderRadius = 600.f;
//
//	/** Function called on the player when touched. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Behaviour")
//	FName DeathFunctionName = TEXT("Death");
//
//	// ---------------- Movement ----------------
//
//	/** Average ground speed while wandering. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Movement", meta = (ClampMin = "0", Units = "CentimetersPerSecond"))
//	float WanderSpeed = 110.f;
//
//	/** Average ground speed while chasing. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Movement", meta = (ClampMin = "0", Units = "CentimetersPerSecond"))
//	float ChaseSpeed = 240.f;
//
//	/** Height of a wandering hop. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Movement", meta = (ClampMin = "0", Units = "cm"))
//	float HopHeight = 80.f;
//
//	/** Height of a chasing hop (lower and snappier). */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Movement", meta = (ClampMin = "0", Units = "cm"))
//	float ChaseHopHeight = 60.f;
//
//	/** Time spent in the air per hop. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Movement", meta = (ClampMin = "0.1", Units = "s"))
//	float HopDuration = 0.5f;
//
//	/** Pause on the ground between hops while wandering (randomised a little). */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Movement", meta = (ClampMin = "0", Units = "s"))
//	float WanderRestTime = 0.5f;
//
//	/** Pause on the ground between hops while chasing. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Movement", meta = (ClampMin = "0", Units = "s"))
//	float ChaseRestTime = 0.15f;
//
//	/** Highest ledge it will hop up onto. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Movement", meta = (ClampMin = "0", Units = "cm"))
//	float MaxStepUp = 120.f;
//
//	/** Furthest drop it will hop down. It won't hop off edges higher than this. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Movement", meta = (ClampMin = "0", Units = "cm"))
//	float MaxDropDown = 200.f;
//
//	/** While chasing, the longest leap it will make to cross a gap (only if there is safe ground on the other side). */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Movement", meta = (ClampMin = "0", Units = "cm"))
//	float MaxLeapDistance = 450.f;
//
//	/**
//	 * How far its centre stays back from any edge. It only ever lands where there is level ground all
//	 * around it, so its whole body stays on the platform and it can never slip or hop off an edge.
//	 */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Movement", meta = (ClampMin = "0", Units = "cm"))
//	float EdgeMargin = 50.f;
//
//	// ---------------- Look ----------------
//
//	/** Radius of the body sphere. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Look", meta = (ClampMin = "5", Units = "cm"))
//	float BlobRadius = 45.f;
//
//	/** Pick a random bright colour when play starts. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Look")
//	bool bRandomColor = true;
//
//	/** Body colour used when Random Color is off. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Look", meta = (EditCondition = "!bRandomColor"))
//	FLinearColor BodyColor = FLinearColor(0.1f, 0.9f, 0.3f);
//
//	/** How much it flattens on landing (0 = none). */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Look", meta = (ClampMin = "0", ClampMax = "0.8"))
//	float SquashAmount = 0.35f;
//
//	/** How much it stretches while flying (0 = none). */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Look", meta = (ClampMin = "0", ClampMax = "1"))
//	float StretchAmount = 0.3f;
//
//	/** Shortest and longest wait between blinks. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Look", meta = (ClampMin = "0.1", Units = "s"))
//	float MinBlinkInterval = 1.5f;
//
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Look", meta = (ClampMin = "0.1", Units = "s"))
//	float MaxBlinkInterval = 4.5f;
//
//	/** How long one blink takes. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Look", meta = (ClampMin = "0.05", Units = "s"))
//	float BlinkDuration = 0.16f;
//
//	// ---------------- Sound ----------------
//
//	/** Optional sound for hops and landings. If empty, a squish is synthesised at runtime. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Sound")
//	TObjectPtr<USoundBase> SquishSound;
//
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Sound", meta = (ClampMin = "0"))
//	float SquishVolume = 0.8f;
//
//	/** Optional sound for the moment it spots the player. If empty, a bubbly "blup-BLIP!" chirp is synthesised. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Sound")
//	TObjectPtr<USoundBase> AlertSound;
//
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Sound", meta = (ClampMin = "0"))
//	float AlertVolume = 1.f;
//
//	/** Shortest time between two alerts, so losing and re-spotting the player doesn't spam it. */
//	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blob|Sound", meta = (ClampMin = "0", Units = "s"))
//	float AlertCooldown = 3.f;
//
//	// ---------------- Events ----------------
//
//	/** Fired when the blob touches the player (after Death is called). */
//	UPROPERTY(BlueprintAssignable, Category = "Blob")
//	FBlobTouchedPlayerSignature OnTouchedPlayer;
//
//	FBlobTouchedPlayerNative OnTouchedPlayerNative;
//
//	// ---------------- Queries ----------------
//
//	UFUNCTION(BlueprintPure, Category = "Blob")
//	EBlobState GetBlobState() const { return State; }
//
//	UFUNCTION(BlueprintPure, Category = "Blob")
//	bool IsInAir() const { return bInAir; }
//
//	UFUNCTION(BlueprintPure, Category = "Blob")
//	FLinearColor GetCurrentColor() const { return CurrentColor; }
//
//	int32 GetLandCount() const { return LandCount; }
//	int32 GetSquishPlayCount() const { return SquishPlayCount; }
//	int32 GetAlertPlayCount() const { return AlertPlayCount; }
//	USceneComponent* GetSquashPivot() const { return SquashPivot; }
//	UStaticMeshComponent* GetBody() const { return Body; }
//	UStaticMeshComponent* GetEye(int32 Index) const { return Index == 0 ? LeftEye : RightEye; }
//
//protected:
//	virtual void BeginPlay() override;
//
//	/** Root: overlap-only sphere at the blob's centre that detects the player. */
//	UPROPERTY(VisibleAnywhere, Category = "Blob")
//	TObjectPtr<USphereComponent> Hitbox;
//
//	/** Scaled for squash and stretch; sits at the blob's feet so it squashes onto the ground. */
//	UPROPERTY(VisibleAnywhere, Category = "Blob")
//	TObjectPtr<USceneComponent> SquashPivot;
//
//	UPROPERTY(VisibleAnywhere, Category = "Blob")
//	TObjectPtr<UStaticMeshComponent> Body;
//
//	UPROPERTY(VisibleAnywhere, Category = "Blob")
//	TObjectPtr<UStaticMeshComponent> LeftEye;
//
//	UPROPERTY(VisibleAnywhere, Category = "Blob")
//	TObjectPtr<UStaticMeshComponent> RightEye;
//
//	UFUNCTION()
//	void OnHitboxBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
//		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);
//
//private:
//	void UpdateLayout();
//	void ApplyColors(const FLinearColor& Color);
//	static FLinearColor MakeBrightColor(FRandomStream& Stream);
//
//	APawn* FindPlayerPawn() const;
//	bool CanSee(const APawn* Target) const;
//	void UpdateAwareness(APawn* Target);
//
//	void StartHop(APawn* Target);
//	void Land();
//	bool FindGround(const FVector& Around, FVector& OutGround) const;
//	/** Like FindGround, but only succeeds if there is level ground EdgeMargin all around (safe to land on). */
//	bool FindFooting(const FVector& Around, FVector& OutGround) const;
//	bool PickWanderGoal();
//
//	void UpdateSquashStretch(float DeltaSeconds);
//	void UpdateEyes(float DeltaSeconds, const APawn* Target);
//	void PlaySquish(bool bLanding);
//	void PlayAlert();
//
//	// state
//	EBlobState State = EBlobState::Wander;
//	FVector Home = FVector::ZeroVector;
//	FVector WanderGoal = FVector::ZeroVector;
//	bool bHasWanderGoal = false;
//
//	bool bInAir = false;
//	FVector HopStart = FVector::ZeroVector;
//	FVector HopEnd = FVector::ZeroVector;
//	float HopTime = 0.f;
//	float CurrentHopHeight = 0.f;
//	float RestTimer = 0.f;
//	float CurrentRestTime = 0.f;
//	float TimeSinceLanding = 10.f;
//	float DesiredYaw = 0.f;
//	bool bSurpriseHop = false;
//
//	float BlinkTimer = 2.f;
//	float BlinkTime = -1.f;
//	float NoticeTime = 10.f; // time since it spotted the player (eyes go wide)
//	float LifeTime = 0.f;
//	float TouchCooldown = 0.f;
//
//	int32 LandCount = 0;
//	int32 SquishPlayCount = 0;
//	int32 AlertPlayCount = 0;
//	float TimeSinceAlert = 1000.f;
//
//	FLinearColor CurrentColor = FLinearColor::White;
//	FRandomStream Rand;
//
//	UPROPERTY(Transient)
//	TObjectPtr<UMaterialInstanceDynamic> BodyMaterial;
//
//	UPROPERTY(Transient)
//	TObjectPtr<UMaterialInstanceDynamic> EyeMaterial;
//
//	UPROPERTY(Transient)
//	TObjectPtr<USoundAttenuation> SquishAttenuation;
//
//	FVector EyeBaseScale = FVector::OneVector;
//	FVector LeftEyeBase = FVector::ZeroVector;
//	FVector RightEyeBase = FVector::ZeroVector;
//};
