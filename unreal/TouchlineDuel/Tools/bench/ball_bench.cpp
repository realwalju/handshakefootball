// Checks the ball model against football reference values. No engine needed; runs in well under a second.
//   python Tools/bench/run.py
#include "../../Source/TouchlineDuel/Public/BallFlightModel.h"
#include <cstdio>

using namespace BallPhysics;

static int Failures = 0;

static void Check(const char* Name, double Value, double Low, double High)
{
	const bool bOk = Value >= Low && Value <= High;
	Failures += !bOk;
	std::printf("%-52s %8.3f   %g..%g   %s\n", Name, Value, Low, High, bOk ? "ok" : "FAIL");
}

struct Flight { double Carry = 0, Apex = 0, Time = 0, Side = 0, EndSpeed = 0, Total = 0; };

static Flight Fly(const Tuning& T, double Speed, double Deg, double Back = 0, double Side = 0, double Dt = 1.0 / 240)
{
	Pitch Open;
	Open.HalfLength = Open.BoardX = Open.BoardY = 1e6;
	const double A = Deg * 3.14159265358979 / 180;
	State S;
	S.Pos = { 0, 0, T.Radius };
	S.Vel = { Speed * std::cos(A), 0, Speed * std::sin(A) };
	S.Spin = KickSpin({ 1, 0, 0 }, Back, Side);
	Flight F;
	bool bLanded = false;
	Forecast(T, Open, S, 20, [&](double Now, const State& N, const Contact& Hit)
	{
		F.Apex = std::max(F.Apex, N.Pos.Z - T.Radius);
		if (!bLanded && (Hit.Events & HitTurf)) { bLanded = true; F.Carry = N.Pos.X; F.Time = Now; F.Side = N.Pos.Y; F.EndSpeed = N.Vel.Size(); }
		F.Total = N.Pos.X;
		return N.Vel.Size() > 0.01;
	}, Dt);
	return F;
}

