#include "PirateCreaseComponent.h"

#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "SceneInterface.h"
#include "GameFramework/Actor.h"

namespace
{
/** Degrees between two directions. */
float AngleBetween(const FVector& A, const FVector& B)
{
	return float(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(A.GetSafeNormal() | B.GetSafeNormal(), -1.0, 1.0))));
}
}

UPirateCreaseComponent::UPirateCreaseComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	// After the animation has posed the mesh.
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UPirateCreaseComponent::Watch(USkeletalMeshComponent* Mesh)
{
	if (!Mesh || Watched.ContainsByPredicate([Mesh](const FWatched& W) { return W.Mesh.Get() == Mesh; }))
	{
		return;
	}
	Watched.AddDefaulted_GetRef().Mesh = Mesh;
	AddTickPrerequisiteComponent(Mesh);
}

void UPirateCreaseComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	for (int32 i = Watched.Num() - 1; i >= 0; --i)
	{
		USkeletalMeshComponent* Mesh = Watched[i].Mesh.Get();
		if (!Mesh)
		{
			Watched.RemoveAtSwap(i);
		}
		else if (Mesh->GetSkeletalMeshAsset() && DeltaTime > 0.f)
		{
			SwingBeard(Watched[i], Mesh, DeltaTime);
			Update(Watched[i], Mesh, DeltaTime);
		}
	}
}

void UPirateCreaseComponent::SwingBeard(FWatched& W, USkeletalMeshComponent* Mesh, float DeltaTime) const
{
	const FVector Head = Mesh->GetBoneLocation(TEXT("head"));
	const float Dt = FMath::Min(DeltaTime, 0.05f);
	if (!W.bStarted || FVector::DistSquared(Head, W.Head) > FMath::Square(300.0)) // (a first frame, or a teleport)
	{
		W.Head = Head;
		W.HeadVelocity = W.Sway = W.SwayVelocity = FVector::ZeroVector;
		return;
	}
	const FVector Velocity = (Head - W.Head) / DeltaTime;
	const FVector Push = ((Velocity - W.HeadVelocity) / DeltaTime).GetClampedToMaxSize(2500.0);
	W.Head = Head;
	W.HeadVelocity = Velocity;
	FVector Wind = FVector::ZeroVector;
	if (const UWorld* World = GetWorld(); World && World->Scene)
	{
		float Speed = 0.f, MinGust = 0.f, MaxGust = 0.f;
		World->Scene->GetWindParameters_GameThread(Head, Wind, Speed, MinGust, MaxGust);
		Wind *= Speed * 100.0; // m/s to cm/s
	}
	// A damped spring (about three swings a second): left behind when the head speeds up, blown by the air going past.
	constexpr double Spring = 355.0, Damping = 10.0;
	W.SwayVelocity += (-Spring * W.Sway - Damping * W.SwayVelocity - 0.35 * Push + 0.6 * (Wind - Velocity)) * Dt;
	W.Sway = (W.Sway + W.SwayVelocity * Dt).GetClampedToMaxSize(1.4);
}

