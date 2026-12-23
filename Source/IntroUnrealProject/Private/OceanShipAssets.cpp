// The asset step -Ships: the ships' models (OceanShipModels.cpp) and the wrecks (OceanWrecks.cpp) as static meshes.

#include "OceanWorldAssetBuilder.h"

#if WITH_EDITOR

#include "OceanShipModels.h"
#include "OceanWrecks.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshAttributes.h"
#include "MeshDescription.h"
#include "PhysicsEngine/BodySetup.h"
#include "Materials/MaterialInterface.h"

DEFINE_LOG_CATEGORY_STATIC(LogOceanShipBuild, Log, All);

namespace
{
	/** Loads the mesh if it already exists (so references to it stay valid), else creates it. */
	UStaticMesh* CreateOrLoadMesh(const FString& PackageName)
	{
		const FString AssetName = FPackageName::GetLongPackageAssetName(PackageName);
		if (FPackageName::DoesPackageExist(PackageName))
		{
			if (UStaticMesh* Existing = LoadObject<UStaticMesh>(nullptr, *(PackageName + TEXT(".") + AssetName)))
			{
				return Existing;
			}
		}
		UPackage* Package = CreatePackage(*PackageName);
		UStaticMesh* Obj = NewObject<UStaticMesh>(Package, UStaticMesh::StaticClass(), *AssetName, RF_Public | RF_Standalone | RF_Transactional);
		FAssetRegistryModule::AssetCreated(Obj);
		return Obj;
	}

	bool SaveMesh(UObject* Asset)
	{
		UPackage* Package = Asset->GetOutermost();
		Package->MarkPackageDirty();
		const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.Error = GLog;
		const bool bOk = UPackage::SavePackage(Package, Asset, *File, Args);
		if (!bOk)
		{
			UE_LOG(LogOceanShipBuild, Error, TEXT("FAILED to save %s"), *File);
		}
		return bOk;
	}

	/**
	 * One static mesh from a model: Nanite, every section drawn by the one material, and simple collision only (the
	 * model's boxes, capsules and convex hulls; the triangles themselves never collide, so a diver swims through a
	 * wreck's holes and the sails and rigging are walk-through).
	 */
	bool MakeShipMesh(const FString& Dir, const FString& Name, const FProcModel& Model, UMaterialInterface* Material, int64& Triangles)
	{
		if (Model.NumTriangles() == 0)
		{
			UE_LOG(LogOceanShipBuild, Warning, TEXT("Mesh %s has no triangles: skipped"), *Name);
			return true;
		}
		UStaticMesh* SM = CreateOrLoadMesh(Dir / Name);
		SM->PreEditChange(nullptr);

		FMeshDescription MD;
		FStaticMeshAttributes Attr(MD);
		Attr.Register();
		TVertexAttributesRef<FVector3f> Positions = Attr.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector3f> Normals = Attr.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector2f> UVs = Attr.GetVertexInstanceUVs();
		TVertexInstanceAttributesRef<FVector4f> Colors = Attr.GetVertexInstanceColors();
		TPolygonGroupAttributesRef<FName> SlotNames = Attr.GetPolygonGroupMaterialSlotNames();
		UVs.SetNumChannels(1);

		// All the sections go into one group: they share the material.
		const FName Slot(TEXT("Slot0"));
		const FPolygonGroupID Group = MD.CreatePolygonGroup();
		SlotNames[Group] = Slot;
		TArray<FStaticMaterial> StaticMaterials;
		StaticMaterials.Add(FStaticMaterial(Material, Slot, Slot));

		for (const FProcModelSection& Sec : Model.Sections)
		{
			if (Sec.Indices.Num() == 0)
			{
				continue;
			}
			TArray<FVertexInstanceID> Instances;
			Instances.SetNum(Sec.Positions.Num());
			for (int32 v = 0; v < Sec.Positions.Num(); ++v)
			{
				const FVertexID V = MD.CreateVertex();
				Positions[V] = Sec.Positions[v];
				const FVertexInstanceID I = MD.CreateVertexInstance(V);
				Normals[I] = Sec.Normals.IsValidIndex(v) ? Sec.Normals[v] : FVector3f::UpVector;
				UVs.Set(I, 0, Sec.UVs.IsValidIndex(v) ? Sec.UVs[v] : FVector2f::ZeroVector);
				// The builders store sRGB colours; the mesh builder re-encodes this linear value to the same bytes.
				Colors[I] = FVector4f(FLinearColor::FromSRGBColor(Sec.Colors.IsValidIndex(v) ? Sec.Colors[v] : FColor::White));
				Instances[v] = I;
			}
			for (int32 t = 0; t + 2 < Sec.Indices.Num(); t += 3)
			{
				const int32 A = Sec.Indices[t], B = Sec.Indices[t + 1], C = Sec.Indices[t + 2];
				if (A == B || B == C || A == C)
				{
					continue;
				}
				const FVertexInstanceID Tri[3] = { Instances[A], Instances[B], Instances[C] };
				MD.CreateTriangle(Group, MakeArrayView(Tri, 3));
			}
		}

		SM->SetStaticMaterials(StaticMaterials);
		SM->SetNumSourceModels(1);
		FStaticMeshSourceModel& Src = SM->GetSourceModel(0);
		Src.BuildSettings.bRecomputeNormals = false;
		Src.BuildSettings.bRecomputeTangents = true;
		Src.BuildSettings.bUseMikkTSpace = true;
		Src.BuildSettings.bGenerateLightmapUVs = false;
		Src.BuildSettings.bRemoveDegenerates = true;
		Src.BuildSettings.DistanceFieldResolutionScale = 1.f;
		SM->CreateMeshDescription(0, MoveTemp(MD));
		SM->CommitMeshDescription(0);

		FMeshNaniteSettings Nanite = SM->GetNaniteSettings();
		Nanite.bEnabled = true;
		// Ropes and spars are thin: keep their area as they shrink with distance.
		Nanite.ShapePreservation = ENaniteShapePreservation::PreserveArea;
		SM->SetNaniteSettings(Nanite);
		SM->SetLightMapCoordinateIndex(0);
		SM->SetCustomizedCollision(true);

		SM->Build(true);

		SM->CreateBodySetup();
		UBodySetup* Body = SM->GetBodySetup();
		Body->RemoveSimpleCollision();
		for (const FProcModel::FCapsule& Cap : Model.Capsules)
		{
			FKSphylElem E(Cap.Radius, Cap.Length);
			E.Center = Cap.Center;
			E.Rotation = Cap.Rotation;
			Body->AggGeom.SphylElems.Add(E);
		}
		for (const FBox& Box : Model.Boxes)
		{
			FKBoxElem E(Box.GetSize().X, Box.GetSize().Y, Box.GetSize().Z);
			E.Center = Box.GetCenter();
			Body->AggGeom.BoxElems.Add(E);
		}
		for (const TArray<FVector>& Points : Model.ConvexHulls)
		{
			if (Points.Num() < 4)
			{
				continue;
			}
			FKConvexElem E;
			E.VertexData = Points;
			E.UpdateElemBox();
			Body->AggGeom.ConvexElems.Add(E);
		}
		Body->CollisionTraceFlag = CTF_UseSimpleAsComplex;
		Body->InvalidatePhysicsData();
		Body->CreatePhysicsMeshes();

		SM->PostEditChange();
		Triangles += Model.NumTriangles();
		UE_LOG(LogOceanShipBuild, Display, TEXT("Mesh %s: %d triangles, bounds %s, collision shapes %d"), *Name, Model.NumTriangles(),
			*SM->GetBoundingBox().GetSize().ToString(), Body->AggGeom.GetElementCount());
		return SaveMesh(SM);
	}
}

