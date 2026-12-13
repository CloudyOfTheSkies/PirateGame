#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "PirateLook.generated.h"

class USkeletalMeshComponent;

/**
 * How the player's pirate looks, as chosen on the menu's Character page (kept in UOceanWorldSaveGame). The body
 * shapes are morph targets made in Blender (SourceArt/Pirate/Scripts/stage5_looks.py: Female, Heavy, Thin, Muscle,
 * Shave); height scales the whole mesh; the colours are parameters of his materials; clothes put on or taken off are
 * sections of the mesh shown or hidden (Hat, Bandana, Sash, and the coat's tails, CoatSkirt) (UPirateLookComponent).
 */
USTRUCT(BlueprintType)
struct INTROUNREALPROJECT_API FPirateLook
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	bool bFemale = false;

	/** 0..1; 0.5 is his own 1.80 m. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	float Height = 0.5f;

	/** 0 thin, 0.5 as he was made (a bit of a belly), 1 heavy. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	float Weight = 0.5f;

	/** 0..1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	float Muscle = 0.f;

	/** 0 clean shaven, a little: stubble, 1 his full beard. A woman has none (this is kept for if she is made a man). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	float Beard = 1.f;

	/** Which of the skin tones, hair colours and coat colours below. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	int32 Skin = 2;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	int32 Hair = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	int32 Coat = 0;

	/** Clothes. On the head: 0 a tricorn hat, 1 a headscarf. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	int32 Headwear = 0;

	/** 0 a long coat, 1 cut short (no tails). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	int32 CoatCut = 0;

	/** A sash round the waist. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	bool bSash = false;

	/** Which of the shirt, trouser and scarf colours below (the scarf's is the headscarf's and the sash's). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	int32 Shirt = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	int32 Trousers = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	int32 Scarf = 0;

	/** Mesh scale for Height: 0.86 to 1.14. */
	float GetScale() const { return 1.f + (FMath::Clamp(Height, 0.f, 1.f) - 0.5f) * 0.28f; }
	/** Height in metres without the hat. */
	float GetMetres() const { return 1.80f * GetScale(); }

	/** Clamps everything into range (a save from another version, say). */
	void Sanitize();
	/** A random pirate (keeps nothing of this one). */
	static FPirateLook Random(FRandomStream& Rand);

	bool operator==(const FPirateLook& O) const
	{
		return bFemale == O.bFemale && Height == O.Height && Weight == O.Weight && Muscle == O.Muscle && Beard == O.Beard && Skin == O.Skin && Hair == O.Hair
			&& Coat == O.Coat && Headwear == O.Headwear && CoatCut == O.CoatCut && bSash == O.bSash && Shirt == O.Shirt && Trousers == O.Trousers
			&& Scarf == O.Scarf;
	}
	bool operator!=(const FPirateLook& O) const { return !(*this == O); }

	// The choices, with a colour for the menu's swatches (sRGB, as shown) and a name.
	static int32 NumSkins();
	static int32 NumHairs();
	static int32 NumCoats();
	static FLinearColor SkinSwatch(int32 Index);
	static FLinearColor HairSwatch(int32 Index);
	static FLinearColor CoatSwatch(int32 Index);
	static FString SkinName(int32 Index);
	static FString HairName(int32 Index);
	static FString CoatName(int32 Index);
	static int32 NumShirts();
	static int32 NumTrousers();
	static int32 NumScarves();
	static FLinearColor ShirtSwatch(int32 Index);
	static FLinearColor TrousersSwatch(int32 Index);
	static FLinearColor ScarfSwatch(int32 Index);
	static FString ShirtName(int32 Index);
	static FString TrousersName(int32 Index);
	static FString ScarfName(int32 Index);
	/** "Tricorn hat", "Headscarf". */
	FString HeadwearName() const;
	/** "Long coat", "Short coat". */
	FString CoatCutName() const;
	/** "Thin", "Lean", "Sturdy", "Stout", "Heavy"... for the menu. */
	FString WeightName() const;
	FString BeardName() const;
};

/**
 * Puts an FPirateLook on a pirate mesh (SKM_OW_PirateBlender), easing from the old look to the new over a moment.
 */
UCLASS(ClassGroup = (OceanWorld))
class INTROUNREALPROJECT_API UPirateLookComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UPirateLookComponent();

	/** The mesh to dress (call once). */
	void Watch(USkeletalMeshComponent* InMesh);
	/** bInstant: no easing (when he first appears). */
	void SetLook(const FPirateLook& Look, bool bInstant = false);
	const FPirateLook& GetLook() const { return Target; }

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	// Material parameters it sets (on the mesh's own material instances):
	//   LookSkin  skin tint (rgb, times the baked skin), female (a)
	//   LookHair  hair tint (rgb, times the brown he was made with), beard (a)
	//   LookCoat  coat colour (rgb, linear), how much of it (a)
	//   LookExtra share of grey hairs (r)
	//   LookShirt, LookTrousers, LookScarf  their colour (rgb, linear), how much of it (a; 0: as made)

private:
	/** Everything as it is shown right now (eases towards Target). */
	struct FShown
	{
		float Female = 0.f, Scale = 1.f, Weight = 0.5f, Muscle = 0.f, Beard = 1.f, Grey = 0.14f, CoatAmount = 0.f;
		FLinearColor Skin = FLinearColor::White, Hair = FLinearColor::White, Coat = FLinearColor::Black;
		FLinearColor Shirt = FLinearColor(1.f, 1.f, 1.f, 0.f), Trousers = FLinearColor(1.f, 1.f, 1.f, 0.f), Scarf = FLinearColor(0.45f, 0.02f, 0.02f, 1.f);
	};
	static FShown Wanted(const FPirateLook& Look);
	void Apply();
	/** Shows the sections of the clothes Target wears, hides the others (at once: clothes don't fade). */
	void ApplyClothes(USkeletalMeshComponent* M);

	TWeakObjectPtr<USkeletalMeshComponent> Mesh;
	FPirateLook Target;
	FShown Shown;
	float AppliedCollision = -1.f;
	int32 AppliedClothes = -1;
	bool bSettled = false;
};
