#include "PirateLook.h"

#include "ClothingSimulationInteractor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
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

/** Cloth colours (linear, at the cloth's own brightness; Amount 0: the cloth as it was made). */
struct FDye
{
	const TCHAR* Name;
	FLinearColor Colour;
	float Amount;
};
const FDye ShirtColours[] = {
	{ TEXT("Linen"), FLinearColor(0.164f, 0.147f, 0.119f), 0.f },
	{ TEXT("White"), FLinearColor(0.62f, 0.61f, 0.57f), 1.f },
	{ TEXT("Sky blue"), FLinearColor(0.20f, 0.33f, 0.52f), 1.f },
	{ TEXT("Grey"), FLinearColor(0.15f, 0.15f, 0.15f), 1.f },
	{ TEXT("Black"), FLinearColor(0.018f, 0.018f, 0.02f), 1.f },
	{ TEXT("Red"), FLinearColor(0.40f, 0.04f, 0.035f), 1.f },
	{ TEXT("Sand"), FLinearColor(0.40f, 0.30f, 0.16f), 1.f },
};
const FDye TrouserColours[] = {
	{ TEXT("Brown"), FLinearColor(0.051f, 0.033f, 0.022f), 0.f },
	{ TEXT("Black"), FLinearColor(0.012f, 0.012f, 0.014f), 1.f },
	{ TEXT("Navy"), FLinearColor(0.012f, 0.02f, 0.06f), 1.f },
	{ TEXT("Grey"), FLinearColor(0.07f, 0.07f, 0.07f), 1.f },
	{ TEXT("Tan"), FLinearColor(0.22f, 0.14f, 0.07f), 1.f },
	{ TEXT("Cream"), FLinearColor(0.45f, 0.42f, 0.34f), 1.f },
	{ TEXT("Red"), FLinearColor(0.20f, 0.02f, 0.02f), 1.f },
};
const FDye ScarfColours[] = {
	{ TEXT("Red"), FLinearColor(0.45f, 0.02f, 0.02f), 1.f },
	{ TEXT("Blue"), FLinearColor(0.03f, 0.08f, 0.35f), 1.f },
	{ TEXT("Black"), FLinearColor(0.02f, 0.02f, 0.022f), 1.f },
	{ TEXT("Green"), FLinearColor(0.04f, 0.20f, 0.06f), 1.f },
	{ TEXT("Gold"), FLinearColor(0.55f, 0.35f, 0.04f), 1.f },
	{ TEXT("Purple"), FLinearColor(0.18f, 0.03f, 0.25f), 1.f },
	{ TEXT("White"), FLinearColor(0.65f, 0.64f, 0.60f), 1.f },
};

/** The waistcoat's brocade (the gold flowers in it stay gold). */
const FDye WaistcoatColours[] = {
	{ TEXT("Burgundy"), FLinearColor(0.20f, 0.02f, 0.03f), 1.f },
	{ TEXT("Bottle green"), FLinearColor(0.02f, 0.09f, 0.04f), 1.f },
	{ TEXT("Navy"), FLinearColor(0.015f, 0.025f, 0.10f), 1.f },
	{ TEXT("Black"), FLinearColor(0.015f, 0.015f, 0.017f), 1.f },
	{ TEXT("Ivory"), FLinearColor(0.50f, 0.46f, 0.36f), 1.f },
	{ TEXT("Gold"), FLinearColor(0.42f, 0.27f, 0.05f), 1.f },
	{ TEXT("Plum"), FLinearColor(0.12f, 0.03f, 0.14f), 1.f },
};

const TCHAR* HeadwearNames[FPirateLook::NumHeadwear] = { TEXT("Tricorn hat"), TEXT("Headscarf"), TEXT("Captain's bicorne"), TEXT("Knitted cap"), TEXT("No hat") };
const TCHAR* NeckwearNames[FPirateLook::NumNeckwear] = { TEXT("Neckerchief"), TEXT("Cravat"), TEXT("Open collar") };

