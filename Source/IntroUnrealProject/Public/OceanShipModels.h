#pragma once

#include "CoreMinimal.h"
#include "OceanShips.h"
#include "ProcPlantMeshes.h"

/**
 * The ships' models, early-1700s style: carvel-planked hulls with wales, gun ports and their lids, channels and deadeyes,
 * shrouds and ratlines, stays, tops and caps, yards, bowsprit and jib-boom, stern galleries, a wheel (a tiller on the
 * boats), capstan, hatches and the boats on deck. Each ship is drawn with a few static meshes (Nanite), built by the asset
 * step -Ships (OceanShipAssets.cpp) into /Game/OceanWorld/Meshes/Ships:
 *  - the hull: everything that does not move (hull, decks, guns, masts, standing rigging), with simple collision for the
 *    decks, the rails and the hull, to walk on and to swim against;
 *  - a rig for each mast: its yards (or boom and gaff) and sails, turned about the mast to trim the sails to the wind, in
 *    three settings (furled, half: the topsails or a reefed mainsail, full);
 *  - the headsails out on the bowsprit, in the same three settings (drawn for a wind from starboard: mirrored for one
 *    from port);
 *  - the flag (the black flag at the masthead, or a merchant's red ensign at the stern) and the wheel (or the tiller).
 * All faces are drawn by the buildings' material (M_OW_Buildings): the vertex colour is the colour and its alpha says
 * what the face is made of (planks, timber, iron, canvas, glass, a lantern's flame), UV0 runs in metres along the face.
 * The waterline is at Z = 0, the bow along +X, the middle of her length at X = 0. Units: centimetres.
 */
namespace OceanShipModels
{
	/** How much sail is set. */
	enum class ESailSet : uint8
	{
		Furled, // all rolled up on the yards and booms (in harbour, at anchor)
		Half,   // the topsails only (square rig), a reefed mainsail (fore-and-aft)
		Full,   // everything set
		Count
	};
	INTROUNREALPROJECT_API const TCHAR* SailSetName(ESailSet S);

	/** The shape of a hull: everything that is worked out from her spec (see FOceanShipSpec). */
	struct INTROUNREALPROJECT_API FHull
	{
		explicit FHull(EOceanShipType InType);

		EOceanShipType Type;
		const FOceanShipSpec& S;
		double L = 0.0, B = 0.0, D = 0.0, F = 0.0; // length, beam, draft, freeboard (cm)
		bool bBoat = false;
		/** The raised decks: the quarterdeck from the stern to QuarterT (0: none), QuarterH above the waist; the poop over it, to PoopT; the forecastle from ForeT to the bow. */
		double QuarterT = 0.0, QuarterH = 0.0, PoopT = 0.0, PoopH = 0.0, ForeT = 1.0, ForeH = 0.0;
		/** The bulwarks: how high the rail stands above the deck. */
		double Bulwark = 100.0;
		/** How much the sides lean in above the widest point (a share of the half-beam). */
		double Tumble = 0.0;
		/** Where the hull is widest (above the waterline). */
		double MaxBeamZ = 0.0;

		double X(double T) const { return -L * 0.5 + T * L; }
		double TOf(double Xcm) const { return (Xcm + L * 0.5) / L; }
		/** Half her breadth at the widest point of a station (0 stern .. 1 bow). */
		double HalfWidth(double T) const;
		/** The keel's underside at a station (the stem curving up at the bow). */
		double Keel(double T) const;
		/** The top of the side (the rail) at a station: the sheer, and up over the castles. */
		double Top(double T) const;
		/** The top of the side in the waist, without the castles. */
		double TopMain(double T) const;
		/** The deck one walks on at a station (the waist, the quarterdeck, the poop or the forecastle). */
		double DeckZ(double T) const;
		/** Half the breadth of the hull's outside at a station and a height (0 below the keel). */
		double HalfAtZ(double T, double Z) const;
		/** A point of the outside of the hull: station T, height Z, the starboard (+1) or port (-1) side. */
		FVector At(double T, double Z, double Side) const { return FVector(X(T), Side * HalfAtZ(T, Z), Z); }
		/** The stations the deck steps up or down at (the castles' fronts), in order. */
		void Steps(TArray<double>& Out) const;
	};

