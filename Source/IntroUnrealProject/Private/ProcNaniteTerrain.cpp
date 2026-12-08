#include "ProcNaniteTerrain.h"

#include "ProcWorldBuilders.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "Materials/MaterialInterface.h"
#include "RenderUtils.h"
#include "RHI.h"
#include "HAL/IConsoleManager.h"
#if WITH_EDITOR
#include "NaniteBuilder.h"
#include "Rendering/NaniteResources.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogProcNaniteTerrain, Log, All);

struct FProcNaniteChunk
{
#if WITH_EDITOR
	TPimplPtr<Nanite::FResources> Resources;
	Nanite::IBuilderModule::FOutputMeshData Fallback;
	FBox3f Bounds = FBox3f(ForceInit);
#endif
};

namespace
{
#if WITH_EDITOR
	Nanite::IBuilderModule* GNaniteBuilder = nullptr;
#endif
	bool GNaniteTried = false;
	bool GNaniteOk = false;
}

bool ProcNaniteTerrain::Initialize(bool bEvenWithoutNaniteRendering)
{
#if WITH_EDITOR
	check(IsInGameThread());
	if (!GNaniteTried)
	{
		GNaniteTried = true;
		if (!bEvenWithoutNaniteRendering && !UseNanite(GMaxRHIShaderPlatform))
		{
			UE_LOG(LogProcNaniteTerrain, Display, TEXT("Nanite is off on this machine: the terrain uses ordinary meshes"));
		}
		else if (FModuleManager::Get().ModuleExists(TEXT("NaniteBuilder")))
		{
			GNaniteBuilder = &FModuleManager::LoadModuleChecked<Nanite::IBuilderModule>(TEXT("NaniteBuilder"));
			GNaniteOk = GNaniteBuilder != nullptr;
			UE_LOG(LogProcNaniteTerrain, Display, TEXT("Terrain chunks are built as Nanite (builder %s)"), GNaniteOk ? *GNaniteBuilder->GetVersionString() : TEXT("missing"));
		}
	}
#endif
	return GNaniteOk;
}

bool ProcNaniteTerrain::IsAvailable()
{
	return GNaniteOk;
}

TSharedPtr<FProcNaniteChunk> ProcNaniteTerrain::Build(const FProcMeshBuffers& Surface, const FProcMeshBuffers& Skirt)
{
#if WITH_EDITOR
	if (!GNaniteOk || Surface.Vertices.Num() == 0)
	{
		return nullptr;
	}
	Nanite::IBuilderModule::FInputMeshData In;
	const int32 NumV = Surface.Vertices.Num() + Skirt.Vertices.Num();
	In.Vertices.Empty(NumV, 3);
	FBox3f Box(ForceInit);
	auto AddBuffers = [&](const FProcMeshBuffers& B, int32 Base)
	{
		for (int32 i = 0; i < B.Vertices.Num(); ++i)
		{
			const FVector3f P(B.Vertices[i]);
			const FVector3f N = FVector3f(B.Normals[i]).GetSafeNormal();
			FVector3f T(B.Tangents.IsValidIndex(i) ? B.Tangents[i].TangentX : FVector(1, 0, 0));
			T = (T - N * FVector3f::DotProduct(T, N)).GetSafeNormal();
			if (T.IsNearlyZero())
			{
				T = FVector3f::CrossProduct(N, FVector3f(0, 1, 0)).GetSafeNormal();
			}
			const bool bFlip = B.Tangents.IsValidIndex(i) && B.Tangents[i].bFlipTangentY;
			In.Vertices.Position.Add(P);
			In.Vertices.TangentX.Add(T);
			In.Vertices.TangentY.Add(FVector3f::CrossProduct(N, T) * (bFlip ? -1.f : 1.f));
			In.Vertices.TangentZ.Add(N);
			In.Vertices.UVs[0].Add(B.UVs.IsValidIndex(i) ? FVector2f(B.UVs[i]) : FVector2f::ZeroVector);
			In.Vertices.UVs[1].Add(B.UV1s.IsValidIndex(i) ? FVector2f(B.UV1s[i]) : FVector2f::ZeroVector);
			In.Vertices.UVs[2].Add(B.UV2s.IsValidIndex(i) ? FVector2f(B.UV2s[i]) : FVector2f::ZeroVector);
			In.Vertices.Color.Add(B.Colors.IsValidIndex(i) ? B.Colors[i] : FColor::White);
			Box += P;
		}
		for (int32 Index : B.Triangles)
		{
			In.TriangleIndices.Add(uint32(Base + Index));
		}
	};
	AddBuffers(Surface, 0);
	AddBuffers(Skirt, Surface.Vertices.Num());
	const uint32 NumTris = uint32(In.TriangleIndices.Num() / 3);

	In.TriangleCounts.Add(NumTris);
	In.NumTexCoords = 3;
	In.VertexBounds.Min = Box.Min;
	In.VertexBounds.Max = Box.Max;
	FStaticMeshSectionArray Sections;
	FStaticMeshSection& Section = Sections.AddDefaulted_GetRef();
	Section.MaterialIndex = 0;
	Section.FirstIndex = 0;
	Section.NumTriangles = NumTris;
	Section.MinVertexIndex = 0;
	Section.MaxVertexIndex = uint32(NumV - 1);
	In.Sections = Nanite::BuildMeshSections(Sections);
	if (!GNaniteBuilder->BuildMaterialIndices(In.Sections, NumTris, In.MaterialIndices))
	{
		return nullptr;
	}

	FMeshNaniteSettings Settings;
	Settings.bEnabled = true;

	TSharedPtr<FProcNaniteChunk> Out = MakeShared<FProcNaniteChunk>();
	Out->Resources = MakePimpl<Nanite::FResources>();
	// No simplified stand-in from the builder (that pass costs as much as the rest): the rare passes that can't
	// draw Nanite get a coarse 9 x 9 grid picked straight out of the chunk.
	if (!GNaniteBuilder->Build(*Out->Resources, In, nullptr, nullptr, nullptr, Settings))
	{
		return nullptr;
	}
	const int32 N = FMath::RoundToInt32(FMath::Sqrt(float(Surface.Vertices.Num()))) - 1;
	if (N < 1 || (N + 1) * (N + 1) != Surface.Vertices.Num())
	{
		return nullptr;
	}
	const int32 Stride = FMath::Max(1, N / 8);
	TArray<int32> Picks;
	for (int32 i = 0; i <= N; i += Stride)
	{
		Picks.Add(i);
	}
	if (Picks.Last() != N)
	{
		Picks.Add(N);
	}
	const int32 G = Picks.Num();
	FMeshBuildVertexData& F = Out->Fallback.Vertices;
	F.Empty(G * G, 3);
	for (int32 j : Picks)
	{
		for (int32 i : Picks)
		{
			const int32 v = j * (N + 1) + i;
			F.Position.Add(In.Vertices.Position[v]);
			F.TangentX.Add(In.Vertices.TangentX[v]);
			F.TangentY.Add(In.Vertices.TangentY[v]);
			F.TangentZ.Add(In.Vertices.TangentZ[v]);
			for (int32 c = 0; c < 3; ++c)
			{
				F.UVs[c].Add(In.Vertices.UVs[c][v]);
			}
			F.Color.Add(In.Vertices.Color[v]);
		}
	}
	for (int32 j = 0; j + 1 < G; ++j)
	{
		for (int32 i = 0; i + 1 < G; ++i)
		{
			const uint32 P00 = j * G + i, P10 = P00 + 1, P01 = P00 + G, P11 = P01 + 1;
			Out->Fallback.TriangleIndices.Append({ P00, P01, P11, P00, P11, P10 });
		}
	}
	FStaticMeshSectionArray FallbackSections;
	FStaticMeshSection& FS = FallbackSections.AddDefaulted_GetRef();
	FS.MaterialIndex = 0;
	FS.FirstIndex = 0;
	FS.NumTriangles = uint32(Out->Fallback.TriangleIndices.Num() / 3);
	FS.MinVertexIndex = 0;
	FS.MaxVertexIndex = uint32(G * G - 1);
	Out->Fallback.Sections = Nanite::BuildMeshSections(FallbackSections);
	Out->Bounds = Box;
	return Out;
#else
	return nullptr;
#endif
}