FLinearColor DyeParam(const FDye& D)
{
	return FLinearColor(D.Colour.R, D.Colour.G, D.Colour.B, D.Amount);
}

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
int32 FPirateLook::NumShirts() { return UE_ARRAY_COUNT(ShirtColours); }
int32 FPirateLook::NumTrousers() { return UE_ARRAY_COUNT(TrouserColours); }
int32 FPirateLook::NumScarves() { return UE_ARRAY_COUNT(ScarfColours); }
FLinearColor FPirateLook::ShirtSwatch(int32 I) { return Swatch(ShirtColours[FMath::Clamp(I, 0, NumShirts() - 1)].Colour, 1.4f); }
FLinearColor FPirateLook::TrousersSwatch(int32 I) { return Swatch(TrouserColours[FMath::Clamp(I, 0, NumTrousers() - 1)].Colour, 2.f); }
FLinearColor FPirateLook::ScarfSwatch(int32 I) { return Swatch(ScarfColours[FMath::Clamp(I, 0, NumScarves() - 1)].Colour, 1.4f); }
FString FPirateLook::ShirtName(int32 I) { return ShirtColours[FMath::Clamp(I, 0, NumShirts() - 1)].Name; }
FString FPirateLook::TrousersName(int32 I) { return TrouserColours[FMath::Clamp(I, 0, NumTrousers() - 1)].Name; }
FString FPirateLook::ScarfName(int32 I) { return ScarfColours[FMath::Clamp(I, 0, NumScarves() - 1)].Name; }
int32 FPirateLook::NumWaistcoats() { return UE_ARRAY_COUNT(WaistcoatColours); }
FLinearColor FPirateLook::WaistcoatSwatch(int32 I) { return Swatch(WaistcoatColours[FMath::Clamp(I, 0, NumWaistcoats() - 1)].Colour, 1.6f); }
FString FPirateLook::WaistcoatName(int32 I) { return WaistcoatColours[FMath::Clamp(I, 0, NumWaistcoats() - 1)].Name; }
FString FPirateLook::HeadwearName(int32 I) { return HeadwearNames[FMath::Clamp(I, 0, NumHeadwear - 1)]; }
FString FPirateLook::NeckwearName(int32 I) { return NeckwearNames[FMath::Clamp(I, 0, NumNeckwear - 1)]; }
FString FPirateLook::CoatCutName() const { return CoatCut == 1 ? TEXT("Short coat") : TEXT("Long coat"); }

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
	Headwear = FMath::Clamp(Headwear, 0, NumHeadwear - 1);
	CoatCut = FMath::Clamp(CoatCut, 0, 1);
	Shirt = FMath::Clamp(Shirt, 0, NumShirts() - 1);
	Trousers = FMath::Clamp(Trousers, 0, NumTrousers() - 1);
	Scarf = FMath::Clamp(Scarf, 0, NumScarves() - 1);
	Waistcoat = FMath::Clamp(Waistcoat, 0, NumWaistcoats() - 1);
	Neckwear = FMath::Clamp(Neckwear, 0, NumNeckwear - 1);
	Boots = FMath::Clamp(Boots, 0, 1);
	EyePatch = HasEyePatch() ? 1 : 0; // (a save from before there was a choice keeps what it showed)
	Earrings = FMath::Clamp(Earrings, 0, 2);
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
	// (so not every pirate dresses alike, and the grander things are rarer)
	auto Pick = [&Rand](std::initializer_list<float> Odds)
	{
		float Total = 0.f;
		for (float O : Odds)
		{
			Total += O;
		}
		float R = Rand.FRand() * Total;
		int32 i = 0;
		for (float O : Odds)
		{
			if (R < O)
			{
				return i;
			}
			R -= O;
			++i;
		}
		return i - 1;
	};
	L.Headwear = Pick({ 0.30f, 0.20f, 0.14f, 0.20f, 0.16f }); // tricorn, headscarf, bicorne, cap, none
	L.CoatCut = Rand.FRand() < 0.35f ? 1 : 0;
	L.bEpaulettes = Rand.FRand() < (L.Headwear == 2 ? 0.6f : 0.12f);
	L.bWaistcoat = Rand.FRand() < 0.4f;
	L.Waistcoat = Rand.RandRange(0, NumWaistcoats() - 1);
	L.Neckwear = Pick({ 0.5f, 0.28f, 0.22f });
	L.bSash = Rand.FRand() < 0.4f;
	L.bGloves = Rand.FRand() < 0.3f;
	L.Boots = Rand.FRand() < 0.35f ? 1 : 0;
	L.EyePatch = Rand.FRand() < 0.3f ? 1 : 0;
	L.Earrings = Pick({ 0.35f, 0.4f, 0.25f });
	L.bHook = Rand.FRand() < 0.12f;
	L.Shirt = Rand.RandRange(0, NumShirts() - 1);
	L.Trousers = Rand.RandRange(0, NumTrousers() - 1);
	L.Scarf = Rand.RandRange(0, NumScarves() - 1);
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
	AppliedClothes = -1; // (a new mesh shows all its sections)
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
	S.Shirt = DyeParam(ShirtColours[L.Shirt]);
	S.Trousers = DyeParam(TrouserColours[L.Trousers]);
	S.Scarf = DyeParam(ScarfColours[L.Scarf]);
	S.Waistcoat = DyeParam(WaistcoatColours[L.Waistcoat]);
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
	EaseC(Shown.Shirt, W.Shirt);
	EaseC(Shown.Trousers, W.Trousers);
	EaseC(Shown.Scarf, W.Scarf);
	EaseC(Shown.Waistcoat, W.Waistcoat);
	Apply();
	bSettled = Shown.Female == W.Female && Shown.Scale == W.Scale && Shown.Weight == W.Weight && Shown.Muscle == W.Muscle && Shown.Beard == W.Beard
		&& Shown.Grey == W.Grey && Shown.CoatAmount == W.CoatAmount && Shown.Skin == W.Skin && Shown.Hair == W.Hair
		&& Shown.Shirt == W.Shirt && Shown.Trousers == W.Trousers && Shown.Scarf == W.Scarf && Shown.Waistcoat == W.Waistcoat;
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
	static const FName Shirt(TEXT("LookShirt")), Trousers(TEXT("LookTrousers")), Scarf(TEXT("LookScarf")), Waistcoat(TEXT("LookWaistcoat"));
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
			Mid->SetVectorParameterValue(Shirt, Shown.Shirt);
			Mid->SetVectorParameterValue(Trousers, Shown.Trousers);
			Mid->SetVectorParameterValue(Scarf, Shown.Scarf);
			Mid->SetVectorParameterValue(Waistcoat, Shown.Waistcoat);
		}
	}
	ApplyClothes(M);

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

