#pragma once

#include "CoreMinimal.h"

/**
 * Shape of the bowl, in cm. Tools/make_stands.py reads these numbers from this file to build the meshes, and
 * StadiumCrowd.cpp uses them to place seats and people, so the two always agree.
 * "Back" is the distance behind the front wall, away from the pitch.
 */
namespace StadiumLayout
{
	inline constexpr float FrontX = 6480.f;			// front walls behind the goals
	inline constexpr float FrontY = 4430.f;			// front walls along the touchlines
	inline constexpr float CornerRadius = 800.f;	// of the front wall
	inline constexpr float RowDepth = 78.f;

	inline constexpr int LowerRows = 22;
	inline constexpr float LowerZ = 110.f;			// floor of the first row
	inline constexpr float LowerRise = 36.f;
	inline constexpr int UpperRows = 20;
	inline constexpr float UpperZ = 1230.f;
	inline constexpr float UpperBack = 1300.f;		// front edge of the upper tier
	inline constexpr float UpperRise = 50.f;

	inline constexpr int SectionsLong = 10;			// blocks between stairways, touchline stands
	inline constexpr int SectionsShort = 6;			// and behind the goals
	inline constexpr float AisleHalf = 58.f;
	inline constexpr float VomitoryHalf = 130.f;	// entrances, at every second stairway
	inline constexpr int LowerVomitoryFirst = 8;	// rows they cut through
	inline constexpr int LowerVomitoryLast = 13;
	inline constexpr int UpperVomitoryFirst = 5;
	inline constexpr int UpperVomitoryLast = 8;

	inline constexpr float RoofFrontBack = 250.f;	// front edge; leaves the light of the corner towers free
	inline constexpr float RoofFrontZ = 2990.f;
	inline constexpr float RoofRearBack = 3000.f;
	inline constexpr float RoofRearZ = 2760.f;

	inline constexpr float TowerX = 6850.f;			// floodlight towers stand in gaps in the corners
	inline constexpr float TowerY = 4850.f;
	inline constexpr float TowerGapHalf = 260.f;

	inline constexpr float DugoutY = -3790.f;		// coral's shelter west of the tunnel, sky's east of it
	inline constexpr int DugoutSeats = 13;
	inline float DugoutX(int Team) { return Team == 0 ? -1150.f : 1150.f; }
	inline FVector DugoutSeat(int Team, int Index) { return FVector(DugoutX(Team) + (Index - 0.5f * (DugoutSeats - 1)) * 56.f, DugoutY - 38.f, 8.f); }
}
