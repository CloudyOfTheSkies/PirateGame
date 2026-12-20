#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OceanShips.generated.h"

class UProceduralMeshComponent;
class UMaterialInterface;

/**
 * The ships of the Golden Age of Piracy, with a model each: AProceduralOceanWorld puts them out on the sea round the
 * player (at anchor and under sail). They cannot be placed in a level.
 */
UENUM(BlueprintType)
enum class EOceanShipType : uint8
{
	Sloop,      // one mast, fore-and-aft rigged: fast and nimble, at home in the shallows
	Schooner,   // two masts, fore-and-aft rigged: a narrow hull under a big spread of sail
	Brigantine, // two masts: square sails on the foremast, a fore-and-aft mainsail
	Frigate,    // three masts, square rigged: big, fast for her size, and heavily gunned
	Galleon,    // three masts and a high stern: a great cargo ship, slow, the prize pirates hunt
	Rowboat,    // a little open boat, pulled with two pairs of oars: a fisherman's, or a ship's jolly boat
	Longboat,   // a big open boat with six oars a side and a lugsail: a ship's boat, or a fishing boat
	Count UMETA(Hidden)
};

/** How a mast is rigged. */
UENUM(BlueprintType)
enum class EOceanShipRig : uint8
{
	ForeAndAft, // a gaff mainsail along the ship (and the topsail over it)
	Square,     // square sails hung from yards across the ship
	Lateen,     // one big triangular sail on a long slanting yard (a galleon's mizzen)
};

/** One kind of ship: what she is like to sail and fight, and the shape of her model. */
USTRUCT(BlueprintType)
struct INTROUNREALPROJECT_API FOceanShipSpec
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ship") EOceanShipType Type = EOceanShipType::Sloop;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ship") FString Name;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ship") FString Description;

	// Sailing.
	/** Top speed with a good wind on the quarter (knots). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sailing") float TopSpeedKnots = 10.f;
	/** How quickly she comes round (degrees a second at speed). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sailing") float TurnDegPerSec = 6.f;
	/** How close to the wind she sails (degrees off it): fore-and-aft rigs point higher than square rigs. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sailing") float ClosestToWindDeg = 55.f;

	// Fighting and carrying.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ship") int32 Cannons = 8;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ship") int32 Crew = 50;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ship") int32 CargoTons = 100;
	/** How much battering she takes before she sinks. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ship") int32 Hull = 100;

	// The model (metres).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") float LengthM = 20.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") float BeamM = 6.f;
	/** Below the waterline. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") float DraftM = 2.5f;
	/** Deck above the waterline (amidships). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") float FreeboardM = 1.8f;
	/** Masts, bow to stern: where each stands (0 stern .. 1 bow), its height, and its rig. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") TArray<float> MastAt;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") TArray<float> MastHeightM;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") TArray<EOceanShipRig> MastRig;
	/** A raised deck at the stern (a galleon's castle), as a share of her length (0 = none), and its height (m). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") float SternCastle = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") float SternCastleM = 0.f;
	/** A raised deck at the bow. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") float Forecastle = 0.f;
	/** Guns along each side in each row (a cannon on its carriage behind every port). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") int32 GunPortsPerSide = 0;
	/** Covered gun decks below the main deck, a row of guns on each (0: one row of guns on the open main deck). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") int32 GunDecks = 0;
	/** Bunks on the berth deck below the guns, three high along both sides (0: none; the crew sleep where they can). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ship") int32 Bunks = 0;
	/** Hull paint above the waterline (sRGB). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") FLinearColor HullColor = FLinearColor(0.16f, 0.09f, 0.05f);
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") FLinearColor StripeColor = FLinearColor(0.55f, 0.42f, 0.12f);
};

namespace OceanShips
{
	/** The spec of a kind of ship. */
	INTROUNREALPROJECT_API const FOceanShipSpec& Spec(EOceanShipType Type);
	/** All of them, sloop to galleon, then the open boats. */
	INTROUNREALPROJECT_API const TArray<FOceanShipSpec>& All();
	/** An open boat (no deck: thwarts, oars and floorboards), not a ship. */
	inline bool IsOpenBoat(EOceanShipType Type) { return Type == EOceanShipType::Rowboat || Type == EOceanShipType::Longboat; }
	/** The boats a ship carries on her deck (between her masts, on chocks), the biggest first. */
	INTROUNREALPROJECT_API void DeckBoats(EOceanShipType Type, TArray<EOceanShipType>& Out);
}

/**
 * A ship: her hull, decks, masts, yards and sails, built from her spec when she is made. Not in the game yet: see
 * EOceanShipType. The waterline is at the actor's origin, the bow along +X.
 */
UCLASS(NotPlaceable)
class INTROUNREALPROJECT_API AOceanShip : public AActor
{
	GENERATED_BODY()

public:
	AOceanShip();

	/** Makes her this kind of ship (builds the model again), under sail or with her sails furled (moored, or at anchor). */
	UFUNCTION(BlueprintCallable, Category = "Ship")
	void SetShipType(EOceanShipType InType, bool bInFurled = false);
	EOceanShipType GetShipType() const { return Type; }
	/** Shows her with the starboard side cut away (builds the model again). */
	void SetCutaway(bool bInCutaway);
	/** Bunks the model has room for and holds (her spec's, unless the berth deck is too small). */
	int32 GetBunksBuilt() const { return BunksBuilt; }
	/** Places (world) just over her deck to put someone climbing aboard, the best first. */
	void GetBoardingSpots(TArray<FVector>& Out) const;
	const FOceanShipSpec& GetSpec() const { return OceanShips::Spec(Type); }

	virtual void OnConstruction(const FTransform& Transform) override;

protected:
	UPROPERTY(EditAnywhere, Category = "Ship")
	EOceanShipType Type = EOceanShipType::Sloop;

	/** Leaves out the starboard side above the hold, to show the decks, guns and bunks inside. */
	UPROPERTY(EditAnywhere, Category = "Ship")
	bool bCutaway = false;

	/** Her sails rolled up on their yards and booms, and a merchant's red ensign in place of the black flag. */
	UPROPERTY(EditAnywhere, Category = "Ship")
	bool bFurled = false;

	UPROPERTY(VisibleAnywhere, Category = "Ship")
	TObjectPtr<UProceduralMeshComponent> Model;

	/** A plain material with a "Color" parameter (the engine's basic shape material), painted per part. */
	UPROPERTY(EditAnywhere, Category = "Ship")
	TObjectPtr<UMaterialInterface> PaintMaterial;

private:
	void BuildModel();
	int32 BunksBuilt = 0;
};
