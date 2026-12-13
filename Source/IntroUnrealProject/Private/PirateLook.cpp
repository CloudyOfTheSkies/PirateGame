#include "PirateLook.h"

#include "ClothingSimulationInteractor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace
{
/** The baked skin's own colour (linear, measured on T_Pirate_Body_BaseColor): skin tones are tints of it. */
const FLinearColor BakedSkin(0.156f, 0.070f, 0.042f);
/** The brown the hairs were made with (M_OW_PirateBeard): hair colours are tints of it. */
const FLinearColor MadeHair(0.052f, 0.030f, 0.019f);

struct FSkinTone
{
	const TCHAR* Name;
	FLinearColor Colour; // linear
};
const FSkinTone SkinTones[] = {
	{ TEXT("Pale"), FLinearColor(0.27f, 0.16f, 0.10f) },
	{ TEXT("Fair"), FLinearColor(0.22f, 0.12f, 0.075f) },
	{ TEXT("Tanned"), BakedSkin },
	{ TEXT("Olive"), FLinearColor(0.17f, 0.10f, 0.05f) },
	{ TEXT("Brown"), FLinearColor(0.085f, 0.043f, 0.024f) },
	{ TEXT("Dark"), FLinearColor(0.038f, 0.019f, 0.011f) },
};

struct FHairColour
{
	const TCHAR* Name;
	FLinearColor Colour; // linear, the average hair
	float Grey;          // share of grey hairs
};
const FHairColour HairColours[] = {
	{ TEXT("Black"), FLinearColor(0.010f, 0.009f, 0.008f), 0.06f },
	{ TEXT("Brown"), MadeHair, 0.14f },
	{ TEXT("Chestnut"), FLinearColor(0.10f, 0.042f, 0.018f), 0.05f },
	{ TEXT("Ginger"), FLinearColor(0.28f, 0.085f, 0.025f), 0.03f },
	{ TEXT("Blond"), FLinearColor(0.40f, 0.27f, 0.12f), 0.03f },
	{ TEXT("Grey"), FLinearColor(0.20f, 0.19f, 0.18f), 0.85f },
};

struct FCoatColour
{
	const TCHAR* Name;
	FLinearColor Colour; // linear, at the red cloth's brightness
	float Amount;        // 0: his own red
};
const FCoatColour CoatColours[] = {
	{ TEXT("Crimson"), FLinearColor(0.19f, 0.0065f, 0.0086f), 0.f },
	{ TEXT("Navy"), FLinearColor(0.012f, 0.025f, 0.09f), 1.f },
	{ TEXT("Black"), FLinearColor(0.012f, 0.012f, 0.013f), 1.f },
	{ TEXT("Forest"), FLinearColor(0.015f, 0.06f, 0.022f), 1.f },
	{ TEXT("Purple"), FLinearColor(0.06f, 0.012f, 0.09f), 1.f },
	{ TEXT("Mustard"), FLinearColor(0.30f, 0.17f, 0.02f), 1.f },
	{ TEXT("Brown"), FLinearColor(0.07f, 0.035f, 0.015f), 1.f },
};

/** A linear colour as the menu should show it (brightened a little: the textures carry their own shading). */
FLinearColor Swatch(const FLinearColor& Linear, float Gain)
{
	const FLinearColor C = Linear * Gain;
	const FColor S = FLinearColor(FMath::Min(C.R, 1.f), FMath::Min(C.G, 1.f), FMath::Min(C.B, 1.f)).ToFColorSRGB();
	return FLinearColor(S.R / 255.f, S.G / 255.f, S.B / 255.f, 1.f);
}

FLinearColor Divide(const FLinearColor& A, const FLinearColor& B)
{
	return FLinearColor(A.R / B.R, A.G / B.G, A.B / B.B, 1.f);
}

const FName MorphFemale(TEXT("Female"));
const FName MorphHeavy(TEXT("Heavy"));
const FName MorphThin(TEXT("Thin"));
const FName MorphMuscle(TEXT("Muscle"));
const FName MorphShave(TEXT("Shave"));
}

// ----------------------------------------------------------------------------------------------------
// FPirateLook
// ----------------------------------------------------------------------------------------------------

int32 FPirateLook::NumSkins() { return UE_ARRAY_COUNT(SkinTones); }
int32 FPirateLook::NumHairs() { return UE_ARRAY_COUNT(HairColours); }
int32 FPirateLook::NumCoats() { return UE_ARRAY_COUNT(CoatColours); }
FLinearColor FPirateLook::SkinSwatch(int32 I) { return Swatch(SkinTones[FMath::Clamp(I, 0, NumSkins() - 1)].Colour, 2.2f); }
FLinearColor FPirateLook::HairSwatch(int32 I) { return Swatch(HairColours[FMath::Clamp(I, 0, NumHairs() - 1)].Colour, 2.f); }
FLinearColor FPirateLook::CoatSwatch(int32 I) { return Swatch(CoatColours[FMath::Clamp(I, 0, NumCoats() - 1)].Colour, 2.f); }
FString FPirateLook::SkinName(int32 I) { return SkinTones[FMath::Clamp(I, 0, NumSkins() - 1)].Name; }
FString FPirateLook::HairName(int32 I) { return HairColours[FMath::Clamp(I, 0, NumHairs() - 1)].Name; }
FString FPirateLook::CoatName(int32 I) { return CoatColours[FMath::Clamp(I, 0, NumCoats() - 1)].Name; }