	/** What the game needs to know of a model (local to the ship, cm). */
	struct INTROUNREALPROJECT_API FLayout
	{
		/** Each mast's foot on the deck (the rig turns about it), and how far up it goes. */
		TArray<FVector> MastFoot;
		TArray<double> MastHeight;
		/** Square-rigged (yards across the ship, braced round) or fore-and-aft (a boom that swings out). */
		TArray<bool> MastSquare;
		/** The helmsman's place, on the deck behind the wheel (or by the tiller), facing forward. */
		FVector Helm = FVector::ZeroVector;
		/** The wheel's hub (its axle along X) and its size (1: the 62 cm wheel), or the tiller's pivot and length. */
		FVector Wheel = FVector::ZeroVector;
		double WheelScale = 1.0;
		bool bTiller = false;
		/** Where the flags fly from: the black flag at the masthead, the ensign at the stern. */
		FVector Masthead = FVector::ZeroVector;
		FVector EnsignStaff = FVector::ZeroVector;
		double FlagScale = 1.0;
		/** Each rig (the yards and sails of one mast, or its topsail): the mast it is on, square (braced round) or fore-and-aft (swung out to leeward, mirrored for a wind from port), and the point it turns about (its mast's foot). */
		TArray<int32> RigMast;
		TArray<bool> RigSquare;
		TArray<FVector> RigFoot;
		/** How many rigs (masts with yards or a boom) and whether there are headsails. */
		int32 NumRigs = 0;
		bool bHeadsails = false;
	};
	INTROUNREALPROJECT_API const FLayout& Layout(EOceanShipType Type);

	/** The models (see the top of this file). Rig and headsails come in the mast's frame (its foot at the origin) and the hull's. */
	INTROUNREALPROJECT_API FProcModel BuildHull(EOceanShipType Type);
	INTROUNREALPROJECT_API FProcModel BuildRig(EOceanShipType Type, int32 Rig, ESailSet Sails);
	INTROUNREALPROJECT_API FProcModel BuildHeadsails(EOceanShipType Type, ESailSet Sails);
	/** A flag 1 m long: its hoist on the staff at the origin, flying out along -X (bPirate: the black flag, else a red ensign). */
	INTROUNREALPROJECT_API FProcModel BuildFlag(bool bPirate);
	/** The 62 cm wheel: its hub at the origin, its axle along X. */
	INTROUNREALPROJECT_API FProcModel BuildWheel();
	/** A tiller 1 m long from the rudder head at the origin forward along +X. */
	INTROUNREALPROJECT_API FProcModel BuildTiller();

	/** Asset names (the folder is MeshDir). */
	INTROUNREALPROJECT_API extern const TCHAR* MeshDir;
	INTROUNREALPROJECT_API FString HullName(EOceanShipType Type);
	INTROUNREALPROJECT_API FString RigName(EOceanShipType Type, int32 Rig, ESailSet Sails);
	INTROUNREALPROJECT_API FString HeadsailsName(EOceanShipType Type, ESailSet Sails);
	INTROUNREALPROJECT_API FString FlagName(bool bPirate);
	INTROUNREALPROJECT_API FString WheelName();
	INTROUNREALPROJECT_API FString TillerName();
	/** "/Game/OceanWorld/Meshes/Ships/Name.Name". */
	INTROUNREALPROJECT_API FString MeshPath(const FString& Name);

	/**
	 * The parts of the model the wrecks are made from (OceanWrecks.cpp): the hull's planking between two heights, with
	 * holes where Keep says no (by station and height), and the frames inside them; a cannon; a barrel; a chest.
	 */
	namespace Kit
	{
		/** A colour for a face of that kind (the alpha the buildings' material reads). */
		enum class ESurf : uint8 { Planks = 3, Timber = 4, Glass = 8, Iron = 9, Cloth = 10, Fire = 11 };
		INTROUNREALPROJECT_API FColor Col(uint8 R, uint8 G, uint8 B, ESurf S);
		INTROUNREALPROJECT_API void Planking(FProcModel& M, const FHull& H, const FTransform& Xf, double T0, double T1, const FColor& Col,
			TFunctionRef<bool(double T, double Z, double Side)> Keep, bool bInside);
		INTROUNREALPROJECT_API void Frames(FProcModel& M, const FHull& H, const FTransform& Xf, double T0, double T1, double Spacing, const FColor& Col,
			TFunctionRef<bool(double T)> Keep);
		INTROUNREALPROJECT_API void Cannon(FProcModel& M, const FTransform& Xf, double Length, const FColor& Iron, bool bCarriage);
		INTROUNREALPROJECT_API void Barrel(FProcModel& M, const FTransform& Xf, double Height, const FColor& Wood);
		INTROUNREALPROJECT_API void Chest(FProcModel& M, const FTransform& Xf, double Size, const FColor& Wood, bool bOpen);
		INTROUNREALPROJECT_API void Spar(FProcModel& M, const FVector& A, const FVector& B, double RA, double RB, int32 Sides, const FColor& Col, bool bCaps = false);
		INTROUNREALPROJECT_API void Box(FProcModel& M, const FTransform& Xf, const FVector& Extent, const FColor& Col);
		/** A solid box for the collision (in the model's frame). */
		INTROUNREALPROJECT_API void CollideBox(FProcModel& M, const FTransform& Xf, const FVector& Extent);
	}
}
