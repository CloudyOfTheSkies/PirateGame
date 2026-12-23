#include "ProcWorldBuilders.h"
#include "ProcForest.h"
#include "ProcPlantPlacement.h"
#include "OceanCalendar.h"
#include "OceanSettlements.h"

#include "Async/ParallelFor.h"
#include "ProceduralOceanWorld.h"

namespace ProcWorldBuild
{
	FORCEINLINE double SmoothStep(double A, double B, double X)
	{
		const double T = FMath::Clamp((X - A) / (B - A), 0.0, 1.0);
		return T * T * (3.0 - 2.0 * T);
	}

	/** Adds triangle ABC so that its front face looks along Dir (UE front faces: normal ~ (C-A)x(B-A)). */
	FORCEINLINE void AddTriFacing(TArray<int32>& Tris, const TArray<FVector>& V, int32 A, int32 B, int32 C, const FVector& Dir)
	{
		const FVector N = FVector::CrossProduct(V[C] - V[A], V[B] - V[A]);
		if (FVector::DotProduct(N, Dir) < 0.0)
		{
			Swap(B, C);
		}
		Tris.Add(A);
		Tris.Add(B);
		Tris.Add(C);
	}

	FORCEINLINE FProcMeshTangent TangentFromNormal(const FVector& N)
	{
		FVector T = FVector(1, 0, 0) - N * N.X;
		if (!T.Normalize())
		{
			T = FVector(0, 1, 0);
		}
		return FProcMeshTangent(T, false);
	}

	// ------------------------------------------------------------------------------------------------
	// Terrain
	// ------------------------------------------------------------------------------------------------

	void BuildTerrainChunk(const FProcWorldGenerator& Gen, uint64 Key, int32 Resolution, bool bWantsCollision, FProcTerrainChunkData& Out, uint64 EdgeSignature)
	{
		const int32 Level = KeyLevel(Key);
		const double Half = Gen.GetTerrainHalfSizeCm();
		const double NodeSize = (2.0 * Half) / double(1 << Level);
		const double X0 = -Half + KeyX(Key) * NodeSize;
		const double Y0 = -Half + KeyY(Key) * NodeSize;
		const int32 N = Resolution;
		const double Step = NodeSize / N;

		Out.Key = Key;
		Out.Origin = FVector(X0, Y0, 0.0);
		Out.bWantsCollision = bWantsCollision;
		// Leave out bumps too small to land on a vertex of this chunk (much faster far away).
		const FProcDetailScope Detail(Step * 0.01);
		auto SideStride = [EdgeSignature](int32 Side) { return FMath::Max(1, int32((EdgeSignature >> (Side * 8)) & 0xFFu)); };
		auto CornerStride = [EdgeSignature](int32 Corner) { return FMath::Max(1, int32((EdgeSignature >> (32 + Corner * 8)) & 0xFFu)); };

		// Samples with a one-sample border so normals match the neighbouring chunks exactly.
		const int32 S = N + 3;
		TArray<FProcWorldSample> Samples;
		Samples.SetNum(S * S);
		for (int32 j = 0; j < S; ++j)
		{
			for (int32 i = 0; i < S; ++i)
			{
				// A border vertex gets the detail of the coarsest chunk sharing it, so every chunk puts it at the same
				// height: no cracks, and no rib of extra detail along the edges of far chunks.
				const bool bLoX = i == 1, bHiX = i == N + 1, bLoY = j == 1, bHiY = j == N + 1;
				int32 DetailStride = 1;
				if (bLoX) DetailStride = FMath::Max(DetailStride, SideStride(0));
				if (bHiX) DetailStride = FMath::Max(DetailStride, SideStride(1));
				if (bLoY) DetailStride = FMath::Max(DetailStride, SideStride(2));
				if (bHiY) DetailStride = FMath::Max(DetailStride, SideStride(3));
				if (bLoX && bLoY) DetailStride = FMath::Max(DetailStride, CornerStride(0));
				if (bHiX && bLoY) DetailStride = FMath::Max(DetailStride, CornerStride(1));
				if (bLoX && bHiY) DetailStride = FMath::Max(DetailStride, CornerStride(2));
				if (bHiX && bHiY) DetailStride = FMath::Max(DetailStride, CornerStride(3));
				if (DetailStride > 1)
				{
					const FProcDetailScope Coarser(Step * DetailStride * 0.01);
					Samples[j * S + i] = Gen.Sample(X0 + (i - 1) * Step, Y0 + (j - 1) * Step);
				}
				else
				{
					Samples[j * S + i] = Gen.Sample(X0 + (i - 1) * Step, Y0 + (j - 1) * Step);
				}
			}
		}
		// Stitch the edges that meet a coarser neighbour: its edge is a straight line between its own vertices, so ours
		// must be too, or the gap shows (as a strip of skirt) on steep, rough slopes.
		Out.EdgeSignature = EdgeSignature;
		for (int32 Side = 0; Side < 4; ++Side)
		{
			const int32 Stride = SideStride(Side);
			if (Stride <= 1 || N % Stride != 0)
			{
				continue;
			}
			auto Edge = [&](int32 K) -> FProcWorldSample&
			{
				switch (Side)
				{
				case 0: return Samples[(K + 1) * S + 1];       // -X: i = 0
				case 1: return Samples[(K + 1) * S + N + 1];   // +X: i = N
				case 2: return Samples[1 * S + K + 1];         // -Y: j = 0
				default: return Samples[(N + 1) * S + K + 1];  // +Y: j = N
				}
			};
			for (int32 K = 0; K <= N; ++K)
			{
				if (K % Stride == 0)
				{
					continue;
				}
				const int32 K0 = (K / Stride) * Stride, K1 = K0 + Stride;
				const double T = double(K - K0) / Stride;
				Edge(K).HeightCm = FMath::Lerp(Edge(K0).HeightCm, Edge(K1).HeightCm, T);
			}
		}
		auto At = [&](int32 i, int32 j) -> const FProcWorldSample& { return Samples[(j + 1) * S + (i + 1)]; };
		auto Hat = [&](int32 i, int32 j) { return At(i, j).HeightCm; };

		// Per vertex the material gets what the ground is made of, worked out here so it matches where the
		// plants grow exactly:
		//   colour R = tree cover, G = sand, B = rock, A = snow
		//   UV0 = (grass dryness, quicksand), UV1 = (desert, alpine), UV2 = (desert island sand, hills)
		FProcMeshBuffers& M = Out.Surface;
		const int32 NumV = (N + 1) * (N + 1);
		M.Vertices.SetNumUninitialized(NumV);
		M.Normals.SetNumUninitialized(NumV);
		M.Tangents.SetNumUninitialized(NumV);
		M.UVs.SetNumUninitialized(NumV);
		M.UV1s.SetNumUninitialized(NumV);
		M.UV2s.SetNumUninitialized(NumV);
		M.Colors.SetNumUninitialized(NumV);
		auto ToByte = [](float V) { return uint8(FMath::Clamp(V, 0.f, 1.f) * 255.f + 0.5f); };
		for (int32 j = 0; j <= N; ++j)
		{
			for (int32 i = 0; i <= N; ++i)
			{
				const int32 Idx = j * (N + 1) + i;
				const FProcWorldSample& Smp = At(i, j);
				M.Vertices[Idx] = FVector(i * Step, j * Step, Smp.HeightCm);
				const FVector Nrm = FVector(Hat(i - 1, j) - Hat(i + 1, j), Hat(i, j - 1) - Hat(i, j + 1), 2.0 * Step).GetSafeNormal();
				M.Normals[Idx] = Nrm;
				M.Tangents[Idx] = TangentFromNormal(Nrm);
				const FProcGroundCover G = Gen.GetGroundCover(Smp, Nrm);
				M.Colors[Idx] = FColor(ToByte(Smp.TreeCover), ToByte(G.Sand), ToByte(G.Rock), ToByte(G.Snow));
				M.UVs[Idx] = FVector2D(Smp.Dryness, Smp.Quicksand);
				M.UV1s[Idx] = FVector2D(Smp.Weight(EProcBiome::Desert), Smp.Alpine);
				M.UV2s[Idx] = FVector2D(Smp.Weight(EProcBiome::DesertIsland) * (1.f - Smp.IslandCore), Smp.Weight(EProcBiome::Hills));
			}
		}
		M.Triangles.Reserve(N * N * 6);
		for (int32 j = 0; j < N; ++j)
		{
			for (int32 i = 0; i < N; ++i)
			{
				const int32 P00 = j * (N + 1) + i;
				const int32 P10 = P00 + 1;
				const int32 P01 = P00 + (N + 1);
				const int32 P11 = P01 + 1;
				// Up-facing in UE winding.
				M.Triangles.Append({ P00, P01, P11, P00, P11, P10 });
			}
		}

		// Skirt: a curtain hanging down from the chunk border that hides cracks against coarser neighbours.
		FProcMeshBuffers& Sk = Out.Skirt;
		TArray<int32> Ring;
		for (int32 i = 0; i <= N; ++i) Ring.Add(i);                         // y = 0
		for (int32 j = 1; j <= N; ++j) Ring.Add(j * (N + 1) + N);           // x = N
		for (int32 i = N - 1; i >= 0; --i) Ring.Add(N * (N + 1) + i);       // y = N
		for (int32 j = N - 1; j >= 0; --j) Ring.Add(j * (N + 1));           // x = 0
		// Deep enough for the steep, rough mountain faces, where a coarser neighbour can sit many metres off. It hangs
		// straight down under the edge, i.e. inside the ground, so it only ever shows where it fills a crack.
		const double SkirtDepth = FMath::Max(Step * 4.0, 1500.0);
		for (int32 R : Ring)
		{
			Sk.Vertices.Add(M.Vertices[R]);
			Sk.Vertices.Add(M.Vertices[R] - FVector(0, 0, SkirtDepth));
			for (int32 k = 0; k < 2; ++k)
			{
				Sk.Normals.Add(M.Normals[R]);
				Sk.Tangents.Add(M.Tangents[R]);
				Sk.UVs.Add(M.UVs[R]);
				Sk.UV1s.Add(M.UV1s[R]);
				Sk.UV2s.Add(M.UV2s[R]);
				Sk.Colors.Add(M.Colors[R]);
			}
		}
		for (int32 r = 0; r + 1 < Ring.Num(); ++r)
		{
			const int32 A = r * 2, Ab = A + 1, B = A + 2, Bb = A + 3;
			// Both sides, so it hides the crack from wherever it is seen.
			Sk.Triangles.Append({ A, B, Bb, A, Bb, Ab, A, Bb, B, A, Ab, Bb });
		}
	}