FString FPirateLook::WeightName() const
{
	static const TCHAR* Names[] = { TEXT("Skinny"), TEXT("Thin"), TEXT("Lean"), TEXT("Sturdy"), TEXT("Stout"), TEXT("Round"), TEXT("Heavy") };
	return Names[FMath::Clamp(FMath::RoundToInt32(Weight * 6.f), 0, 6)];
}

FString FPirateLook::BeardName() const
{
	if (Beard < 0.04f)
	{
		return TEXT("Clean shaven");
	}
	if (Beard < 0.25f)
	{
		return TEXT("Stubble");
	}
	if (Beard < 0.6f)
	{
		return TEXT("Short beard");
	}
	return Beard < 0.9f ? TEXT("Beard") : TEXT("Full beard");
}

void FPirateLook::Sanitize()
{
	Height = FMath::Clamp(Height, 0.f, 1.f);
	Weight = FMath::Clamp(Weight, 0.f, 1.f);
	Muscle = FMath::Clamp(Muscle, 0.f, 1.f);
	Beard = FMath::Clamp(Beard, 0.f, 1.f);
	Skin = FMath::Clamp(Skin, 0, NumSkins() - 1);
	Hair = FMath::Clamp(Hair, 0, NumHairs() - 1);
	Coat = FMath::Clamp(Coat, 0, NumCoats() - 1);
}

FPirateLook FPirateLook::Random(FRandomStream& Rand)
{
	FPirateLook L;
	L.bFemale = Rand.FRand() < 0.5f;
	L.Height = FMath::Clamp(0.5f + (Rand.FRand() + Rand.FRand() - 1.f) * 0.6f - (L.bFemale ? 0.12f : 0.f), 0.f, 1.f);
	L.Weight = FMath::Clamp(0.5f + (Rand.FRand() + Rand.FRand() - 1.f) * 0.7f, 0.f, 1.f);
	L.Muscle = FMath::Square(Rand.FRand());
	// (a woman's is not shown: it is kept for if she is made a man)
	L.Beard = Rand.FRand() < 0.25f ? Rand.FRandRange(0.f, 0.2f) : Rand.FRandRange(0.5f, 1.f);
	L.Skin = Rand.RandRange(0, NumSkins() - 1);
	L.Hair = Rand.RandRange(0, NumHairs() - 1);
	L.Coat = Rand.RandRange(0, NumCoats() - 1);
	return L;
}

// ----------------------------------------------------------------------------------------------------
// UPirateLookComponent
// ----------------------------------------------------------------------------------------------------

UPirateLookComponent::UPirateLookComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
	// It also eases while the game is paused (the menu's Character page is open over a paused game).
	PrimaryComponentTick.bTickEvenWhenPaused = true;
}

void UPirateLookComponent::Watch(USkeletalMeshComponent* InMesh)
{
	Mesh = InMesh;
	Shown = Wanted(Target);
	Apply();
}

void UPirateLookComponent::SetLook(const FPirateLook& Look, bool bInstant)
{
	Target = Look;
	Target.Sanitize();
	if (bInstant)
	{
		Shown = Wanted(Target);
		Apply();
	}
	bSettled = false;
	SetComponentTickEnabled(true);
}

UPirateLookComponent::FShown UPirateLookComponent::Wanted(const FPirateLook& L)
{
	FShown S;
	S.Female = L.bFemale ? 1.f : 0.f;
	S.Scale = L.GetScale();
	S.Weight = L.Weight;
	S.Muscle = L.Muscle;
	S.Beard = L.bFemale ? 0.f : L.Beard; // (a woman has none, whatever the slider was left at: the menu hides it)
	S.Skin = Divide(SkinTones[L.Skin].Colour, BakedSkin);
	S.Hair = Divide(HairColours[L.Hair].Colour, MadeHair);
	S.Grey = HairColours[L.Hair].Grey;
	S.Coat = CoatColours[L.Coat].Colour;
	S.CoatAmount = CoatColours[L.Coat].Amount;
	return S;
}

void UPirateLookComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (bSettled || !Mesh.IsValid())
	{
		return;
	}
	const FShown W = Wanted(Target);
	// Ease over about a third of a second (the coat's colour fades through, the body changes shape smoothly).
	const float A = 1.f - FMath::Exp(-FMath::Min(DeltaTime, 0.1f) * 9.f);
	auto Ease = [A](float& V, float To) { V = FMath::Abs(To - V) < 0.002f ? To : FMath::Lerp(V, To, A); };
	auto EaseC = [A](FLinearColor& V, const FLinearColor& To) { V = (To - V).GetMax() < 0.002f && (V - To).GetMax() < 0.002f ? To : FMath::Lerp(V, To, A); };
	Ease(Shown.Female, W.Female);
	Ease(Shown.Scale, W.Scale);
	Ease(Shown.Weight, W.Weight);
	Ease(Shown.Muscle, W.Muscle);
	Ease(Shown.Beard, W.Beard);
	Ease(Shown.Grey, W.Grey);
	Ease(Shown.CoatAmount, W.CoatAmount);
	EaseC(Shown.Skin, W.Skin);
	EaseC(Shown.Hair, W.Hair);
	// (a coat colour fades in from his own red, not from the last colour's)
	EaseC(Shown.Coat, W.CoatAmount > 0.f ? W.Coat : Shown.Coat);
	Apply();
	bSettled = Shown.Female == W.Female && Shown.Scale == W.Scale && Shown.Weight == W.Weight && Shown.Muscle == W.Muscle && Shown.Beard == W.Beard
		&& Shown.Grey == W.Grey && Shown.CoatAmount == W.CoatAmount && Shown.Skin == W.Skin && Shown.Hair == W.Hair;
}

void UPirateLookComponent::Apply()
{
	USkeletalMeshComponent* M = Mesh.Get();
	if (!M)
	{
		return;
	}
	M->SetMorphTarget(MorphFemale, Shown.Female, false);
	M->SetMorphTarget(MorphHeavy, FMath::Max(0.f, Shown.Weight - 0.5f) * 2.f, false);
	M->SetMorphTarget(MorphThin, FMath::Max(0.f, 0.5f - Shown.Weight) * 2.f, false);
	M->SetMorphTarget(MorphMuscle, Shown.Muscle, false);
	M->SetMorphTarget(MorphShave, 1.f - Shown.Beard, false);
	// The mesh's origin is between his feet, so he grows up from the ground.
	M->SetRelativeScale3D(FVector(Shown.Scale));

	// The colours: parameters of the mesh's own material instances (made the first time).
	static const FName Skin(TEXT("LookSkin")), Hair(TEXT("LookHair")), Coat(TEXT("LookCoat")), Extra(TEXT("LookExtra"));
	for (int32 i = 0; i < M->GetNumMaterials(); ++i)
	{
		UMaterialInterface* Mat = M->GetMaterial(i);
		UMaterialInstanceDynamic* Mid = Cast<UMaterialInstanceDynamic>(Mat);
		if (!Mid && Mat)
		{
			Mid = M->CreateDynamicMaterialInstance(i, Mat);
		}
		if (Mid)
		{
			Mid->SetVectorParameterValue(Skin, FLinearColor(Shown.Skin.R, Shown.Skin.G, Shown.Skin.B, Shown.Female));
			Mid->SetVectorParameterValue(Hair, FLinearColor(Shown.Hair.R, Shown.Hair.G, Shown.Hair.B, Shown.Beard));
			Mid->SetVectorParameterValue(Coat, FLinearColor(Shown.Coat.R, Shown.Coat.G, Shown.Coat.B, Shown.CoatAmount));
			Mid->SetVectorParameterValue(Extra, FLinearColor(Shown.Grey, 0.f, 0.f, 0.f));
		}
	}

	// Heavier legs need the coat's cloth to keep further off them (it collides with the mannequin's physics shapes).
	const float Collision = 4.5f + 1.3f * FMath::Max(0.f, Shown.Weight - 0.5f) * 2.f + 0.8f * Shown.Muscle;
	if (FMath::Abs(Collision - AppliedCollision) > 0.05f)
	{
		UClothingSimulationInteractor* Sim = M->GetClothingSimulationInteractor();
		UClothingInteractor* Cloth = Sim ? Sim->GetClothingInteractor(FName(TEXT("CoatCloth"))) : nullptr;
		// (UChaosClothingInteractor::SetCollision, called through reflection: the ChaosCloth module stays editor-only)
		UFunction* Fn = Cloth ? Cloth->FindFunction(TEXT("SetCollision")) : nullptr;
		if (Fn)
		{
			FStructOnScope Params(Fn);
			auto SetFloat = [&](const TCHAR* Name, float V)
			{
				if (FFloatProperty* P = FindFProperty<FFloatProperty>(Fn, Name))
				{
					P->SetPropertyValue_InContainer(Params.GetStructMemory(), V);
				}
			};
			SetFloat(TEXT("CollisionThickness"), Collision);
			SetFloat(TEXT("FrictionCoefficient"), 0.3f);
			SetFloat(TEXT("SelfCollisionThickness"), 2.f);
			Cloth->ProcessEvent(Fn, Params.GetStructMemory());
			AppliedCollision = Collision;
		}
	}
}
