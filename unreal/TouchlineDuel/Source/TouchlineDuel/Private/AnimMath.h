#pragma once

#include "CoreMinimal.h"

/** Small helpers of the animation code. In the mesh's space +Y is ahead, +X to the left and Z up; headings grow to the right. */
namespace AnimMath
{
	const FVector3f Left(1.f, 0.f, 0.f);
	const FVector3f Ahead(0.f, 1.f, 0.f);
	const FVector3f Up(0.f, 0.f, 1.f);

	inline FVector2f Turned(const FVector2f& V, float Angle)
	{
		float Sin, Cos;
		FMath::SinCos(&Sin, &Cos, Angle);
		return FVector2f(V.X * Cos - V.Y * Sin, V.X * Sin + V.Y * Cos);
	}

	/** What is left after Dt of something that halves every HalfLife. */
	inline float Fade(float HalfLife, float Dt)
	{
		return FMath::Exp(-0.6931f * Dt / FMath::Max(HalfLife, 0.001f));
	}

	/** Moves X to zero without overshoot, carrying on at its present speed first. */
	template <typename T>
	void Settle(T& X, T& V, float HalfLife, float Dt)
	{
		const float Damping = 2.f * 0.6931f / FMath::Max(HalfLife, 0.001f);
		const T J = V + X * Damping;
		const float Decay = FMath::Exp(-Damping * Dt);
		X = (X + J * Dt) * Decay;
		V = (V - J * (Damping * Dt)) * Decay;
	}

	/** The short way round between two rotations as an axis times an angle. */
	inline FVector3f Difference(const FQuat4f& To, const FQuat4f& From)
	{
		FQuat4f Delta = To * From.Inverse();
		if (Delta.W < 0.f) Delta = FQuat4f(-Delta.X, -Delta.Y, -Delta.Z, -Delta.W);
		return Delta.ToRotationVector();
	}
}