	// ------------------------------------------------------------------------------------------------
	// Caves (signed distance field -> surface nets mesh)
	// ------------------------------------------------------------------------------------------------

	struct FCaveField
	{
		struct FBlob { FVector C; FVector R; };
		struct FSeg { FVector A; FVector B; float Ra; float Rb; };
		TArray<FBlob> Blobs;
		TArray<FSeg> Segs;
		FVector Chamber;
		float ChamberRadius = 8.f;
		const FProcNoise* Noise = nullptr;
		FVector NoiseOffset;

		static float SMin(float A, float B, float K)
		{
			const float H = FMath::Max(K - FMath::Abs(A - B), 0.f) / K;
			return FMath::Min(A, B) - H * H * K * 0.25f;
		}

		/** Metres; < 0 inside rock. */
		float Rock(const FVector& P) const
		{
			float D = 1e9f;
			for (const FBlob& B : Blobs)
			{
				const FVector Q = (P - B.C) / B.R;
				const float E = (float(Q.Size()) - 1.f) * float(B.R.GetMin());
				D = SMin(D, E, 9.f);
			}
			if (D < 12.f)
			{
				const FVector Pn = P + NoiseOffset;
				D += Noise->Fbm3(Pn.X / 13.0, Pn.Y / 13.0, Pn.Z / 11.0, 3) * 5.f;
				D += Noise->Fbm3(Pn.X / 4.0 + 7.3, Pn.Y / 4.0 - 1.1, Pn.Z / 3.5, 2) * 1.2f;
			}
			return D;
		}

		/** Metres; < 0 inside a tunnel or the chamber. */
		float Tunnel(const FVector& P) const
		{
			float D = float((P - Chamber).Size()) - ChamberRadius;
			for (const FSeg& S : Segs)
			{
				const FVector AB = S.B - S.A;
				const double T = FMath::Clamp(FVector::DotProduct(P - S.A, AB) / AB.SizeSquared(), 0.0, 1.0);
				const float R = FMath::Lerp(S.Ra, S.Rb, float(T));
				D = FMath::Min(D, float((P - (S.A + AB * T)).Size()) - R);
			}
			if (D < 4.f)
			{
				const FVector Pn = P - NoiseOffset;
				D += Noise->Fbm3(Pn.X / 5.0, Pn.Y / 5.0, Pn.Z / 5.0, 2) * 0.9f;
			}
			return D;
		}

		float Eval(const FVector& P) const
		{
			const float R = Rock(P);
			if (R > 6.f)
			{
				return R; // well outside the rock: tunnels can't matter
			}
			return FMath::Max(R, -Tunnel(P));
		}

		FVector Gradient(const FVector& P) const
		{
			const float E = 0.4f;
			return FVector(Eval(P + FVector(E, 0, 0)) - Eval(P - FVector(E, 0, 0)),
				Eval(P + FVector(0, E, 0)) - Eval(P - FVector(0, E, 0)),
				Eval(P + FVector(0, 0, E)) - Eval(P - FVector(0, 0, E))).GetSafeNormal();
		}
	};

