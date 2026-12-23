#pragma once

#include "CoreMinimal.h"
#include "ProcPlantMeshes.h"

class FProcWorldGenerator;

/**
 * The shipwrecks (early 1700s and before): broken versions of the ships' own hulls (OceanShipModels.h), with their
 * spilled cargo (barrels, cannons, chests, a galleon's gold), lying on beaches, on the reefs and rocks off the coasts, on
 * the sea floor and down in deep water. The hulls and the loose things are static meshes (Nanite) built by the asset step -Ships into
 * /Game/OceanWorld/Meshes/Wrecks, with simple collision only on what is left of her planking, decks and keel, so a
 * diver can swim in through the holes. The world (AProceduralOceanWorld::UpdateShipwrecks) puts them out round the
 * player, loading them by path; where they are comes from the world's seed.
 */
namespace OceanWrecks
{
	enum class EKind : uint8
	{
		SloopOnSide,      // a sloop on her beam ends, her mast broken off, holes stove in her bottom
		BrigantineBroken, // a brigantine broken in two: her bow and her stern lying apart, the hold spilled between them
		FrigateHulk,      // a frigate sunk upright, her upper works gone, her guns spilled round her
		GalleonStern,     // the high stern of a galleon, heeled over, her treasure chests burst open
		SchoonerRibs,     // a schooner's bare ribs and keel on a beach
		SchoonerDeep,     // a schooner whole on the bottom in deep water, her masts broken, a hole in her side
		LongboatCapsized, // a longboat upside down
		RowboatBeached,   // a rowing boat half buried in the sand
		Count
	};

	/** Where the wreck can lie: on a beach, on a reef or rocks off the coast, on the sea floor, or in deep water. */
	enum class EPlace : uint8 { Beach, Reef, Floor, Deep };

	const TCHAR* KindName(EKind Kind);
	/** "SM_OW_Wreck_SloopOnSide" and so on, and its path ("/Game/OceanWorld/Meshes/Wrecks/Name.Name"). */
	FString MeshName(EKind Kind);
	FString MeshPath(EKind Kind);
	extern const TCHAR* MeshDir;

	/** The model of a wreck: its origin on the sea floor (or the sand) under her middle; what lies below Z = 0 is buried. */
	FProcModel Build(EKind Kind);

	struct FSite
	{
		FIntPoint Cell;
		EKind Kind = EKind::SloopOnSide;
		EPlace Place = EPlace::Floor;
		FVector Location = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;
		float Scale = 1.f;
	};
	/** What lies loose round a wreck, each its own mesh, so that it can lie on the ground where it is. */
	enum class ELoose : uint8 { Barrel, Gun, Chest, ChestOpen, Mast, Count };
	struct FLoose
	{
		ELoose What = ELoose::Barrel;
		/** Where (cm, in the wreck's frame); a mast lies from A to B. */
		FVector2D A = FVector2D::ZeroVector, B = FVector2D::ZeroVector;
		FRotator Rot = FRotator::ZeroRotator;
		/** Its size, times its mesh's; and its origin's height above the ground (cm). */
		double Size = 1.0, Lift = 0.0;
	};
	/** "SM_OW_Wreck_Barrel" and so on, its path, and its model. */
	FString LooseMeshName(ELoose What);
	FString LooseMeshPath(ELoose What);
	FProcModel BuildLoose(ELoose What);
	/** The loose things of a kind of wreck, and where one of them lies in the world (on the ground there). */
	const TArray<FLoose>& LooseOf(EKind Kind);
	FTransform PlaceLoose(const FProcWorldGenerator& Gen, const FSite& Site, const FLoose& L);

	/** The wreck in a 700 m square, if it has one (the same every time for the same seed). */
	bool GetSiteInCell(const FProcWorldGenerator& Gen, const FIntPoint& Cell, FSite& Out);
	/** The wrecks in this box (world cm). */
	void GetSites(const FProcWorldGenerator& Gen, const FVector2D& Min, const FVector2D& Max, TArray<FSite>& Out);
	double CellSizeCm();
}