void UPirateCreaseComponent::Update(FWatched& W, USkeletalMeshComponent* Mesh, float DeltaTime) const
{
	auto Loc = [Mesh](const TCHAR* Bone) { return Mesh->GetBoneLocation(FName(Bone), EBoneSpaces::ComponentSpace); };

	const FVector Pelvis = Loc(TEXT("pelvis")), Chest = Loc(TEXT("spine_05"));
	const FVector Down = (Pelvis - Chest).GetSafeNormal();
	float Target[NumZones];
	static const TCHAR* Names[2][6] = {
		{ TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"), TEXT("thigh_l"), TEXT("calf_l"), TEXT("foot_l") },
		{ TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r"), TEXT("thigh_r"), TEXT("calf_r"), TEXT("foot_r") } };
	FVector Shoulder[2], Hip[2];
	for (int32 s = 0; s < 2; ++s)
	{
		FVector P[6];
		for (int32 k = 0; k < 6; ++k)
		{
			P[k] = Loc(Names[s][k]);
		}
		Shoulder[s] = P[0];
		Hip[s] = P[3];
		Target[ElbowL + s] = FMath::Clamp((AngleBetween(P[1] - P[0], P[2] - P[1]) - 12.f) / 85.f, 0.f, 1.f);
		// The sleeves hang true about 45 degrees out from the body: below that they bunch under the arm (down to -1),
		// above it on top of the shoulder (up to 1).
		const float Raised = AngleBetween(P[1] - P[0], Down) - 45.f;
		Target[ShoulderL + s] = FMath::Clamp(Raised < 0.f ? Raised / 35.f : Raised / 70.f, -1.f, 1.f);
		Target[HipL + s] = FMath::Clamp((AngleBetween(P[4] - P[3], Down) - 6.f) / 65.f, 0.f, 1.f);
		Target[KneeL + s] = FMath::Clamp((AngleBetween(P[4] - P[3], P[5] - P[4]) - 8.f) / 80.f, 0.f, 1.f);
	}
	// The line of the shoulders against the line of the hips, and the lean of the back.
	const FVector Shoulders = (Shoulder[0] - Shoulder[1]).GetSafeNormal(), Hips = (Hip[0] - Hip[1]).GetSafeNormal();
	Target[Twist] = FMath::Clamp(float(FMath::Asin(FMath::Clamp((Hips ^ Shoulders) | -Down, -1.0, 1.0))) / 0.5f, -1.f, 1.f);
	const FVector PelvisUp = Mesh->GetBoneLocation(TEXT("spine_02"), EBoneSpaces::ComponentSpace) - Pelvis;
	const FVector ChestUp = Loc(TEXT("neck_01")) - Loc(TEXT("spine_04"));
	// (The mesh faces +Y: positive is bent forwards.)
	Target[Bend] = FMath::Clamp(float((ChestUp.GetSafeNormal() - PelvisUp.GetSafeNormal()) | FVector(0.0, 1.0, 0.0)) / 0.45f, -1.f, 1.f);

	float Moved = 0.f;
	for (int32 z = 0; z < NumZones; ++z)
	{
		const float Old = W.Amount[z];
		W.Amount[z] = W.bStarted ? FMath::FInterpTo(Old, Target[z], DeltaTime, 14.f) : Target[z];
		if (W.bStarted)
		{
			const float Change = FMath::Abs(W.Amount[z] - Old);
			Moved += Change;
			W.Phase[z] = FMath::Fmod(W.Phase[z] + Change * 0.4f, 500.f);
		}
	}
	const AActor* Owner = Mesh->GetOwner();
	const float Speed = Owner ? float(Owner->GetVelocity().Size()) : 0.f;
	W.Energy = FMath::FInterpTo(W.Energy, FMath::Clamp(Moved / DeltaTime * 0.1f + Speed / 700.f, 0.f, 1.f), DeltaTime, 3.f);
	W.BodyPhase = FMath::Fmod(W.BodyPhase + W.Energy * DeltaTime * 0.35f, 500.f);
	W.bStarted = true;

	const float* A = W.Amount;
	const float* Ph = W.Phase;
	const float K = Strength;
	const float Data[28] = {
		A[ElbowL] * K, A[ElbowR] * K, A[ShoulderL] * K, A[ShoulderR] * K,
		A[HipL] * K, A[HipR] * K, A[KneeL] * K, A[KneeR] * K,
		A[Twist] * K, A[Bend] * K, W.Energy * K, 0.f,
		Ph[ElbowL], Ph[ElbowR], Ph[ShoulderL], Ph[ShoulderR],
		Ph[HipL], Ph[HipR], Ph[KneeL], Ph[KneeR],
		Ph[Twist] + Ph[Bend], W.BodyPhase, 0.f, 0.f,
		float(W.Sway.X), float(W.Sway.Y), float(W.Sway.Z), 0.f };
	Mesh->SetCustomPrimitiveDataFloatArray(0, MakeConstArrayView(Data, 28));
}