	void BuildCave(const FProcWorldGenerator& Gen, const FProcCaveSite& Site, FProcCaveBuildResult& Out)
	{
		Out.Cell = Site.Cell;
		Out.Origin = Site.Location;
		FProcRandom Rng(Site.Seed);
		const float Sz = Site.Size;
		const float R = 34.f * Sz;
		const float H = 24.f * Sz;

		// Local terrain height in metres relative to the site.
		auto TerrainZ = [&](double Lx, double Ly)
		{
			return float((Gen.GetHeight(Site.Location.X + Lx * 100.0, Site.Location.Y + Ly * 100.0) - Site.Location.Z) * 0.01);
		};

		FCaveField F;
		F.Noise = &Gen.GetNoise();
		F.NoiseOffset = FVector(Rng.Range(-500, 500), Rng.Range(-500, 500), Rng.Range(-500, 500));

		// The rock mass: a big central blob and a few smaller ones, each resting on the local sea floor.
		F.Blobs.Add({ FVector(0, 0, TerrainZ(0, 0) + H * 0.25f), FVector(R * 0.72f, R * 0.68f, H * 0.78f) });
		const int32 NumBlobs = Rng.RangeInt(3, 5);
		for (int32 b = 0; b < NumBlobs; ++b)
		{
			const float Ang = Rng.Range(0.f, 2.f * PI);
			const float Dist = Rng.Range(0.2f, 0.5f) * R;
			const float Cx = FMath::Cos(Ang) * Dist;
			const float Cy = FMath::Sin(Ang) * Dist;
			const FVector Rad(R * Rng.Range(0.4f, 0.65f), R * Rng.Range(0.4f, 0.65f), H * Rng.Range(0.5f, 0.85f));
			F.Blobs.Add({ FVector(Cx, Cy, TerrainZ(Cx, Cy) + Rad.Z * Rng.Range(0.05f, 0.3f)), Rad });
		}

		// A chamber in the middle and two or three winding tunnels through it.
		F.Chamber = FVector(Rng.Range(-0.12f, 0.12f) * R, Rng.Range(-0.12f, 0.12f) * R, TerrainZ(0, 0) + H * Rng.Range(0.3f, 0.4f));
		F.ChamberRadius = Rng.Range(8.f, 11.f) * Sz;
		struct FPath { TArray<FVector> P; TArray<float> R; };
		TArray<FPath> Paths;
		const int32 NumTunnels = Rng.RangeInt(2, 3);
		const float FirstAngle = Rng.Range(0.f, 2.f * PI);
		for (int32 t = 0; t < NumTunnels; ++t)
		{
			const float A0 = FirstAngle + t * (2.f * PI / NumTunnels) + Rng.Range(-0.4f, 0.4f);
			const float A1 = A0 + PI + Rng.Range(-0.9f, 0.9f);
			FVector Pa(FMath::Cos(A0) * R * 1.45f, FMath::Sin(A0) * R * 1.45f, 0);
			FVector Pb(FMath::Cos(A1) * R * 1.45f, FMath::Sin(A1) * R * 1.45f, 0);
			Pa.Z = TerrainZ(Pa.X, Pa.Y) + Rng.Range(3.5f, 6.f) * Sz;
			Pb.Z = TerrainZ(Pb.X, Pb.Y) + Rng.Range(3.5f, 6.f) * Sz;
			const FVector Mid = F.Chamber + FVector(Rng.Range(-0.2f, 0.2f) * R, Rng.Range(-0.2f, 0.2f) * R, Rng.Range(-3.f, 2.f));
			const float R0 = Rng.Range(3.6f, 4.6f) * Sz;
			FPath Path;
			const int32 Samples = 22;
			for (int32 s = 0; s <= Samples; ++s)
			{
				const float U = float(s) / Samples;
				FVector P = (1 - U) * (1 - U) * Pa + 2 * (1 - U) * U * Mid + U * U * Pb;
				const float Wiggle = FMath::Sin(U * PI);
				P += FVector(F.Noise->Noise3(U * 3.0, t * 5.1, 1.7) * 6.f, F.Noise->Noise3(U * 3.0, t * 5.1, 9.3) * 6.f,
					F.Noise->Noise3(U * 3.0, t * 5.1, 4.2) * 2.5f) * Wiggle;
				Path.P.Add(P);
				Path.R.Add(R0 + 1.8f * Sz * Wiggle);
			}
			for (int32 s = 0; s < Samples; ++s)
			{
				F.Segs.Add({ Path.P[s], Path.P[s + 1], Path.R[s], Path.R[s + 1] });
			}
			Paths.Add(MoveTemp(Path));
		}

		// Sample the field on a grid.
		float ZMin = 1e9f, ZMax = -1e9f;
		for (const FCaveField::FBlob& B : F.Blobs)
		{
			ZMin = FMath::Min(ZMin, float(B.C.Z - B.R.Z));
			ZMax = FMath::Max(ZMax, float(B.C.Z + B.R.Z));
		}
		ZMin -= 8.f;
		ZMax += 8.f;
		const float Ext = R * 1.3f + 9.f;
		const float Cell = 1.25f;
		const int32 Nx = FMath::CeilToInt32(2.f * Ext / Cell);
		const int32 Ny = Nx;
		const int32 Nz = FMath::CeilToInt32((ZMax - ZMin) / Cell);
		const FVector GridOrigin(-Ext, -Ext, ZMin);
		const int32 Sx = Nx + 1, Sy = Ny + 1, Sz2 = Nz + 1;
		TArray<float> V;
		V.SetNumUninitialized(Sx * Sy * Sz2);
		ParallelFor(Sz2, [&](int32 K)
		{
			for (int32 J = 0; J < Sy; ++J)
			{
				for (int32 I = 0; I < Sx; ++I)
				{
					const FVector P = GridOrigin + FVector(I, J, K) * Cell;
					// Force the outer shell of the grid to "outside" so the mesh is always closed.
					float D = F.Eval(P);
					if (I == 0 || J == 0 || K == 0 || I == Sx - 1 || J == Sy - 1 || K == Sz2 - 1)
					{
						D = FMath::Max(D, 0.5f);
					}
					V[(K * Sy + J) * Sx + I] = D;
				}
			}
		});
		auto Val = [&](int32 I, int32 J, int32 K) { return V[(K * Sy + J) * Sx + I]; };

		// Surface nets: one vertex per cell the surface passes through...
		TArray<int32> CellVert;
		CellVert.Init(-1, Nx * Ny * Nz);
		FProcMeshBuffers& M = Out.Mesh;
		static const int32 EdgeCorners[12][2] = { {0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7} };
		for (int32 K = 0; K < Nz; ++K)
		{
			for (int32 J = 0; J < Ny; ++J)
			{
				for (int32 I = 0; I < Nx; ++I)
				{
					float C[8];
					int32 Mask = 0;
					for (int32 c = 0; c < 8; ++c)
					{
						C[c] = Val(I + (c & 1), J + ((c >> 1) & 1), K + ((c >> 2) & 1));
						Mask |= (C[c] < 0.f) ? (1 << c) : 0;
					}
					if (Mask == 0 || Mask == 255)
					{
						continue;
					}
					FVector Sum(0);
					int32 Count = 0;
					for (int32 e = 0; e < 12; ++e)
					{
						const int32 A = EdgeCorners[e][0], B = EdgeCorners[e][1];
						if ((C[A] < 0.f) != (C[B] < 0.f))
						{
							const float T = C[A] / (C[A] - C[B]);
							const FVector Pa(A & 1, (A >> 1) & 1, (A >> 2) & 1);
							const FVector Pb(B & 1, (B >> 1) & 1, (B >> 2) & 1);
							Sum += FMath::Lerp(Pa, Pb, T);
							++Count;
						}
					}
					CellVert[(K * Ny + J) * Nx + I] = M.Vertices.Num();
					M.Vertices.Add(GridOrigin + (FVector(I, J, K) + Sum / Count) * Cell);
				}
			}
		}

		// ...and a quad for every grid edge the surface crosses.
		auto CV = [&](int32 I, int32 J, int32 K) { return CellVert[(K * Ny + J) * Nx + I]; };
		TArray<FVector> FaceNormalSum;
		FaceNormalSum.Init(FVector::ZeroVector, M.Vertices.Num());
		auto AddQuad = [&](int32 A, int32 B, int32 Cc, int32 D, const FVector& Outward)
		{
			if (A < 0 || B < 0 || Cc < 0 || D < 0)
			{
				return;
			}
			const int32 Start = M.Triangles.Num();
			AddTriFacing(M.Triangles, M.Vertices, A, B, Cc, Outward);
			AddTriFacing(M.Triangles, M.Vertices, A, Cc, D, Outward);
			for (int32 t = Start; t < M.Triangles.Num(); t += 3)
			{
				const int32 I0 = M.Triangles[t], I1 = M.Triangles[t + 1], I2 = M.Triangles[t + 2];
				const FVector Fn = FVector::CrossProduct(M.Vertices[I2] - M.Vertices[I0], M.Vertices[I1] - M.Vertices[I0]);
				FaceNormalSum[I0] += Fn;
				FaceNormalSum[I1] += Fn;
				FaceNormalSum[I2] += Fn;
			}
		};
		for (int32 K = 0; K < Sz2; ++K)
		{
			for (int32 J = 0; J < Sy; ++J)
			{
				for (int32 I = 0; I < Sx; ++I)
				{
					const bool bIn = Val(I, J, K) < 0.f;
					if (I + 1 < Sx && bIn != (Val(I + 1, J, K) < 0.f) && J >= 1 && K >= 1 && J < Ny && K < Nz)
					{
						AddQuad(CV(I, J - 1, K - 1), CV(I, J, K - 1), CV(I, J, K), CV(I, J - 1, K), FVector(bIn ? 1 : -1, 0, 0));
					}
					if (J + 1 < Sy && bIn != (Val(I, J + 1, K) < 0.f) && I >= 1 && K >= 1 && I < Nx && K < Nz)
					{
						AddQuad(CV(I - 1, J, K - 1), CV(I, J, K - 1), CV(I, J, K), CV(I - 1, J, K), FVector(0, bIn ? 1 : -1, 0));
					}
					if (K + 1 < Sz2 && bIn != (Val(I, J, K + 1) < 0.f) && I >= 1 && J >= 1 && I < Nx && J < Ny)
					{
						AddQuad(CV(I - 1, J - 1, K), CV(I, J - 1, K), CV(I, J, K), CV(I - 1, J, K), FVector(0, 0, bIn ? 1 : -1));
					}
				}
			}
		}

		// Smooth normals, a cheap "how enclosed is this spot" darkening (in red), and conversion to centimetres.
		const int32 NumV = M.Vertices.Num();
		M.Normals.SetNumUninitialized(NumV);
		M.Tangents.SetNumUninitialized(NumV);
		M.UVs.SetNumUninitialized(NumV);
		M.Colors.SetNumUninitialized(NumV);
		ParallelFor(NumV, [&](int32 i)
		{
			FVector Nrm = FaceNormalSum[i].GetSafeNormal();
			if (Nrm.IsNearlyZero())
			{
				Nrm = FVector::UpVector;
			}
			const FVector P = M.Vertices[i];
			const float Open = FMath::Clamp((F.Eval(P + Nrm * 3.5f) + F.Eval(P + Nrm * 7.f) * 0.5f) / 5.f, 0.f, 1.f);
			M.Normals[i] = Nrm;
			M.Tangents[i] = TangentFromNormal(Nrm);
			M.UVs[i] = FVector2D(P.X / 4.0, P.Y / 4.0);
			M.Colors[i] = FColor(uint8(Open * 255.f), 0, 0, 255);
		});
		for (FVector& P : M.Vertices)
		{
			P *= 100.0;
		}

		// Glowing plants on the tunnel floors and in the chamber.
		auto PlaceOnFloor = [&](FVector P, float Scale)
		{
			if (F.Eval(P) <= 0.f)
			{
				return; // started inside rock
			}
			for (int32 s = 0; s < 40; ++s)
			{
				const float Ground = TerrainZ(P.X, P.Y);
				const bool bHitRock = F.Eval(P) < 0.f;
				if (bHitRock || P.Z < Ground)
				{
					FVector Up = bHitRock ? F.Gradient(P) : FVector::UpVector;
					if (!bHitRock)
					{
						P.Z = Ground;
					}
					if (Up.Z < 0.2f)
					{
						Up = FVector::UpVector;
					}
					const FQuat Q = FQuat::FindBetweenNormals(FVector::UpVector, Up) * FQuat(FVector::UpVector, Rng.Range(0.f, 2.f * PI));
					Out.GlowPlants.Add(FTransform(Q, Site.Location + P * 100.0 - Up * 15.0, FVector(Scale)));
					return;
				}
				P.Z -= 0.5f;
			}
		};
		for (const FPath& Path : Paths)
		{
			for (int32 s = 2; s < Path.P.Num() - 2; s += 2)
			{
				const int32 Cluster = Rng.RangeInt(1, 3);
				for (int32 c = 0; c < Cluster; ++c)
				{
					PlaceOnFloor(Path.P[s] + FVector(Rng.Range(-1.5f, 1.5f), Rng.Range(-1.5f, 1.5f), 0), Rng.Range(0.6f, 1.4f));
				}
			}
		}
		for (int32 c = 0; c < 10; ++c)
		{
			const float A = Rng.Range(0.f, 2.f * PI);
			const float D = Rng.Range(0.f, F.ChamberRadius * 0.8f);
			PlaceOnFloor(F.Chamber + FVector(FMath::Cos(A) * D, FMath::Sin(A) * D, 0), Rng.Range(0.8f, 1.8f));
		}
		Out.bValid = M.Triangles.Num() > 0;
	}