namespace OceanWorldAssets
{
	bool BuildShips()
	{
		using namespace OceanShipModels;
		UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/OceanWorld/Materials/M_OW_Buildings.M_OW_Buildings"));
		if (!Material)
		{
			UE_LOG(LogOceanShipBuild, Error, TEXT("M_OW_Buildings is missing: run the -Settlements step first."));
			return false;
		}
		bool bOk = true;
		int64 Triangles = 0;
		const FString ShipDir = OceanShipModels::MeshDir;
		const double Start = FPlatformTime::Seconds();

		for (int32 t = 0; t < (int32)EOceanShipType::Count; ++t)
		{
			const EOceanShipType ShipType = (EOceanShipType)t;
			const FLayout& Lay = OceanShipModels::Layout(ShipType);
			const int64 Before = Triangles;
			bOk &= MakeShipMesh(ShipDir, HullName(ShipType), BuildHull(ShipType), Material, Triangles);
			for (int32 s = 0; s < (int32)ESailSet::Count; ++s)
			{
				const ESailSet Set = (ESailSet)s;
				for (int32 r = 0; r < Lay.NumRigs; ++r)
				{
					bOk &= MakeShipMesh(ShipDir, RigName(ShipType, r, Set), BuildRig(ShipType, r, Set), Material, Triangles);
				}
				if (Lay.bHeadsails)
				{
					bOk &= MakeShipMesh(ShipDir, HeadsailsName(ShipType, Set), BuildHeadsails(ShipType, Set), Material, Triangles);
				}
			}
			UE_LOG(LogOceanShipBuild, Display, TEXT("Ship %s: %lld triangles (hull and all sail settings)"),
				*StaticEnum<EOceanShipType>()->GetNameStringByValue(t), Triangles - Before);
		}
		bOk &= MakeShipMesh(ShipDir, FlagName(true), BuildFlag(true), Material, Triangles);
		bOk &= MakeShipMesh(ShipDir, FlagName(false), BuildFlag(false), Material, Triangles);
		bOk &= MakeShipMesh(ShipDir, WheelName(), BuildWheel(), Material, Triangles);
		bOk &= MakeShipMesh(ShipDir, TillerName(), BuildTiller(), Material, Triangles);

		const FString WreckDir = OceanWrecks::MeshDir;
		for (int32 k = 0; k < (int32)OceanWrecks::EKind::Count; ++k)
		{
			const OceanWrecks::EKind Kind = (OceanWrecks::EKind)k;
			bOk &= MakeShipMesh(WreckDir, OceanWrecks::MeshName(Kind), OceanWrecks::Build(Kind), Material, Triangles);
		}
		for (int32 k = 0; k < (int32)OceanWrecks::ELoose::Count; ++k)
		{
			const OceanWrecks::ELoose What = (OceanWrecks::ELoose)k;
			bOk &= MakeShipMesh(WreckDir, OceanWrecks::LooseMeshName(What), OceanWrecks::BuildLoose(What), Material, Triangles);
		}

		UE_LOG(LogOceanShipBuild, Display, TEXT("Ships and wrecks: %lld triangles in all, %.1f s, %s"), Triangles,
			FPlatformTime::Seconds() - Start, bOk ? TEXT("ok") : TEXT("FAILED"));
		return bOk;
	}
}

#endif