int main()
{
	const Tuning T;
	const Pitch P;

	std::puts("-- air");
	Check("drag at 30 m/s, m/s^2", -AirAcceleration(T, { 30, 0, 0 }, {}).X, 8, 12);
	Check("drag at 20 m/s, m/s^2", -AirAcceleration(T, { 20, 0, 0 }, {}).X, 3.2, 6);
	Check("drag at 8 m/s, m/s^2", -AirAcceleration(T, { 8, 0, 0 }, {}).X, 1.0, 1.9);
	Check("curl, 25 m/s with 8 rev/s, m/s^2", AirAcceleration(T, { 25, 0, 0 }, { 0, 0, 50 }).Y, 3.5, 7);
	Check("goal kick 30 m/s at 38 deg, 4 rev/s back: carry m", Fly(T, 30, 38, 25).Carry, 48, 64);
	Check("driven 28 m/s at 12 deg: carry m", Fly(T, 28, 12).Carry, 20, 34);
	Check("clip 21 m/s at 32 deg: carry m", Fly(T, 21, 32, 20).Carry, 27, 36);
	Check("free kick bend, 25 m/s 16 deg 9 rev/s side: m", std::abs(Fly(T, 25, 16, 0, 56).Side), 1.8, 5);

	std::puts("-- turf");
	{
		State S;
		S.Pos = { 0, 0, 2.0 };
		double Rebound = 0;
		bool bBounced = false;
		Forecast(T, P, S, 3, [&](double, const State& N, const Contact& Hit)
		{
			if (Hit.Events & HitTurf) { if (bBounced) return false; bBounced = true; }
			if (bBounced) Rebound = std::max(Rebound, N.Pos.Z - T.Radius);
			return true;
		}, 1.0 / 480);
		Check("rebound from 2 m, m (FIFA test 0.6-1.0)", Rebound, 0.6, 1.0);
	}
	{
		// FIFA ball-roll test: the ball leaves a 1 m ramp already rolling.
		State S;
		S.Pos = { 0, 0, T.Radius };
		const double V = std::sqrt(2 * T.Gravity * 1.0 / (1 + 2.0 / 3));
		S.Vel = { V, 0, 0 };
		S.Spin = { 0, V / T.Radius, 0 };
		S.bGrounded = true;
		double Roll = 0;
		Forecast(T, P, S, 20, [&](double, const State& N, const Contact&) { Roll = N.Pos.X; return N.Vel.Size() > 0; });
		Check("roll from the 1 m ramp, m (FIFA 4-8)", Roll, 4, 8);
	}
	{
		State S;
		S.Pos = { 0, 0, T.Radius };
		S.Vel = { 15, 0, 0 };
		S.bGrounded = true;
		double SkidEnd = 0, SpeedThen = 0;
		Forecast(T, P, S, 5, [&](double Now, const State& N, const Contact&)
		{
			if (N.Vel.X - T.Radius * N.Spin.Y < 0.2) { SkidEnd = Now; SpeedThen = N.Vel.X; return false; }
			return true;
		});
		Check("15 m/s ground ball stops skidding after, s", SkidEnd, 0.4, 1.8);
		Check("  and has kept this share of its pace", SpeedThen / 15, 0.45, 0.72);
	}

	std::puts("-- kicks");
	const Vec Origin{ 0, 0, T.Radius };
	for (const double D : { 8.0, 15.0, 25.0, 35.0 })
	{
		char Name[80];
		const Launch L = SolveGroundPass(T, Origin, { D, 0, 0 }, 5.5 + D * 0.05, 4, 24);
		std::snprintf(Name, sizeof Name, "%2.0f m ground pass: launch m/s (%.2f s)", D, L.Time);
		Check(Name, L.Vel.Size(), 6, 22);
	}
	for (const double D : { 20.0, 35.0, 50.0, 68.0 })
	{
		char Name[80];
		const Launch L = SolveLoft(T, Origin, { D, 0, 0.4 }, 0.52, 22, 0, 30.5);
		std::snprintf(Name, sizeof Name, "%2.0f m loft: launch m/s (%s, %.2f s)", D, L.bReaches ? "reaches" : "short", L.Time);
		Check(Name, L.Vel.Size(), 13, 30.6);
	}
	for (const double D : { 11.0, 20.0, 30.0, 60.0, 90.0 })
	{
		char Name[80];
		const Launch L = SolveDrive(T, Origin, { D, 1.0, 1.6 }, 29, 6, 0, 0.36);
		std::snprintf(Name, sizeof Name, "%2.0f m shot at 29 m/s: angle deg (%s, %.2f s)", D, L.bReaches ? "reaches" : "short", L.Time);
		Check(Name, std::atan2(L.Vel.Z, L.Vel.Size2D()) * 57.29578, 0, 21);
	}
	{
		const Vec Target{ 22, -2.8, 1.5 };
		const Launch L = SolveDrive(T, Origin, Target, 25, 4, -48, 0.4);
		State S;
		S.Pos = Origin;
		S.Vel = L.Vel;
		S.Spin = L.Spin;
		double Miss = 99;
		Pitch Open;
		Open.HalfLength = Open.BoardX = Open.BoardY = 1e6;
		Forecast(T, Open, S, 3, [&](double, const State& N, const Contact&) { Miss = std::min(Miss, (N.Pos - Target).Size()); return N.Pos.X < 23; }, 1.0 / 480);
		Check("bent shot misses its aim point by, m", Miss, 0, 0.3);
	}

	std::puts("-- goal frame and net");
	{
		State S;
		S.Pos = { 45, 0.3, 1.0 };
		S.Vel = { 27, 0, 2 };
		double Deepest = 0, OutSpeed = 0;
		bool bIn = false;
		Forecast(T, P, S, 3, [&](double, const State& N, const Contact&) { Deepest = std::max(Deepest, N.Pos.X); bIn = N.bInNet; OutSpeed = N.Vel.Size(); return true; }, 1.0 / 240);
		Check("shot is held by the net (deepest x)", Deepest, 53.6, 55.6);
		Check("  and is still in the goal 3 s later", bIn, 1, 1);
		Check("  nearly at rest", OutSpeed, 0, 1.5);
	}
	{
		State S;
		S.Pos = { 45, 3.70, 1.0 };
		S.Vel = { 27, 0, 1 };
		double Back = 99;
		bool bFrame = false;
		Forecast(T, P, S, 0.8, [&](double, const State& N, const Contact& Hit) { bFrame |= (Hit.Events & HitFrame) != 0; Back = N.Vel.X; return true; }, 1.0 / 240);
		Check("head-on post sends it back (x speed)", bFrame ? Back : 99, -22, -5);
	}
	{
		State S;
		S.Pos = { 45, 0, 2.2 };
		S.Vel = { 27, 0, 2.5 };
		bool bFrame = false;
		Forecast(T, P, S, 0.6, [&](double, const State&, const Contact& Hit) { bFrame |= (Hit.Events & HitFrame) != 0; return true; }, 1.0 / 240);
		Check("rising shot meets the bar", bFrame, 1, 1);
	}

	std::puts("-- touches and bodies");
	for (const double Speed : { 2.0, 5.0, 7.5 })
	{
		// A dribble touch: 0.6 s later the ball must be where the runner is.
		const Vec To{ 0.5 + Speed * 0.6, 0.4, T.Radius };
		State S;
		S.Pos = { 0.5, 0, T.Radius };
		const Launch L = SolveTouch(T, S.Pos, To, 0.6, 16);
		S.Vel = L.Vel;
		S.Spin = L.Spin;
		S.bGrounded = true;
		double Ahead = 0;
		Forecast(T, P, S, 0.6, [&](double Now, const State& N, const Contact&) { Ahead = std::max(Ahead, N.Pos.X - 0.5 - Speed * Now); S = N; return true; }, 1.0 / 240);
		char Name[80];
		std::snprintf(Name, sizeof Name, "touch at %.1f m/s: metres off after 0.6 s", Speed);
		Check(Name, (S.Pos - To).Size(), 0, 0.06);
		Check("  furthest the ball gets away from the runner, m", Ahead, 0.08, 0.6);
	}
	{
		// Balls fired at a shin from all sides, at every phase of the step, with the shin itself swinging.
		int Missed = 0, Harder = 0;
		for (int I = 0; I < 20000; ++I)
		{
			auto R = [&](int K) { const double V = std::sin(I * 12.9898 + K * 78.233) * 43758.5453; return V - std::floor(V); };
			const double Angle = R(1) * 6.2831853, Dt = 1.0 / 240, Speed = 12 + R(2) * 23;
			const Vec Dir{ std::cos(Angle), std::sin(Angle), 0 }, Across{ -Dir.Y, Dir.X, 0 };
			State S;
			S.Pos = Dir * (-0.6 - R(3) * 0.2) + Across * ((R(4) - 0.5) * 0.24) + Vec{ 0, 0, 0.2 + R(5) * 0.2 };
			S.Vel = Dir * Speed;
			const Vec Swing = Vec{ R(6) - 0.5, R(7) - 0.5, 0 } * (6.0 * Dt);
			bool bHit = false;
			Limb Shin{ { 0, 0, 0.05 }, { 0, 0, 0.5 }, {}, {}, 0.055, 0.35 };
			for (int J = 0; J < 60 && !bHit; ++J)
			{
				const Vec Before = S.Pos;
				Step(T, P, S, Dt);
				Shin.MoveA = Shin.MoveB = Swing * (J % 2 ? 1.0 : -1.0);
				bHit = HitLimb(T, S, Before, Shin, Dt) > 0.0;
				Shin.A += Shin.MoveA;
				Shin.B += Shin.MoveB;
			}
			Missed += !bHit;
			Harder += S.Vel.Size() > Speed + 4.5;
		}
		Check("20000 balls at a shin, 12-35 m/s: gone through", Missed, 0, 0);
		Check("  came off faster than the leg could send them", Harder, 0, 0);
	}
	{
		State S;
		S.Pos = { 0, 0, 0.4 };
		S.Vel = { 23, 0, 0 };
		const Limb Leg{ { 1, 0.04, 0.05 }, { 1, 0.04, 0.9 }, {}, {}, 0.07, 0.35 };
		for (int J = 0; J < 30; ++J)
		{
			const Vec Before = S.Pos;
			Step(T, P, S, 1.0 / 240);
			HitLimb(T, S, Before, Leg, 1.0 / 240);
		}
		Check("23 m/s drive into a standing leg: pace kept", S.Vel.Size() / 23, 0.15, 0.65);
	}

	std::puts("-- numerics");
	Check("60 m kick, 1/120 s v 1/960 s: metres apart", std::abs(Fly(T, 30, 35, 20, 20, 1.0 / 120).Carry - Fly(T, 30, 35, 20, 20, 1.0 / 960).Carry), 0, 0.3);
	{
		double Worst = 0;
		for (int I = 0; I < 4000; ++I)
		{
			auto R = [&](int K) { const double V = std::sin(I * 12.9898 + K * 78.233) * 43758.5453; return V - std::floor(V); };
			State S;
			S.Pos = { R(1) * 120 - 60, R(2) * 78 - 39, T.Radius + R(3) * 3 };
			S.Vel = { R(4) * 70 - 35, R(5) * 70 - 35, R(6) * 30 - 10 };
			S.Spin = { R(7) * 160 - 80, R(8) * 160 - 80, R(9) * 160 - 80 };
			const double E0 = 0.5 * S.Vel.Size() * S.Vel.Size() + T.Gravity * S.Pos.Z + 0.5 * (2.0 / 3) * T.Radius * T.Radius * S.Spin.Size() * S.Spin.Size();
			Forecast(T, P, S, 4, [&](double, const State& N, const Contact&)
			{
				const double E = 0.5 * N.Vel.Size() * N.Vel.Size() + T.Gravity * N.Pos.Z + 0.5 * (2.0 / 3) * T.Radius * T.Radius * N.Spin.Size() * N.Spin.Size();
				Worst = std::max(Worst, std::isfinite(E) ? (E - 0.5) / E0 : 1e9);	// a net may hand back up to 0.5 J/kg
				return true;
			}, 1.0 / 240);
		}
		Check("4000 random balls: energy never grows (ratio)", Worst, 0, 1.03);
	}
	std::printf("%s\n", Failures ? "FAILED" : "all ok");
	return Failures;
}