void UPirateLookComponent::ApplyClothes(USkeletalMeshComponent* M)
{
	// Each piece is a material slot of its own (export_unreal.py's sections), in every LOD; shown or not by the look.
	struct FPiece
	{
		const TCHAR* Slot;
		bool bShow;
	};
	const FPirateLook& L = Target;
	const FPiece Pieces[] = {
		{ TEXT("Hat"), L.Headwear == 0 },
		{ TEXT("Bandana"), L.Headwear == 1 },
		{ TEXT("Bicorne"), L.Headwear == 2 },
		{ TEXT("Cap"), L.Headwear == 3 },
		{ TEXT("HairCap"), L.Headwear == 4 },
		{ TEXT("CoatSkirt"), L.CoatCut == 0 },
		{ TEXT("Epaulettes"), L.bEpaulettes },
		{ TEXT("Waistcoat"), L.bWaistcoat },
		{ TEXT("Neckerchief"), L.Neckwear == 0 },
		{ TEXT("Cravat"), L.Neckwear == 1 },
		{ TEXT("Sash"), L.bSash },
		{ TEXT("GloveL"), L.bGloves && !L.bHook },
		{ TEXT("GloveR"), L.bGloves },
		{ TEXT("BootCuffs"), L.Boots == 1 },
		{ TEXT("EyePatch"), L.HasEyePatch() },
		{ TEXT("Earring"), L.Earrings >= 1 },
		{ TEXT("EarringR"), L.Earrings >= 2 },
		{ TEXT("HandL"), !L.bHook },
		{ TEXT("Hook"), L.bHook },
	};
	int64 Want = 0;
	for (int32 i = 0; i < UE_ARRAY_COUNT(Pieces); ++i)
	{
		Want |= Pieces[i].bShow ? (int64(1) << i) : 0;
	}
	const FSkeletalMeshRenderData* RenderData = M->GetSkinnedAsset() ? M->GetSkinnedAsset()->GetResourceForRendering() : nullptr;
	if (Want == AppliedClothes || !RenderData)
	{
		return;
	}
	for (const FPiece& Piece : Pieces)
	{
		const int32 Slot = M->GetMaterialIndex(FName(Piece.Slot));
		if (Slot == INDEX_NONE)
		{
			continue; // (a mesh from before that piece was made)
		}
		for (int32 Lod = 0; Lod < RenderData->LODRenderData.Num(); ++Lod)
		{
			const TArray<FSkelMeshRenderSection>& Sections = RenderData->LODRenderData[Lod].RenderSections;
			for (int32 s = 0; s < Sections.Num(); ++s)
			{
				if (Sections[s].MaterialIndex == Slot)
				{
					M->ShowMaterialSection(Slot, s, Piece.bShow, Lod);
				}
			}
		}
	}
	AppliedClothes = Want;
}
