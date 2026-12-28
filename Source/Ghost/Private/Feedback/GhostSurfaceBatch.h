#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"

namespace GhostSlash
{
	// All geometry for a layer is batched. The mesh stays in world space, so a
	// lunge or a hit cannot drag old samples or impact particles with the sword.
	struct FBatch
	{
		TArray<FVector> V;
		TArray<FColor> C;
		TArray<int32> Indices;
		// UV0 carries a linear HDR multiplier. Zero retains the original glow
		// on geometry that shares this section with several different impacts.
		TArray<FVector2D> Emission;

		void SparkGain(int32 First, float Gain)
		{
			if (First >= V.Num()) return;
			Emission.SetNumZeroed(V.Num());
			for (int32 I=First; I<V.Num(); ++I) Emission[I].X = Gain / 6.5f - 1.f;
		}

		void Point(FVector P, FLinearColor Color, float Opacity)
		{
			V.Add(P);
			Color.A = FMath::Clamp(Opacity, 0.f, 1.f);
			C.Add(Color.ToFColor(false));
		}
		void Bridge(int32 Width)
		{
			const int32 A = V.Num() - Width * 2;
			for (int32 J = A; J < A + Width - 1; ++J)
				Indices.Append({J,J+Width,J+1,J+1,J+Width,J+Width+1});
		}
		void Halo(FVector P, FVector Right, FVector Up, FLinearColor Color, float Alpha)
		{
			const int32 Center = V.Num();
			Point(P, Color, Alpha);
			for (int32 I = 0; I <= 24; ++I)
			{
				const float Angle = UE_TWO_PI * I / 24;
				const FVector D = Right * FMath::Cos(Angle) + Up * FMath::Sin(Angle);
				Point(P + D*.26, Color, Alpha*.56f);
				Point(P + D*.58, Color, Alpha*.12f);
				Point(P + D, Color, 0);
				if (!I) continue;
				Indices.Append({Center, V.Num()-6, V.Num()-3});
				Bridge(3);
			}
		}
		void Star(FVector P, FVector Ray, FVector Cross, FLinearColor Color, float Alpha)
		{
			const int32 A = V.Num();
			Point(P,Color,Alpha);
			Point(P-Ray,Color,0);
			Point(P+Cross,Color,0);
			Point(P+Ray,Color,0);
			Point(P-Cross,Color,0);
			Indices.Append({A,A+1,A+2,A,A+2,A+3,A,A+3,A+4,A,A+4,A+1});
		}
		void Ring(FVector P, FVector Right, FVector Up, float Radius, float Width,
			FLinearColor Tint, FLinearColor Rim, float Alpha)
		{
			if (Radius <= 0 || Alpha <= 0) return;
			for (int32 I=0; I<=64; ++I)
			{
				const float Phi = I * UE_TWO_PI/64;
				const FVector Dir = Right*FMath::Cos(Phi) + Up*FMath::Sin(Phi);
				const FVector At = P + Dir * Radius;
				Point(At - Dir*Width,Tint,0);
				Point(At,Rim,Alpha);
				Point(At + Dir*3,Rim,0);
				if (I) Bridge(3);
			}
		}
		void Apply(UProceduralMeshComponent* Mesh, int32 Layer, int32 DepthLayer = INDEX_NONE)
		{
			if (Indices.IsEmpty())
			{
				const auto* Section = Mesh->GetProcMeshSection(Layer);
				if (Section && !Section->ProcVertexBuffer.IsEmpty()) Mesh->ClearMeshSection(Layer);
				if (DepthLayer != INDEX_NONE && Mesh->GetProcMeshSection(DepthLayer)) Mesh->ClearMeshSection(DepthLayer);
				return;
			}
			TArray<FVector> Normals;
			if (Mesh->GetMaterial(Layer) == GhostFeedback::Glass())
			{
				// Crystal faces use independent vertices. Keep shared ribbon seams smooth.
				Normals.AddZeroed(V.Num());
				for (int32 I = 0; I + 2 < Indices.Num(); I += 3)
				{
					const int32 A = Indices[I], B = Indices[I+1], D = Indices[I+2];
					const FVector N = (V[D]-V[A]).Cross(V[B]-V[A]);
					Normals[A] += N;
					Normals[B] += N;
					Normals[D] += N;
				}
				for (auto& N : Normals) N = N.GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector);
			}
			if (!Emission.IsEmpty()) Emission.SetNumZeroed(V.Num());
			Mesh->CreateMeshSection(Layer, V, Indices, Normals, Emission, C, {}, false);
			if (DepthLayer != INDEX_NONE)
			{
				if (GhostFeedback::Full())
				{
					if (!Mesh->GetMaterial(DepthLayer))
						Mesh->SetMaterial(DepthLayer,GhostFeedback::Material(TEXT("M_GhostContactDepth")));
					Mesh->CreateMeshSection(DepthLayer, V, Indices, Normals, {}, C, {}, false);
				}
				else if (Mesh->GetProcMeshSection(DepthLayer)) Mesh->ClearMeshSection(DepthLayer);
			}
			Emission.Reset();
		}
	};
}