	// ------------------------------------------------------------------------------------------------
	// Foliage
	// ------------------------------------------------------------------------------------------------

	/** A tree's own random number, from where it stands (the same whenever its cell is built). */
	static uint32 TreeHash(const FProcWorldGenerator& Gen, const FVector& At)
	{
		return FProcNoise::Hash(uint32(Gen.GetSettings().Seed), uint32(FMath::FloorToInt32(At.X)), uint32(FMath::FloorToInt32(At.Y)), 0x7EE5u);
	}

	static float HashUnit(uint32 H, uint32 A, uint32 B = 0u)
	{
		return float(FProcNoise::Hash(H, A, B, 0xC0DEu) & 0xFFFFFFu) / float(0x1000000);
	}

	/**
	 * What lies round the trees of the parent type in this cell: their pinecones, the seedlings come up from those, or
	 * their fallen fruit. The parent's trees are placed exactly as its own cell places them (and age the same way).
	 */
	static void BuildChildCell(const FProcWorldGenerator& Gen, const FProcFoliageType& Type, int32 NumVariants, const FIntPoint& Cell, float DensityScale,
		FProcFoliageCell& OutCell, const FProcFoliageType& Parent, int32 ParentIndex, int32 ParentVariants)
	{
		TArray<TArray<FTransform>>& Out = OutCell.Instances;
		Out.SetNum(FMath::Max(NumVariants, 1));
		if (!OutCell.bSeasons || NumVariants <= 0 || ParentVariants <= 0)
		{
			return;
		}
		FProcFoliageCell Trees;
		Trees.bSeasons = true;
		Trees.WorldDay = OutCell.WorldDay;
		Trees.StartDay = OutCell.StartDay;
		Trees.Forest = OutCell.Forest; // (the parent's trees where its own cells have them)
		FProcFoliageType ParentRules = Parent;
		ParentRules.CellSizeM = Type.CellSizeM; // (the same cells as the parent's)
		BuildFoliageCell(Gen, ParentRules, ParentIndex, ParentVariants, Cell, DensityScale, Trees);
		const int32 Seed = Gen.GetSettings().Seed;
		const double Years = (OutCell.WorldDay - OutCell.StartDay) / OceanCalendar::AverageYearDays;
		const FOceanDate StartDate = OceanCalendar::DateAt(Seed, OutCell.StartDay);
		const double Half = Gen.GetTerrainHalfSizeCm();
		auto PlaceOnGround = [&](double X, double Y, const FQuat& Rot, float Scale, int32 Variant, bool bWantFlat)
		{
			if (FMath::Abs(X) > Half || FMath::Abs(Y) > Half)
			{
				return;
			}
			const double Z = Gen.GetHeight(X, Y);
			if (Z < 30.0)
			{
				return; // not in the sea
			}
			if (bWantFlat)
			{
				const double Step = 120.0;
				const FVector Nrm = FVector(Z - Gen.GetHeight(X + Step, Y), Z - Gen.GetHeight(X, Y + Step), Step).GetSafeNormal();
				if (Nrm.Z < 0.82)
				{
					return;
				}
			}
			Out[FMath::Clamp(Variant, 0, NumVariants - 1)].Add(FTransform(Rot, FVector(X, Y, Z - 2.0 * Scale), FVector(Scale)));
		};
		for (int32 pv = 0; pv < Trees.Instances.Num(); ++pv)
		{
			for (const FTransform& T : Trees.Instances[pv])
			{
				const FVector At = T.GetLocation();
				const uint32 H = TreeHash(Gen, At);
				float AgeAtStart, Lifespan;
				OceanCalendar::TreeLife(H, AgeAtStart, Lifespan);
				const float Age = AgeAtStart + float(Years);
				const float TreeScale = float(T.GetScale3D().Z);
				switch (Type.Child)
				{
				case EProcFoliageChild::Cones:
				{
					// This year's cones and last year's (the material shows this year's from the autumn drop on). Not every
					// one is drawn: a fair sample of them.
					const int32 Count = FMath::Min((OceanCalendar::ConesInYear(H, Age) + OceanCalendar::ConesInYear(H, Age - 1.f)) / 2, 28);
					for (int32 k = 0; k < Count; ++k)
					{
						const float A = HashUnit(H, 10u + k) * 2.f * PI;
						const float R = (70.f + 380.f * FMath::Sqrt(HashUnit(H, 200u + k))) * TreeScale;
						// Lying on its side (as the model does), pointing any way, tipped a little. (Hardly tipped: out of season the
						// material sinks it along its own up, which has to stay about the world's.)
						const FQuat Rot = FQuat(FVector::UpVector, HashUnit(H, 400u + k) * 2.f * PI) * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(-8.f + 16.f * HashUnit(H, 600u + k)));
						PlaceOnGround(At.X + FMath::Cos(A) * R, At.Y + FMath::Sin(A) * R, Rot, 0.8f + 0.45f * HashUnit(H, 800u + k), int32(HashUnit(H, 900u + k) * NumVariants), false);
					}
					break;
				}
				case EProcFoliageChild::Saplings:
				{
					// The cones of each year (back to a dozen years before the world began) sprout in early to mid spring of
					// the next; a few of those seedlings live and grow. Each grows from the day it came up.
					const int32 FirstYear = -12, LastYear = FMath::FloorToInt32(Years);
					for (int32 y = FirstYear; y <= LastYear; ++y)
					{
						const int32 Cones = OceanCalendar::ConesInYear(H, AgeAtStart + float(y));
						for (int32 k = 0; k < Cones; ++k)
						{
							const uint32 Hk = FProcNoise::Hash(H, uint32(y + 1000), uint32(k), 0x5EEDu);
							if (HashUnit(Hk, 1u) > 0.0045f)
							{
								continue;
							}
							const float When = HashUnit(Hk, 2u);
							const double Sprout = OceanCalendar::WorldDayAt(Seed, StartDate.Year + y + 1, When < 0.5f ? EOceanSeason::EarlySpring : EOceanSeason::MidSpring,
								When < 0.5f ? When * 2.0 : (When - 0.5) * 2.0);
							if (Sprout > OutCell.WorldDay)
							{
								continue;
							}
							const double SeedYears = (OutCell.WorldDay - Sprout) / OceanCalendar::AverageYearDays;
							// (The models are about 10 m tall: a seedling is that, scaled down.)
							const float Height = OceanCalendar::SaplingHeightCm(Hk, SeedYears, 1000.f * TreeScale);
							const float Scale = FMath::Max(Height / 1000.f, 0.004f);
							const float A = HashUnit(Hk, 3u) * 2.f * PI;
							const float R = (250.f + 1300.f * HashUnit(Hk, 4u)) * TreeScale;
							PlaceOnGround(At.X + FMath::Cos(A) * R, At.Y + FMath::Sin(A) * R, FQuat(FVector::UpVector, HashUnit(Hk, 5u) * 2.f * PI), Scale,
								int32(HashUnit(Hk, 6u) * NumVariants), true);
						}
					}
					break;
				}
				case EProcFoliageChild::FallenFruit:
				{
					// Fruit trees bear from about six years old, more as they get older. The fruit models come in two
					// halves (apples, then cherries), as the parent's tree models do.
					const int32 Count = FMath::Clamp(FMath::FloorToInt32((Age - 5.f) * 2.5f), 0, 30);
					const bool bSecondKind = pv >= ParentVariants / 2;
					const int32 PerKind = FMath::Max(NumVariants / 2, 1);
					for (int32 k = 0; k < Count; ++k)
					{
						const float A = HashUnit(H, 1000u + k) * 2.f * PI;
						const float R = (40.f + 330.f * FMath::Sqrt(HashUnit(H, 1200u + k))) * TreeScale;
						const FQuat Rot = FQuat(FVector::UpVector, HashUnit(H, 1400u + k) * 2.f * PI) * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(HashUnit(H, 1500u + k) * 15.f));
						PlaceOnGround(At.X + FMath::Cos(A) * R, At.Y + FMath::Sin(A) * R, Rot, 0.85f + 0.3f * HashUnit(H, 1600u + k),
							(bSecondKind ? PerKind : 0) + int32(HashUnit(H, 1700u + k) * PerKind) % PerKind, false);
					}
					break;
				}
				default:
					break;
				}
			}
		}
		// (Seedlings use tree models, whose material wants the ground's slope: they stand only on flat ground.)
		if (OutCell.bWantSlopes)
		{
			OutCell.Slopes.SetNum(Out.Num());
			for (int32 v = 0; v < Out.Num(); ++v)
			{
				OutCell.Slopes[v].SetNumZeroed(Out[v].Num());
			}
		}
	}

	/**
	 * A tree row's trees in one cell, on the woods' shared spots (see ProcForest.h): the spots this row won, each tree
	 * sized, turned and aged as the row's own rules say.
	 */
	static void BuildForestCell(const FProcWorldGenerator& Gen, const FProcFoliageType& Type, int32 TypeIndex, int32 NumVariants, const FIntPoint& Cell,
		FProcFoliageCell& OutCell)
	{
		TArray<TArray<FTransform>>& Out = OutCell.Instances;
		const double CellSize = Type.CellSizeM * 100.0;
		const FVector2D Min(Cell.X * CellSize, Cell.Y * CellSize);
		TArray<FProcForest::FSite> Sites;
		OutCell.Forest->GetSites(Gen, Min, Min + FVector2D(CellSize, CellSize), Sites);

		// A stand of a few variants per cell (or all of them).
		TArray<int32> Variants;
		for (int32 v = 0; v < NumVariants; ++v)
		{
			Variants.Add(v);
		}
		if (Type.VariantsPerCell > 0 && Type.VariantsPerCell < NumVariants)
		{
			FProcRandom Pick(FProcNoise::Hash(uint32(Gen.GetSettings().Seed), uint32(Cell.X), uint32(Cell.Y), uint32(TypeIndex) * 104729u + 3u));
			for (int32 v = NumVariants - 1; v > 0; --v)
			{
				Swap(Variants[v], Variants[int32(Pick.NextUInt() % uint32(v + 1))]);
			}
			Variants.SetNum(Type.VariantsPerCell);
		}
		const double Years = (OutCell.WorldDay - OutCell.StartDay) / OceanCalendar::AverageYearDays;
		const double Step = 150.0;
		for (const FProcForest::FSite& S : Sites)
		{
			if (S.TypeIndex != TypeIndex)
			{
				continue;
			}
			const double X = S.X, Y = S.Y;
			const float Rs = HashUnit(S.Hash, 10u), Ryaw = HashUnit(S.Hash, 11u), Rt1 = HashUnit(S.Hash, 12u), Rt2 = HashUnit(S.Hash, 13u);
			const float Rv = HashUnit(S.Hash, 14u), Rw = HashUnit(S.Hash, 15u);
			// Trees have their own ages (see OceanCalendar): one that has reached the end of its life is gone (its spot
			// stays empty), and the rest are a centimetre or two taller for every year since the world began.
			const float Scale = FMath::Lerp(Type.ScaleMin, Type.ScaleMax, Rs);
			float Grown = 1.f;
			if (OutCell.bSeasons && Type.TreeLife != EProcTreeLife::None)
			{
				const uint32 H = TreeHash(Gen, FVector(X, Y, 0.0));
				float AgeAtStart, Lifespan;
				OceanCalendar::TreeLife(H, AgeAtStart, Lifespan);
				if (AgeAtStart + Years > Lifespan)
				{
					continue;
				}
				Grown = 1.f + OceanCalendar::GrownSinceStartCm(H, Years) / (1000.f * FMath::Max(Scale, 0.1f));
			}
			const FVector Nrm(S.Normal);
			const FVector Up = FMath::Lerp(FVector::UpVector, Nrm, Type.AlignToSlope).GetSafeNormal();
			const FQuat Align = FQuat::FindBetweenNormals(FVector::UpVector, Up);
			const FQuat Tilt = FQuat(FVector(FMath::Cos(Rt1 * 2 * PI), FMath::Sin(Rt1 * 2 * PI), 0), FMath::DegreesToRadians(Type.RandomTiltDeg * Rt2));
			const FQuat Yaw(FVector::UpVector, Ryaw * 2.0 * PI);
			const int32 Variant = Variants[FMath::Min(int32(Rv * Variants.Num()), Variants.Num() - 1)];
			const float Wide = Scale * Grown * (1.f + (Rw * 2.f - 1.f) * Type.WidthVariation);
			const float Broad = Scale * Grown * (1.f + (FMath::Frac(Rw * 17.31f) * 2.f - 1.f) * Type.WidthVariation);
			Out[Variant].Add(FTransform(Align * Tilt * Yaw, FVector(X, Y, S.Z - Type.SinkM * 100.0 * Scale), FVector(Wide, Broad, Scale * Grown)));
			if (OutCell.bWantSlopes)
			{
				OutCell.Slopes[Variant].Emplace(float((Gen.GetHeight(X + Step, Y) - Gen.GetHeight(X - Step, Y)) / (2.0 * Step)),
					float((Gen.GetHeight(X, Y + Step) - Gen.GetHeight(X, Y - Step)) / (2.0 * Step)));
			}
		}
	}

	/** Nothing grows in the settlements' buildings, lanes and squares, and trees keep a little way off them. */
	static void ClearSettlements(const FProcWorldGenerator& Gen, const FProcFoliageType& Type, const FIntPoint& Cell, FProcFoliageCell& OutCell)
	{
		const FOceanSettlementMap* Map = Gen.GetSettlements();
		if (!Map || Type.MaxHeightM < 0.f)
		{
			return; // (nothing under the sea is in the way)
		}
		const double CellSize = Type.CellSizeM * 100.0;
		const FVector2D Min(Cell.X * CellSize, Cell.Y * CellSize);
		const bool bBig = Type.Child == EProcFoliageChild::None && (Type.TreeLife != EProcTreeLife::None || Type.bCollision);
		const bool bStones = bBig && Type.TreeLife == EProcTreeLife::None;
		Map->FilterFoliage(FBox2D(Min, Min + FVector2D(CellSize, CellSize)), bBig, OutCell.Instances, OutCell.bWantSlopes ? &OutCell.Slopes : nullptr, bStones);
	}

	static void BuildFoliageCellUncleared(const FProcWorldGenerator& Gen, const FProcFoliageType& Type, int32 TypeIndex, int32 NumVariants, const FIntPoint& Cell,
		float DensityScale, FProcFoliageCell& OutCell, const FProcFoliageType* Parent, int32 ParentIndex, int32 ParentVariants);

	void BuildFoliageCell(const FProcWorldGenerator& Gen, const FProcFoliageType& Type, int32 TypeIndex, int32 NumVariants, const FIntPoint& Cell,
		float DensityScale, FProcFoliageCell& OutCell, const FProcFoliageType* Parent, int32 ParentIndex, int32 ParentVariants)
	{
		BuildFoliageCellUncleared(Gen, Type, TypeIndex, NumVariants, Cell, DensityScale, OutCell, Parent, ParentIndex, ParentVariants);
		ClearSettlements(Gen, Type, Cell, OutCell);
	}

	static void BuildFoliageCellUncleared(const FProcWorldGenerator& Gen, const FProcFoliageType& Type, int32 TypeIndex, int32 NumVariants, const FIntPoint& Cell,
		float DensityScale, FProcFoliageCell& OutCell, const FProcFoliageType* Parent, int32 ParentIndex, int32 ParentVariants)
	{
		// The species table's plants go by their species (ProcPlantPlacement.h).
		if (ProcPlantPlacement::IsSpeciesRow(Type))
		{
			if (Type.Child != EProcFoliageChild::None)
			{
				ProcPlantPlacement::BuildChildCell(Gen, Type, NumVariants, Cell, OutCell, Parent ? ParentIndex : INDEX_NONE);
			}
			else
			{
				ProcPlantPlacement::BuildCell(Gen, Type, TypeIndex, NumVariants, Cell, DensityScale, OutCell);
			}
			return;
		}
		if (Type.Child != EProcFoliageChild::None)
		{
			if (Parent)
			{
				BuildChildCell(Gen, Type, NumVariants, Cell, DensityScale, OutCell, *Parent, ParentIndex, ParentVariants);
			}
			else
			{
				OutCell.Instances.SetNum(FMath::Max(NumVariants, 1));
			}
			return;
		}
		TArray<TArray<FTransform>>& Out = OutCell.Instances;
		Out.SetNum(FMath::Max(NumVariants, 1));
		OutCell.Slopes.SetNum(OutCell.bWantSlopes ? Out.Num() : 0);
		if (OutCell.Forest.IsValid() && OutCell.Forest->IsForestRow(TypeIndex))
		{
			BuildForestCell(Gen, Type, TypeIndex, NumVariants, Cell, OutCell);
			return;
		}
		const bool bUseBiomes = Type.Biomes.Max() > 0.f;
		const float MaxMult = bUseBiomes ? Type.Biomes.Max() : 1.f;
		const double CellSize = Type.CellSizeM * 100.0;
		const double Cx = Cell.X * CellSize;
		const double Cy = Cell.Y * CellSize;
		const double Expected = Type.DensityPer100m2 * MaxMult * 0.01 * Type.CellSizeM * Type.CellSizeM * DensityScale;
		if (Expected <= 0.0 || NumVariants <= 0)
		{
			return;
		}
		const int32 Grid = FMath::Max(1, FMath::CeilToInt32(FMath::Sqrt(Expected)));
		const double Spacing = CellSize / Grid;
		const double Keep = Expected / double(Grid * Grid);
		const double Half = Gen.GetTerrainHalfSizeCm();
		const double MaxSlopeCos = FMath::Cos(FMath::DegreesToRadians(Type.MaxSlopeDeg));
		const FProcNoise& Noise = Gen.GetNoise();
		// Palms only near the equator (none at all in a cell too far from it).
		const bool bPalm = Type.Name.Contains(TEXT("palm"));
		if (bPalm && Gen.PalmClimate(Cx + CellSize * 0.5) <= 0.f)
		{
			return;
		}
		// And each kind in its own climate.
		const bool bClimate = ProcForest::HasClimate(Type.MinTempC, Type.MaxTempC);
		FProcRandom Rng(FProcNoise::Hash(uint32(Gen.GetSettings().Seed), uint32(Cell.X), uint32(Cell.Y), uint32(TypeIndex) * 7919u + 17u));

		// A stand of a few variants per cell (or all of them).
		TArray<int32> Variants;
		for (int32 v = 0; v < NumVariants; ++v)
		{
			Variants.Add(v);
		}
		if (Type.VariantsPerCell > 0 && Type.VariantsPerCell < NumVariants)
		{
			FProcRandom Pick(FProcNoise::Hash(uint32(Gen.GetSettings().Seed), uint32(Cell.X), uint32(Cell.Y), uint32(TypeIndex) * 104729u + 3u));
			for (int32 v = NumVariants - 1; v > 0; --v)
			{
				Swap(Variants[v], Variants[int32(Pick.NextUInt() % uint32(v + 1))]);
			}
			Variants.SetNum(Type.VariantsPerCell);
		}

		for (int32 Gy = 0; Gy < Grid; ++Gy)
		{
			for (int32 Gx = 0; Gx < Grid; ++Gx)
			{
				// Draw every random number up front so the pattern doesn't shift when a rule rejects a point.
				const float Rk = Rng.Unit();
				const double X = Cx + (Gx + Rng.Unit()) * Spacing;
				const double Y = Cy + (Gy + Rng.Unit()) * Spacing;
				const float Rh = Rng.Unit(), Rs = Rng.Unit(), Ryaw = Rng.Unit(), Rt1 = Rng.Unit(), Rt2 = Rng.Unit();
				const float Rb = Rng.Unit(), Rg = Rng.Unit(), Rv = Rng.Unit(), Rw = Rng.Unit();
				if (Rk > Keep || FMath::Abs(X) > Half || FMath::Abs(Y) > Half)
				{
					continue;
				}
				if (Type.PatchSizeM > 0.f)
				{
					const double Ps = Type.PatchSizeM * 100.0;
					const float Pv = Noise.Fbm2(X / Ps + TypeIndex * 13.17, Y / Ps - TypeIndex * 7.31, 3) * 0.5f + 0.5f;
					const float Edge = 1.f - Type.PatchCoverage;
					if (Pv < Edge + (Rh - 0.5f) * 0.08f)
					{
						continue;
					}
				}
				const FProcWorldSample Smp = Gen.Sample(X, Y);
				const double Hc = Smp.HeightCm;
				const float Hm = float(Hc * 0.01);
				const float Fuzz = (Rh - 0.5f) * 0.1f * FMath::Max(Type.MaxHeightM - Type.MinHeightM, 1.f);
				if (Hm < Type.MinHeightM || Hm > Type.MaxHeightM + FMath::Min(Fuzz, 0.f))
				{
					continue;
				}
				// Nothing grows under a river's or a lake's water, and only stones lie in a river's bed and on its banks.
				if (Smp.Water > 0.3f || (Smp.WaterBed > 0.5f && Type.Ground != EProcGroundRule::Rock && Type.Ground != EProcGroundRule::Any))
				{
					continue;
				}
				if (bPalm && Rh >= Gen.PalmClimate(X))
				{
					continue;
				}
				if (bClimate && FMath::Frac(Rh * 7.31f + Rw * 3.7f) >= ProcForest::ClimateFit(Gen, Type.MinTempC, Type.MaxTempC, X, Hm))
				{
					continue;
				}
				if (bUseBiomes)
				{
					float Mult = 0.f, Match = 0.f;
					for (int32 b = 0; b < ProcBiomeCount; ++b)
					{
						const float M = Type.Biomes.Get(b);
						Mult += Smp.W[b] * M;
						Match += M > 0.f ? Smp.W[b] : 0.f;
					}
					if (Match < Type.MinBiomeWeight || Rb * MaxMult >= Mult)
					{
						continue;
					}
				}
				if (Type.bAvoidQuicksand && Smp.Quicksand > 0.02f)
				{
					continue;
				}
				if (Type.ForestMin > 0.f || Type.ForestMax < 1.f)
				{
					const float Forest = Smp.TreeCover + (Rh - 0.5f) * 0.1f;
					if (Forest < Type.ForestMin || Forest > Type.ForestMax)
					{
						continue;
					}
				}
				if (Type.DryMin > 0.f || Type.DryMax < 1.f)
				{
					const float Dry = Smp.Dryness + (Rh - 0.5f) * 0.12f;
					if (Dry < Type.DryMin || Dry > Type.DryMax)
					{
						continue;
					}
				}
				const double Step = 150.0;
				const FVector Nrm = FVector(Hc - Gen.GetHeight(X + Step, Y), Hc - Gen.GetHeight(X, Y + Step), Step).GetSafeNormal();
				if (Nrm.Z < MaxSlopeCos)
				{
					continue;
				}
				if (Type.Ground != EProcGroundRule::Any)
				{
					const FProcGroundCover G = Gen.GetGroundCover(Smp, Nrm);
					float Allowed = 1.f;
					switch (Type.Ground)
					{
					// (Little grass under a closed wood: the floor there is fallen leaves, ferns and young trees.)
					case EProcGroundRule::Grass: Allowed = G.Grass * (1.f - 0.7f * FMath::SmoothStep(0.4f, 0.85f, Smp.TreeCover)); break;
					case EProcGroundRule::Sand: Allowed = G.Sand * (1.f - G.Rock); break;
					case EProcGroundRule::NotRock: Allowed = (1.f - G.Rock) * (1.f - G.Snow); break;
					case EProcGroundRule::Rock: Allowed = G.Rock; break;
					// The terrain material's forest floor takes over from the grass textures between these tree covers: under
					// the trees the grass is thin, among their ferns, saplings and fallen leaves.
					case EProcGroundRule::Meadow: Allowed = G.Grass * (1.f - 0.75f * FMath::SmoothStep(0.3f, 0.8f, Smp.TreeCover)); break;
					default: break;
					}
					if (Rg >= Allowed)
					{
						continue;
					}
				}
				const float Scale = FMath::Lerp(Type.ScaleMin, Type.ScaleMax, Rs);
				const FVector Up = FMath::Lerp(FVector::UpVector, Nrm, Type.AlignToSlope).GetSafeNormal();
				const FQuat Align = FQuat::FindBetweenNormals(FVector::UpVector, Up);
				const FQuat Tilt = FQuat(FVector(FMath::Cos(Rt1 * 2 * PI), FMath::Sin(Rt1 * 2 * PI), 0), FMath::DegreesToRadians(Type.RandomTiltDeg * Rt2));
				const FQuat Yaw(FVector::UpVector, Ryaw * 2.0 * PI);
				int32 Variant = Variants[FMath::Min(int32(Rv * Variants.Num()), Variants.Num() - 1)];
				if (Type.bMatchGrassTexture && NumVariants >= 4)
				{
					// Lush, dry, alpine or clover grass, picked with the weights the terrain material blends its grass
					// textures with (bar the large-scale noise it adds to them).
					const float WF = FMath::SmoothStep(0.3f, 0.75f, Smp.TreeCover);
					const float WA = Smp.Alpine * (1.f - WF);
					float Rest = FMath::Max(1.f - WF - WA, 0.f);
					const float WD = FMath::SmoothStep(0.3f, 0.85f, Smp.Dryness + (Rh - 0.5f) * 0.15f) * Rest;
					Rest -= WD;
					const float WC = FMath::Clamp(Smp.Weight(EProcBiome::Hills) * 0.5f, 0.f, 1.f) * Rest;
					const float WL = FMath::Max(Rest - WC, 0.f);
					const float W4[4] = { WL, WD, WA, WC };
					float Pick = FMath::Frac(Rv * 7.31f + Rw * 3.17f) * FMath::Max(WL + WD + WA + WC, 1e-4f);
					int32 Group = 0;
					while (Group < 3 && Pick >= W4[Group])
					{
						Pick -= W4[Group];
						++Group;
					}
					const int32 PerGroup = NumVariants / 4;
					Variant = Group * PerGroup + FMath::Min(int32(Rv * PerGroup), PerGroup - 1);
				}
				// Trees have their own ages (see OceanCalendar): one that has reached the end of its life is gone, and the
				// rest are a centimetre or two taller for every year since the world began.
				float Grown = 1.f;
				if (OutCell.bSeasons && Type.TreeLife != EProcTreeLife::None)
				{
					const uint32 H = TreeHash(Gen, FVector(X, Y, 0.0));
					float AgeAtStart, Lifespan;
					OceanCalendar::TreeLife(H, AgeAtStart, Lifespan);
					const double Years = (OutCell.WorldDay - OutCell.StartDay) / OceanCalendar::AverageYearDays;
					if (AgeAtStart + Years > Lifespan)
					{
						continue;
					}
					Grown = 1.f + OceanCalendar::GrownSinceStartCm(H, Years) / (1000.f * FMath::Max(Scale, 0.1f));
				}
				// Wider or narrower than its height says, so even two copies of one tree model never match.
				const float Wide = Scale * Grown * (1.f + (Rw * 2.f - 1.f) * Type.WidthVariation);
				const float Broad = Scale * Grown * (1.f + (FMath::Frac(Rw * 17.31f) * 2.f - 1.f) * Type.WidthVariation);
				Out[Variant].Add(FTransform(Align * Tilt * Yaw, FVector(X, Y, Hc - Type.SinkM * 100.0 * Scale), FVector(Wide, Broad, Scale * Grown)));
				if (OutCell.bWantSlopes)
				{
					OutCell.Slopes[Variant].Emplace(float((Gen.GetHeight(X + Step, Y) - Gen.GetHeight(X - Step, Y)) / (2.0 * Step)),
						float((Gen.GetHeight(X, Y + Step) - Gen.GetHeight(X, Y - Step)) / (2.0 * Step)));
				}
			}
		}
	}
}