UStaticMesh* ProcNaniteTerrain::CreateMesh(UObject* Outer, FProcNaniteChunk& Chunk, UMaterialInterface* Material)
{
#if WITH_EDITOR
	check(IsInGameThread());
	if (!Chunk.Resources.IsValid())
	{
		return nullptr;
	}
	UStaticMesh* Mesh = NewObject<UStaticMesh>(Outer, NAME_None, RF_Transient);
	Mesh->NeverStream = true;
	// Kept out of ray tracing like the procedural terrain (and it has no ray tracing stand-in to give).
	Mesh->bSupportRayTracing = false;
	FMeshNaniteSettings NaniteSettings = Mesh->GetNaniteSettings();
	NaniteSettings.bEnabled = true;
	Mesh->SetNaniteSettings(NaniteSettings);
	Mesh->GetStaticMaterials().Add(FStaticMaterial(Material, TEXT("Terrain"), TEXT("Terrain")));

	TUniquePtr<FStaticMeshRenderData> RenderData = MakeUnique<FStaticMeshRenderData>();
	RenderData->AllocateLODResources(1);
	FStaticMeshLODResources& LOD = RenderData->LODResources[0];
	// A small stand-in mesh for anything that can't draw Nanite.
	const FConstMeshBuildVertexView View = MakeConstMeshBuildVertexView(Chunk.Fallback.Vertices);
	LOD.Sections = Nanite::BuildStaticMeshSections(Chunk.Fallback.Sections);
	for (FStaticMeshSection& S : LOD.Sections)
	{
		S.MaterialIndex = 0;
	}
	FStaticMeshVertexBufferFlags Flags;
	Flags.bNeedsCPUAccess = false;
	LOD.VertexBuffers.StaticMeshVertexBuffer.SetUseFullPrecisionUVs(true);
	LOD.VertexBuffers.StaticMeshVertexBuffer.Init(View, Flags);
	LOD.VertexBuffers.PositionVertexBuffer.Init(View);
	LOD.VertexBuffers.ColorVertexBuffer.Init(View);
	const bool b32 = Chunk.Fallback.Vertices.Position.Num() > MAX_uint16;
	LOD.IndexBuffer.SetIndices(Chunk.Fallback.TriangleIndices, b32 ? EIndexBufferStride::Force32Bit : EIndexBufferStride::Force16Bit);

	RenderData->NaniteResourcesPtr = MoveTemp(Chunk.Resources);
	RenderData->Bounds = FBoxSphereBounds(FBox(Chunk.Bounds));
	RenderData->ScreenSize[0].Default = 1.f;
	Mesh->SetRenderData(MoveTemp(RenderData));
	Mesh->InitResources();
	Mesh->CalculateExtendedBounds();
	return Mesh;
#else
	return nullptr;
#endif
}
