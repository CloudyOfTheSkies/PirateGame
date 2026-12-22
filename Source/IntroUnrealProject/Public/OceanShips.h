#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OceanShips.generated.h"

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
	/** A raised deck at the stern (the quarterdeck), as a share of her length (0 = none), and how far it stands above the waist (m). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") float SternCastle = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") float SternCastleM = 0.f;
	/** A poop deck over the after end of the quarterdeck (a galleon's), its share of her length and its height over the quarterdeck (m). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") float PoopDeck = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") float PoopM = 0.f;
	/** A raised deck at the bow (the forecastle), its share of her length and its height over the waist (m). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") float Forecastle = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Model") float ForecastleM = 0.f;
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

/** What the helmsman (the player, or the world's captains) asks of her. */
struct FOceanShipOrders
{
	/** The helm: -1 hard over to port .. +1 hard over to starboard (she turns that way). */
	float Helm = 0.f;
	/** How much sail: 0 furled, 1 half (topsails, reefed), 2 everything. */
	uint8 Sail = 2;
	/** Her anchor down: she stops and swings head to wind round it. */
	bool bAnchor = false;
};

/**
 * A ship: her hull, decks, masts, yards and sails, as the static meshes the asset step -Ships made (see
 * OceanShipModels.h), loaded by path. She rides the waves under her (heave, pitch and roll, with her own weight and
 * damping, and heeling to the wind in her sails), trims her sails to the wind, and either is held where her owner puts
 * her (Drive: at anchor, moored, sailed by the world's captains) or sails herself (the wind, her helm: see
 * OceanSailing.cpp). The waterline is at the actor's origin, the bow along +X. Not placeable in a level.
 */
UCLASS(NotPlaceable)
class INTROUNREALPROJECT_API AOceanShip : public AActor
{
	GENERATED_BODY()

public:
	AOceanShip();

	/** Makes her this kind of ship, under sail or with her sails furled (moored, or at anchor). */
	UFUNCTION(BlueprintCallable, Category = "Ship")
	void SetShipType(EOceanShipType InType, bool bInFurled = false);
	EOceanShipType GetShipType() const { return Type; }
	/** Places (world) just over her deck to put someone climbing aboard, the best first. */
	void GetBoardingSpots(TArray<FVector>& Out) const;
	const FOceanShipSpec& GetSpec() const { return OceanShips::Spec(Type); }
	/** Her meshes were found (the asset step -Ships has been run). */
	bool HasModel() const { return bHasModel; }

	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void Tick(float DeltaSeconds) override;

	// --- On the sea (OceanSailing.cpp) ---
	/** Held here, heading this way and leaning over Heel degrees, by her owner; riding the waves (bWaves) or only the tide. */
	void Drive(const FVector& At, double InYaw, double InHeel, const class UOceanWeather* InWeather, bool bInWaves);
	/** Sailing herself from where she is: the wind in her sails and her helm (Orders). */
	void StartSailing(const class UOceanWeather* InWeather);
	bool IsSailing() const { return bSailing; }
	FOceanShipOrders& GetOrders() { return Orders; }
	const FOceanShipOrders& GetOrders() const { return Orders; }
	/** Something ahead she cannot sail through (land under her bow, a pier): she stops and backs off. */
	void SetBlocked(bool bInBlocked) { bBlocked = bInBlocked; }
	bool IsBlocked() const { return bBlocked; }
	/** Brought alongside: glides to this spot and heading and lies there (cleared by StartSailing). */
	void BringAlongside(const FVector& At, double InYaw);
	bool IsAlongside() const { return bAlongside; }
	/** The bottom under her (world Z): in water too shallow she sits on it (moored in the shallows at low water). */
	void SetRestingFloor(double FloorZ) { RestFloorZ = FloorZ; }
	/** Her speed through the water (cm/s, ahead), heading (degrees), and turning (degrees a second). */
	double GetSpeed() const { return Speed; }
	double GetHeading() const { return Yaw; }
	double GetTurnRate() const { return YawRate; }
	/** Her sails as they are set now (0 furled, 1 half, 2 full). */
	uint8 GetSailSet() const { return SailNow; }
	/** The helmsman's place (local to her: on the deck behind the wheel, or by the tiller, facing forward). */
	FVector GetHelmSpot() const;
	/** The wind she feels (m/s) and where it comes from, off her bow (degrees, + from starboard). */
	double GetWindSpeed() const { return WindNow; }
	double GetWindOffBow() const { return WindOffBow; }
	/** Windows and lanterns lit (0 by day .. 1 at night), for every ship. */
	static void SetNight(float Night);

protected:
	UPROPERTY(EditAnywhere, Category = "Ship")
	EOceanShipType Type = EOceanShipType::Sloop;

