#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "OceanTreasure.generated.h"

class FProcWorldGenerator;
class UStaticMesh;
class UStaticMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;

/** A chest buried on an island near the equator. */
struct FOceanTreasureSite
{
	FIntPoint Cell = FIntPoint::ZeroValue;
	FVector Location = FVector::ZeroVector; // on the ground, cm
	float Yaw = 0.f;                         // which way its X (and the chest) lies
	int32 Gold = 0;                          // doubloons in it
};

/**
 * Buried treasure. The world is cut into squares 2.5 km across; most squares within BandDeg of the equator that hold an
 * island get one chest, buried in the sand of a beach or a desert island (flat, dry and above the waves), the same
 * every time the world is played. An X of red-painted driftwood marks each spot; hold E on it to dig.
 */
namespace OceanTreasure
{
	/** The squares (cm); at most one chest in each. */
	constexpr double CellCm = 250000.0;
	/** Treasure lies on the islands within this many degrees of the equator. */
	constexpr double BandDeg = 15.0;
	/** How close (cm, across the ground) the player has to stand to dig it up. */
	constexpr double DigReachCm = 280.0;
	/** Seconds of digging (E held) to get it out. */
	constexpr float DigSeconds = 2.5f;

	INTROUNREALPROJECT_API FIntPoint CellOf(const FVector& Location);
	/** The chest in a square, if it has one. */
	INTROUNREALPROJECT_API bool SiteInCell(const FProcWorldGenerator& Gen, const FIntPoint& Cell, FOceanTreasureSite& Out);
	/** The chests within RadiusCm of Center (cm). */
	INTROUNREALPROJECT_API void SitesNear(const FProcWorldGenerator& Gen, const FVector2D& Center, double RadiusCm, TArray<FOceanTreasureSite>& Out);
	/**
	 * The chest nearest From, looking first where the band of treasure islands is nearest (straight towards the
	 * equator from outside it), out to MaxRings squares round there. Slow (a moment): for the /treasure command.
	 */
	INTROUNREALPROJECT_API bool FindNearest(const FProcWorldGenerator& Gen, const FVector& From, FOceanTreasureSite& Out, int32 MaxRings = 60);
}

/**
 * The treasure hunt in a world: the X marks near the player, digging, and what has been dug up (kept with the world's
 * save by AProceduralOceanWorld). Dug-up chests stay where they were found, open and empty.
 */
UCLASS(ClassGroup = (OceanWorld))
class INTROUNREALPROJECT_API UOceanTreasureHunt : public UActorComponent
{
	GENERATED_BODY()

public:
	UOceanTreasureHunt();

	/** What was dug up in this world before (where, cm) and the gold the player has. */
	void SetProgress(const TArray<FVector>& InFound, int32 InGold);
	const TArray<FVector>& GetFound() const { return Found; }
	int32 GetGold() const { return Gold; }

	/**
	 * Every frame while playing: the X marks (and dug-up chests) round Feet (the player's feet, cm), and digging while
	 * the dig key is held on a mark. bOnFoot: walking on the ground (not swimming or flying).
	 */
	void UpdateHunt(const FProcWorldGenerator& Gen, const FVector& Feet, bool bOnFoot, bool bDigHeld, bool bDigPressed, float DeltaSeconds);

	/** Removes the marks (a new world, or the end of play). */
	void ClearMarks();

	UPROPERTY(EditAnywhere, Category = "Treasure")
	TObjectPtr<UStaticMesh> CubeMesh;
	UPROPERTY(EditAnywhere, Category = "Treasure")
	TObjectPtr<UStaticMesh> CylinderMesh;
	/** A plain material with a "Color" parameter (the engine's basic shape material). */
	UPROPERTY(EditAnywhere, Category = "Treasure")
	TObjectPtr<UMaterialInterface> ShapeMaterial;

private:
	struct FMark
	{
		FOceanTreasureSite Site;
		bool bDug = false;
		TArray<UStaticMeshComponent*> Parts;
	};
	bool IsFound(const FIntPoint& Cell) const;
	void BuildMark(FMark& Mark);
	void FreeMark(FMark& Mark);
	UStaticMeshComponent* AddPart(UStaticMesh* Mesh, UMaterialInstanceDynamic* Paint, const FTransform& T);
	UMaterialInstanceDynamic* Paint(const FLinearColor& Color);

	TArray<FVector> Found;
	TSet<FIntPoint> FoundCells;
	int32 Gold = 0;

	TMap<FIntPoint, FMark> Marks;
	FVector LastScan = FVector(1e30);
	double LastScanTime = -1e9;
	FIntPoint DiggingCell = FIntPoint(MAX_int32, MAX_int32);
	float DigProgress = 0.f;
	double LastHintTime = -1e9;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> PartComponents;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> Paints;
	TMap<uint32, UMaterialInstanceDynamic*> PaintByColor;
};