	/** Her sails rolled up on their yards and booms, and a merchant's red ensign in place of the black flag. */
	UPROPERTY(EditAnywhere, Category = "Ship")
	bool bFurled = false;

	/** The hull, decks, guns, masts and standing rigging, with the collision for the decks, rails and sides. */
	UPROPERTY(VisibleAnywhere, Category = "Ship")
	TObjectPtr<class UStaticMeshComponent> Hull;
	/** The yards and sails of each mast, turned about it to the wind. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UStaticMeshComponent>> Rigs;
	UPROPERTY(Transient)
	TObjectPtr<class UStaticMeshComponent> Headsails;
	UPROPERTY(Transient)
	TObjectPtr<class UStaticMeshComponent> Flag;
	UPROPERTY(Transient)
	TObjectPtr<class UStaticMeshComponent> Wheel;
	/** Every sail setting's meshes, held so that setting more or less sail never waits on a load: furled, half, full; each the rigs, then the headsails. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UStaticMesh>> SailMeshes;

private:
	void BuildModel();
	/** Shows the sails as set (Sail: 0..2), and remembers it. */
	void ShowSails(uint8 Sail);
	/** The parts that move with the wind and the helm: the sails trimmed, the headsails to leeward, the flag, the wheel. */
	void UpdateRigging(float DeltaSeconds);
	/** Up and down and over with the waves under her (and on the bottom if it is too shallow). */
	void UpdateFloat(float DeltaSeconds);
	/** Her way through the water and her heading (sailing herself). */
	void UpdateSailing(float DeltaSeconds);

	bool bHasModel = false;
	TWeakObjectPtr<const class UOceanWeather> Weather;
	FOceanShipOrders Orders;
	uint8 SailNow = 255;
	bool bSailing = false, bBlocked = false, bAlongside = false, bWaves = true, bPlaced = false;
	// Where she is (world XY), her heading, speed and turning.
	FVector2D Pos = FVector2D::ZeroVector, PrevPos = FVector2D::ZeroVector;
	double Yaw = 0.0, PrevYaw = 0.0, Speed = 0.0, YawRate = 0.0, Heel = 0.0;
	/** How far off the camera is (cm): far off she is moved a few times a second, and rides only the tide. */
	double CamDist = 0.0;
	bool bSettled = false;
	FVector2D AlongsideAt = FVector2D::ZeroVector;
	double AlongsideYaw = 0.0;
	FVector2D AnchorAt = FVector2D::ZeroVector;
	bool bAnchorDown = false;
	// Riding the waves: heave (cm), pitch and roll (degrees) and how fast each is changing.
	double Heave = 0.0, HeaveV = 0.0, Pitch = 0.0, PitchV = 0.0, Roll = 0.0, RollV = 0.0;
	double RestFloorZ = -1e9;
	double WaveTime = 0.0;
	// The wind and the trim.
	double WindNow = 0.0, WindOffBow = 180.0, WindHeel = 0.0;
	double TrimSign = 1.0;
	TArray<double> RigAngle;
	double HeadMirror = 1.0, FlagYaw = 0.0, WheelAngle = 0.0;
	double TickAccum = 0.0;
};
