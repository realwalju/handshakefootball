#pragma once

/**
 * How a football moves. No engine types: SI units throughout (metres, seconds, radians, kilograms),
 * same axes as the pitch (X along the length, Y across, Z up).
 *
 * The ball actor, the kick solvers, the AI's predictions and Tools/bench/ball_bench.cpp all step this
 * one model, so a pass is weighted, forecast and played out by identical physics.
 *
 * Coefficients follow wind-tunnel and pitch-test ranges: drag falls sharply through the drag crisis
 * near 12-15 m/s, lift saturates with spin, the ball skids before it rolls, and a rolling ball on
 * match turf slows at a little under 1 m/s^2.
 */

#include <algorithm>
#include <cmath>

namespace BallPhysics
{
	struct Vec
	{
		double X = 0.0, Y = 0.0, Z = 0.0;

		Vec operator+(const Vec& O) const { return { X + O.X, Y + O.Y, Z + O.Z }; }
		Vec operator-(const Vec& O) const { return { X - O.X, Y - O.Y, Z - O.Z }; }
		Vec operator*(double S) const { return { X * S, Y * S, Z * S }; }
		Vec& operator+=(const Vec& O) { X += O.X; Y += O.Y; Z += O.Z; return *this; }
		double Size() const { return std::sqrt(X * X + Y * Y + Z * Z); }
		double Size2D() const { return std::sqrt(X * X + Y * Y); }
	};

	inline double Dot(const Vec& A, const Vec& B) { return A.X * B.X + A.Y * B.Y + A.Z * B.Z; }
	inline Vec Cross(const Vec& A, const Vec& B)
	{
		return { A.Y * B.Z - A.Z * B.Y, A.Z * B.X - A.X * B.Z, A.X * B.Y - A.Y * B.X };
	}
	inline Vec Normal(const Vec& A, const Vec& Fallback = {})
	{
		const double L = A.Size();
		return L > 1e-9 ? A * (1.0 / L) : Fallback;
	}

	struct Tuning
	{
		double Gravity = 9.81;
		double Mass = 0.43;
		double Radius = 0.11;
		double AirDensity = 1.2;

		// Drag coefficient: high while the flow is laminar, low once it turns turbulent.
		double DragSlow = 0.47;
		double DragFast = 0.185;
		double DragCrisisSpeed = 13.0;
		double DragCrisisWidth = 1.7;
		double DragFastRise = 0.0022;	// per m/s beyond the crisis

		// Lift coefficient = LiftScale * S / (S + LiftKnee), S = surface speed of the spin / ball speed.
		double LiftScale = 0.503;
		double LiftKnee = 0.506;
		double LiftMax = 0.28;
		double SpinDecayAir = 0.14;		// 1/s

		// Turf
		double Bounce = 0.63;			// vertical restitution of a gentle bounce
		double BounceFalloff = 0.012;	// lost per m/s of impact speed above 3 m/s
		double BounceMin = 0.42;
		double Grip = 0.45;				// sliding friction coefficient
		double RollResistance = 0.88;	// m/s^2
		double RollDrag = 0.045;		// 1/s, grass brushing a quick ball
		double SpinDecayTurf = 1.6;		// 1/s, spin about the vertical while rolling
		double SettleSpeed = 0.42;		// bounces slower than this become rolling
		double StopSpeed = 0.06;
	};

	/** Goal frames, nets and perimeter boards, in metres. */
	struct Pitch
	{
		double HalfLength = 52.5;
		double HalfWidth = 34.0;
		double GoalHalfWidth = 3.66;
		double GoalHeight = 2.44;
		double PostRadius = 0.06;
		double NetDepth = 2.2;			// at the turf
		double NetTopDepth = 0.95;		// at the bar; the back slopes between the two
		double BoardX = 61.88;			// inner faces of the boards
		double BoardY = 41.38;
		double BoardHeight = 1.05;
		double FrameBounce = 0.62;
		double BoardBounce = 0.42;
	};

	struct State
	{
		Vec Pos;
		Vec Vel;
		Vec Spin;						// rad/s, right-handed
		bool bGrounded = false;
		bool bInNet = false;			// went in through the mouth of a goal
	};

	enum Event : unsigned
	{
		None = 0,
		HitTurf = 1,
		HitFrame = 2,
		HitNet = 4,
		HitBoard = 8,
		HitBody = 16,				// came off somebody
		Played = 32					// a boot, head or glove played it on purpose
	};

	struct Contact
	{
		unsigned Events = None;
		double Speed = 0.0;				// closing speed of the hardest hit
		Vec Point;

		void Add(Event E, double InSpeed, const Vec& InPoint)
		{
			Events |= E;
			if (InSpeed > Speed) { Speed = InSpeed; Point = InPoint; }
		}
	};

	inline double DragCoefficient(const Tuning& T, double Speed)
	{
		const double Turbulent = 1.0 / (1.0 + std::exp(-(Speed - T.DragCrisisSpeed) / T.DragCrisisWidth));
		const double Fast = T.DragFast + T.DragFastRise * std::max(0.0, Speed - T.DragCrisisSpeed - 4.0);
		return T.DragSlow + (Fast - T.DragSlow) * Turbulent;
	}

	/** Drag and Magnus lift, without gravity. */
	inline Vec AirAcceleration(const Tuning& T, const Vec& Vel, const Vec& Spin)
	{
		const double Speed = Vel.Size();
		if (Speed < 1e-4) return {};
		const double K = 0.5 * T.AirDensity * 3.14159265358979 * T.Radius * T.Radius / T.Mass;
		Vec Accel = Vel * (-K * DragCoefficient(T, Speed) * Speed);

		const Vec Side = Cross(Spin, Vel);
		const double SideSize = Side.Size();
		if (SideSize > 1e-6)
		{
			const double S = T.Radius * SideSize / (Speed * Speed);	// only spin across the path lifts
			const double Lift = std::min(T.LiftMax, T.LiftScale * S / (S + T.LiftKnee));
			Accel += Side * (K * Lift * Speed * Speed / SideSize);
		}
		return Accel;
	}

	/**
	 * Collision with a surface whose outward normal is N. Friction acts at the contact point, so it trades
	 * speed for spin and back: topspin skips on, backspin holds up, a skidding ball starts to turn over.
	 */
	inline double ResolveContact(const Tuning& T, State& S, const Vec& N, const Vec& SurfaceVel, double Restitution, double Friction)
	{
		const Vec Rel = S.Vel - SurfaceVel;
		const double Closing = -Dot(Rel, N);
		if (Closing <= 0.0) return 0.0;

		const double Push = (1.0 + Restitution) * Closing;
		const Vec Arm = N * -T.Radius;
		Vec Slip = Rel + N * Closing + Cross(S.Spin, Arm);
		Slip = Slip - N * Dot(Slip, N);
		const double SlipSpeed = Slip.Size();

		S.Vel += N * Push;
		if (SlipSpeed > 1e-6)
		{
			constexpr double Shell = 2.0 / 3.0;	// I / mR^2 of a hollow ball
			const double Drag = std::min(Friction * Push, SlipSpeed * Shell / (1.0 + Shell));
			const Vec J = Slip * (-Drag / SlipSpeed);
			S.Vel += J;
			S.Spin += Cross(Arm, J) * (1.0 / (Shell * T.Radius * T.Radius));
		}
		return Closing;
	}

	inline double BounceRestitution(const Tuning& T, double ImpactSpeed)
	{
		return std::max(T.BounceMin, T.Bounce - T.BounceFalloff * std::max(0.0, ImpactSpeed - 3.0));
	}

	/** A shin, thigh, trunk or arm: a capsule from A to B whose ends travel MoveA and MoveB during the step. */
	struct Limb
	{
		Vec A, B;
		Vec MoveA, MoveB;
		double Radius = 0.07;
		double Bounce = 0.35;
	};

	/**
	 * First moment of a step (0..1) at which a ball going From..To meets the limb, or 2 if it stays clear.
	 * N points from the limb to the ball. Moves on by the remaining gap each time, so nothing slips
	 * through however fast it goes.
	 */
	inline double SweepLimb(double BallRadius, const Vec& From, const Vec& To, const Limb& L, Vec& N)
	{
		const Vec Move = To - From;
		const double Fastest = std::max((Move - L.MoveA).Size(), (Move - L.MoveB).Size());
		double At = 0.0;
		for (int I = 0; I < 32; ++I)
		{
			const Vec A = L.A + L.MoveA * At;
			const Vec AB = L.B + L.MoveB * At - A;
			const Vec ToBall = From + Move * At - A;
			const double Along = std::clamp(Dot(ToBall, AB) / std::max(1e-9, Dot(AB, AB)), 0.0, 1.0);
			const Vec Offset = ToBall - AB * Along;
			const double Gap = Offset.Size() - BallRadius - L.Radius;
			if (Gap < 0.001)
			{
				N = Normal(Offset, { 0, 0, 1 });
				return At;
			}
			At += Gap / std::max(1e-9, Fastest);
			if (At > 1.0) break;
		}
		return 2.0;
	}

	/** Bounces the ball off a moving limb if they met on the way from Before. Returns closing speed, 0 if clear. */
	inline double HitLimb(const Tuning& T, State& S, const Vec& Before, const Limb& L, double Dt)
	{
		Vec N;
		const double At = SweepLimb(T.Radius, Before, S.Pos, L, N);
		if (At > 1.0) return 0.0;
		S.Pos = Before + (S.Pos - Before) * At + N * 0.002;
		S.Pos.Z = std::max(S.Pos.Z, T.Radius);
		const double Hit = ResolveContact(T, S, N, (L.MoveA + L.MoveB) * (0.5 / Dt), L.Bounce, 0.35);
		if (S.Vel.Z > 0.05) S.bGrounded = false;
		return Hit;
	}

	/** Pushes the ball out of a round bar from A to B and bounces it. Returns closing speed, 0 if clear. */
	inline double HitBar(const Tuning& T, State& S, const Vec& A, const Vec& B, double BarRadius, double Restitution)
	{
		const Vec AB = B - A;
		const double Along = std::clamp(Dot(S.Pos - A, AB) / std::max(1e-9, Dot(AB, AB)), 0.0, 1.0);
		const Vec Offset = S.Pos - (A + AB * Along);
		const double Gap = Offset.Size();
		const double Reach = BarRadius + T.Radius;
		if (Gap >= Reach) return 0.0;
		const Vec N = Normal(Offset, { S.Pos.X > 0.0 ? -1.0 : 1.0, 0.0, 0.0 });
		S.Pos += N * (Reach - Gap);
		return ResolveContact(T, S, N, {}, Restitution, 0.25);
	}

	/**
	 * Netting gives, then drops the ball. It only ever takes pace off: the further it is stretched the
	 * harder it pulls, and it hands back no more than a gentle push.
	 */
	inline double HitNetting(State& S, const Vec& Out, double Depth, double Dt)
	{
		if (Depth <= 0.0) return 0.0;
		const double Leaving = Dot(S.Vel, Out);
		double Across = Leaving > 0.0 ? Leaving * std::exp(-(9.0 + 90.0 * Depth) * Dt) : Leaving;
		if (Across > -0.7) Across = std::max(-0.7, Across - (4.0 + 25.0 * Depth) * Dt);
		const double Hold = std::exp(-5.0 * Dt);
		S.Vel = (S.Vel - Out * Leaving) * Hold + Out * Across;
		S.Spin = S.Spin * Hold;
		return std::max(0.0, Leaving);
	}

	inline void CollideWithPitch(const Tuning& T, const Pitch& P, State& S, const Vec& Before, double Dt, Contact& Out)
	{
		const double Side = S.Pos.X >= 0.0 ? 1.0 : -1.0;
		const double Depth = S.Pos.X * Side - P.HalfLength;	// metres past the goal line
		const double PostY = P.GoalHalfWidth + P.PostRadius;
		const double BarZ = P.GoalHeight + P.PostRadius;

		if (Depth > -0.4 && Depth < P.NetDepth + 1.2 && std::abs(S.Pos.Y) < PostY + 1.0 && S.Pos.Z < BarZ + 1.0)
		{
			const double X = P.HalfLength * Side;
			for (const double Post : { -PostY, PostY })
			{
				if (const double Hit = HitBar(T, S, { X, Post, 0.0 }, { X, Post, BarZ }, P.PostRadius, P.FrameBounce)) Out.Add(HitFrame, Hit, S.Pos);
			}
			if (const double Hit = HitBar(T, S, { X, -PostY, BarZ }, { X, PostY, BarZ }, P.PostRadius, P.FrameBounce)) Out.Add(HitFrame, Hit, S.Pos);

			const double Lean = (P.NetDepth - P.NetTopDepth) / BarZ;
			const double Upright = 1.0 / std::sqrt(1.0 + Lean * Lean);
			const Vec Back{ Side * Upright, 0.0, Lean * Upright };	// outward from the sloping back of the net
			const double BackAt = P.NetDepth - Lean * std::clamp(S.Pos.Z, 0.0, BarZ);
			const double WasDepth = Before.X * Side - P.HalfLength;
			const bool bInMouth = std::abs(S.Pos.Y) < P.GoalHalfWidth && S.Pos.Z < P.GoalHeight;
			if (!S.bInNet && Depth > 0.0 && bInMouth && (WasDepth <= 0.0 || (Depth > 0.4 && BackAt - Depth > 0.4
				&& P.GoalHalfWidth - std::abs(S.Pos.Y) > 0.5 && P.GoalHeight - S.Pos.Z > 0.5))) S.bInNet = true;
			if (S.bInNet && Depth < -T.Radius) S.bInNet = false;

			if (S.bInNet)
			{
				// Held inside: back, sides and roof all give.
				double Hit = HitNetting(S, Back, (Depth - BackAt) * Upright + T.Radius, Dt);
				Hit = std::max(Hit, HitNetting(S, { 0, S.Pos.Y >= 0 ? 1.0 : -1.0, 0 }, std::abs(S.Pos.Y) + T.Radius - PostY, Dt));
				Hit = std::max(Hit, HitNetting(S, { 0, 0, 1 }, S.Pos.Z + T.Radius - BarZ, Dt));
				if (Hit > 0.0) Out.Add(HitNet, Hit, S.Pos);
			}
			else if (Depth > T.Radius)
			{
				// Outside: the same netting keeps the ball out. Push through whichever face is nearest.
				const double In[3] = { (BackAt - Depth) * Upright + T.Radius, PostY + T.Radius - std::abs(S.Pos.Y), BarZ + T.Radius - S.Pos.Z };
				if (In[0] > 0.0 && In[1] > 0.0 && In[2] > 0.0)
				{
					const Vec Faces[3] = { Back * -1.0, { 0, S.Pos.Y >= 0 ? -1.0 : 1.0, 0 }, { 0, 0, -1 } };
					const int Face = In[0] <= In[1] && In[0] <= In[2] ? 0 : (In[1] <= In[2] ? 1 : 2);
					if (const double Hit = HitNetting(S, Faces[Face], In[Face], Dt)) Out.Add(HitNet, Hit, S.Pos);
				}
			}
		}
		else if (Depth < -0.4)
		{
			S.bInNet = false;
		}

		if (S.Pos.Z < P.BoardHeight + T.Radius)
		{
			const double OverX = std::abs(S.Pos.X) + T.Radius - P.BoardX;
			const double OverY = std::abs(S.Pos.Y) + T.Radius - P.BoardY;
			if (OverX > 0.0 && OverX < 1.0)
			{
				S.Pos.X -= Side * OverX;
				if (const double Hit = ResolveContact(T, S, { -Side, 0, 0 }, {}, P.BoardBounce, 0.3)) Out.Add(HitBoard, Hit, S.Pos);
			}
			if (OverY > 0.0 && OverY < 1.0)
			{
				const double SideY = S.Pos.Y >= 0.0 ? 1.0 : -1.0;
				S.Pos.Y -= SideY * OverY;
				if (const double Hit = ResolveContact(T, S, { 0, -SideY, 0 }, {}, P.BoardBounce, 0.3)) Out.Add(HitBoard, Hit, S.Pos);
			}
		}
	}

	/** One small step (1/240 s or finer for play, 1/120 s is fine for forecasts). */
	inline Contact Step(const Tuning& T, const Pitch& P, State& S, double Dt)
	{
		Contact Out;
		const Vec Before = S.Pos;

		if (S.bGrounded)
		{
			S.Pos.Z = T.Radius;
			S.Vel.Z = 0.0;
			Vec Accel = AirAcceleration(T, S.Vel, { 0.0, 0.0, S.Spin.Z });
			const double Speed = S.Vel.Size2D();

			// Contact patch speed: zero once the ball rolls without slipping.
			const Vec Slip{ S.Vel.X - T.Radius * S.Spin.Y, S.Vel.Y + T.Radius * S.Spin.X, 0.0 };
			const double SlipSpeed = Slip.Size();
			const double Fix = SlipSpeed * 0.4;		// impulse that would stop the slip outright
			const double Rub = std::min(T.Grip * T.Gravity * Dt, Fix);
			if (SlipSpeed > 1e-6)
			{
				const Vec J = Slip * (-Rub / SlipSpeed);
				S.Vel += J;
				S.Spin.X += J.Y * 1.5 / T.Radius;
				S.Spin.Y -= J.X * 1.5 / T.Radius;
			}
			if (Speed > 1e-6)
			{
				const double Slow = std::min(Speed, (T.RollResistance + T.RollDrag * Speed) * Dt);
				const double Keep = 1.0 - Slow / Speed;
				S.Vel.X *= Keep;
				S.Vel.Y *= Keep;
				if (SlipSpeed < 0.4) { S.Spin.X *= Keep; S.Spin.Y *= Keep; }
			}
			S.Vel.X += Accel.X * Dt;
			S.Vel.Y += Accel.Y * Dt;
			S.Spin.Z *= std::exp(-T.SpinDecayTurf * Dt);
			if (S.Vel.Size2D() < T.StopSpeed)
			{
				S.Vel = {};
				S.Spin = {};
			}
			S.Pos += S.Vel * Dt;
		}
		else
		{
			// Midpoint step: accurate enough that 1/120 s and 1/960 s land within a centimetre or two.
			const Vec Down{ 0.0, 0.0, -T.Gravity };
			const Vec A0 = AirAcceleration(T, S.Vel, S.Spin) + Down;
			const Vec Mid = S.Vel + A0 * (0.5 * Dt);
			const Vec A1 = AirAcceleration(T, Mid, S.Spin) + Down;
			S.Pos += Mid * Dt;
			S.Vel += A1 * Dt;
			S.Spin = S.Spin * std::exp(-T.SpinDecayAir * Dt);

			if (S.Pos.Z < T.Radius && S.Vel.Z < 0.0)
			{
				S.Pos.Z = T.Radius;
				const double Impact = -S.Vel.Z;
				Out.Add(HitTurf, ResolveContact(T, S, { 0, 0, 1 }, {}, BounceRestitution(T, Impact), T.Grip), S.Pos);
				if (S.Vel.Z < T.SettleSpeed)
				{
					S.Vel.Z = 0.0;
					S.bGrounded = true;
				}
			}
		}

		CollideWithPitch(T, P, S, Before, Dt, Out);
		if (S.bGrounded && S.Vel.Z > 0.05) S.bGrounded = false;	// a post or a boot can lift it again
		return Out;
	}

	/** Steps a copy forward, calling Visit(time, state, contact) after each step until it returns false. */
	template <typename F>
	void Forecast(const Tuning& T, const Pitch& P, State S, double MaxTime, F&& Visit, double Dt = 1.0 / 120.0)
	{
		for (double Time = Dt; Time <= MaxTime + 1e-9; Time += Dt)
		{
			const Contact Hit = Step(T, P, S, Dt);
			if (!Visit(Time, S, Hit)) return;
		}
	}

	// -----------------------------------------------------------------------------------------
	// Kicks. Each solver works inside what a player can do and never adds pace to reach a target:
	// if the target is out of range the ball drops short.
	// -----------------------------------------------------------------------------------------

	struct Launch
	{
		Vec Vel;
		Vec Spin;
		double Time = 0.0;			// when it gets to the target, or comes down
		bool bReaches = false;
	};

	/** Spin for a kick along Dir: Back > 0 floats the ball, Side > 0 bends a kick along +X towards +Y. */
	inline Vec KickSpin(const Vec& Dir, double Back, double Side)
	{
		const Vec Flat = Normal({ Dir.X, Dir.Y, 0.0 }, { 1, 0, 0 });
		return Vec{ Flat.Y * Back, -Flat.X * Back, Side };
	}

	namespace Detail
	{
		/**
		 * The least value between Low and High that is enough, or High if none is. Miss(value) is negative while it is
		 * too little and grows with it, in metres or m/s. The nearer it is to a straight line, the sooner this is done.
		 */
		template <typename F>
		double FindLeast(double Low, double High, F&& Miss)
		{
			constexpr double Close = 0.01;
			double Over = Miss(High);
			if (Over < 0.0) return High;
			double Under = Miss(Low);
			if (Under >= 0.0) return Low;
			// Along the line between the two ends. An end that stays put counts for half as much each time, or it would hardly close in.
			int LastSide = 0;
			for (int I = 0; I < 16 && Over > Close; ++I)
			{
				const double Mid = High - std::max(0.5 * Over, Over - 0.5 * Close) * (High - Low) / (Over - Under);
				const double Now = Miss(Mid);
				const int Side = Now >= 0.0 ? 1 : -1;
				if (Side > 0) { High = Mid; Over = Now; if (LastSide > 0) Under *= 0.5; }
				else { Low = Mid; Under = Now; if (LastSide < 0) Over *= 0.5; }
				LastSide = Side;
			}
			return High;
		}

		/** Rolls a ball along +X over open grass until it has gone MaxDistance, is down to EndSpeed or MaxTime is up. Share: how much of its pace is already roll. */
		inline State Roll(const Tuning& T, double Speed, double Share, double MaxDistance, double MaxTime, double& Time, double EndSpeed = 0.0)
		{
			Pitch Open;
			Open.HalfLength = Open.BoardX = Open.BoardY = 1e6;
			State S;
			S.Pos = { 0.0, 0.0, T.Radius };
			S.Vel = { Speed, 0.0, 0.0 };
			S.Spin = { 0.0, Speed * Share / T.Radius, 0.0 };
			S.bGrounded = true;
			State End = S;
			Time = 0.0;
			Forecast(T, Open, S, MaxTime, [&](double Now, const State& N, const Contact&)
			{
				End = N;
				Time = Now;
				return N.Pos.X < MaxDistance && N.Vel.X > EndSpeed;
			}, 1.0 / 60.0);
			if (End.Pos.X < MaxDistance && End.Vel.X > EndSpeed) End.Pos += End.Vel * (MaxTime - Time);	// the part of a step left over
			return End;
		}

		inline Launch AlongGround(const Tuning& T, const Vec& Dir, double Speed, double Share)
		{
			Launch Out;
			Out.Vel = Dir * Speed;
			Out.Spin = Vec{ -Dir.Y, Dir.X, 0.0 } * (Speed * Share / T.Radius);
			return Out;
		}
	}

	constexpr double PassRoll = 0.35;	// how much of its pace a pass has as roll when it leaves the boot

	/** Pace for a ball along the ground to arrive after Distance metres still moving at ArriveSpeed. */
	inline Launch SolveGroundPass(const Tuning& T, const Vec& From, const Vec& To, double ArriveSpeed, double MinSpeed, double MaxSpeed)
	{
		const Vec Flat{ To.X - From.X, To.Y - From.Y, 0.0 };
		const double Distance = Flat.Size();
		double Time = 0.0;
		const double Speed = Detail::FindLeast(MinSpeed, MaxSpeed, [&](double Pace)
		{
			const State End = Detail::Roll(T, Pace, PassRoll, Distance, 8.0, Time, ArriveSpeed);
			constexpr double LostPerMetre = 0.25;	// roughly, so that falling short and arriving slowly are one scale
			return End.Pos.X < Distance ? (End.Pos.X - Distance) * LostPerMetre : End.Vel.X - ArriveSpeed;
		});
		const bool bReaches = Detail::Roll(T, Speed, PassRoll, Distance, 8.0, Time).Pos.X >= Distance;
		Launch Out = Detail::AlongGround(T, Normal(Flat, { 1, 0, 0 }), Speed, PassRoll);
		Out.Time = Time;
		Out.bReaches = bReaches;
		return Out;
	}

	/** How far a ball struck along the ground at Speed gets before it is slower than ArriveSpeed, in metres. */
	inline double GroundRange(const Tuning& T, double Speed, double ArriveSpeed)
	{
		Pitch Open;
		Open.HalfLength = Open.BoardX = Open.BoardY = 1e6;
		State S;
		S.Vel = { Speed, 0.0, 0.0 };
		S.Spin = { 0.0, Speed * PassRoll / T.Radius, 0.0 };
		S.bGrounded = true;
		double Range = 0.0;
		Forecast(T, Open, S, 8.0, [&](double, const State& N, const Contact&)
		{
			Range = N.Pos.X;
			return N.Vel.X > ArriveSpeed;
		}, 1.0 / 60.0);
		return Range;
	}

	/**
	 * A touch along the ground that has the ball at To after Time seconds, up to MaxSpeed. It skids off the
	 * boot without spin and holds up, which is what keeps a dribble close.
	 */
	inline Launch SolveTouch(const Tuning& T, const Vec& From, const Vec& To, double Time, double MaxSpeed)
	{
		const Vec Flat{ To.X - From.X, To.Y - From.Y, 0.0 };
		const double Distance = Flat.Size();
		double Low = 0.0, High = MaxSpeed, Taken = 0.0;
		for (int I = 0; I < 12; ++I)
		{
			const double Mid = 0.5 * (Low + High);
			(Detail::Roll(T, Mid, 0.0, 1e6, Time, Taken).Pos.X < Distance ? Low : High) = Mid;
		}
		Launch Out = Detail::AlongGround(T, Normal(Flat, { 1, 0, 0 }), Distance > 0.01 ? High : 0.0, 0.0);
		Out.Time = Time;
		Out.bReaches = High < MaxSpeed;
		return Out;
	}

	namespace Detail
	{
		struct Crossing { double Z = -1.0, Side = 0.0, Time = 0.0, Range = 0.0; bool bReached = false; };

		/** Follows a kick along +X from the origin until it has covered Distance or come down. */
		inline Crossing Follow(const Tuning& T, double Speed, double Angle, double Aim, double Back, double Side, double StartZ, double Distance, double Dt = 1.0 / 120.0)
		{
			Pitch Open;
			Open.HalfLength = Open.BoardX = Open.BoardY = 1e6;
			State S;
			S.Pos = { 0.0, 0.0, StartZ };
			const Vec Dir{ std::cos(Aim), std::sin(Aim), 0.0 };
			S.Vel = Dir * (Speed * std::cos(Angle)) + Vec{ 0, 0, Speed * std::sin(Angle) };
			S.Spin = KickSpin(Dir, Back, Side);
			Crossing Out;
			Vec Last = S.Pos;
			Forecast(T, Open, S, 6.0, [&](double Now, const State& N, const Contact& Hit)
			{
				Out.Time = Now;
				if (N.Pos.X >= Distance)
				{
					const double F = std::clamp((Distance - Last.X) / std::max(1e-6, N.Pos.X - Last.X), 0.0, 1.0);
					Out.Z = Last.Z + (N.Pos.Z - Last.Z) * F;
					Out.Side = Last.Y + (N.Pos.Y - Last.Y) * F;
					Out.bReached = true;
					return false;
				}
				Last = N.Pos;
				Out.Range = N.Pos.X;
				Out.Side = N.Pos.Y;
				return (Hit.Events & HitTurf) == 0;
			}, Dt);
			return Out;
		}

		inline Launch Build(const Vec& Dir, double Aim, double Speed, double Angle, double Back, double Side, const Crossing& End)
		{
			const double C = std::cos(Aim), Si = std::sin(Aim);
			const Vec Turned{ Dir.X * C - Dir.Y * Si, Dir.X * Si + Dir.Y * C, 0.0 };
			Launch Out;
			Out.Vel = Turned * (Speed * std::cos(Angle)) + Vec{ 0, 0, Speed * std::sin(Angle) };
			Out.Spin = KickSpin(Turned, Back, Side);
			Out.Time = End.Time;
			Out.bReaches = End.bReached;
			return Out;
		}
	}

	/** Lofted ball at a chosen launch angle: finds the pace that drops it onto the target, up to MaxSpeed. Steps of 1/60 s are close enough to compare kicks. */
	inline Launch SolveLoft(const Tuning& T, const Vec& From, const Vec& To, double Angle, double Back, double Side, double MaxSpeed, double Dt = 1.0 / 120.0)
	{
		const Vec Flat{ To.X - From.X, To.Y - From.Y, 0.0 };
		const double Distance = std::max(1.0, Flat.Size());
		const Vec Dir = Normal(Flat, { 1, 0, 0 });
		double Speed = MaxSpeed, Aim = 0.0;
		Detail::Crossing End;
		for (int Pass = 0; Pass < 3; ++Pass)
		{
			// The height at the target goes with -1 / pace squared, but for the drag. Short of it, that is the height the arc would have had there.
			const double Found = Detail::FindLeast(-1.0 / 9.0, -1.0 / (MaxSpeed * MaxSpeed), [&](double X)
			{
				End = Detail::Follow(T, std::sqrt(-1.0 / X), Angle, Aim, Back, Side, From.Z, Distance, Dt);
				return End.bReached ? End.Z - To.Z : T.Radius - To.Z - (Distance - End.Range) * std::tan(Angle) * Distance / std::max(0.1, End.Range);
			});
			Speed = std::sqrt(-1.0 / Found);
			End = Detail::Follow(T, Speed, Angle, Aim, Back, Side, From.Z, Distance, Dt);
			if (Side == 0.0) break;
			Aim -= std::atan2(End.Side, End.bReached ? Distance : std::max(1.0, End.Range));
		}
		return Detail::Build(Dir, Aim, Speed, Angle, Back, Side, End);
	}

	/** How far a ball lofted at Speed carries before it comes down, in metres. */
	inline double LoftRange(const Tuning& T, double Speed, double Angle, double Back)
	{
		return Detail::Follow(T, Speed, Angle, 0.0, Back, 0.0, T.Radius, 1e6).Range;
	}

	/** Struck ball at a chosen pace: finds the lowest launch angle that crosses the target height. */
	inline Launch SolveDrive(const Tuning& T, const Vec& From, const Vec& To, double Speed, double Back, double Side, double MaxAngle)
	{
		const Vec Flat{ To.X - From.X, To.Y - From.Y, 0.0 };
		const double Distance = std::max(1.0, Flat.Size());
		const Vec Dir = Normal(Flat, { 1, 0, 0 });
		double Aim = 0.0, Angle = 0.0;
		Detail::Crossing End;
		for (int Pass = 0; Pass < 3; ++Pass)
		{
			// A ball met well above the target can be sent down at it.
			double Low = From.Z > To.Z + 0.3 ? -0.6 : -0.06, High = MaxAngle;
			for (int I = 0; I < 12; ++I)
			{
				const double Mid = 0.5 * (Low + High);
				End = Detail::Follow(T, Speed, Mid, Aim, Back, Side, From.Z, Distance);
				(!End.bReached || End.Z < To.Z ? Low : High) = Mid;
			}
			Angle = High;
			End = Detail::Follow(T, Speed, Angle, Aim, Back, Side, From.Z, Distance);
			if (Side == 0.0) break;
			Aim -= std::atan2(End.Side, End.bReached ? Distance : std::max(1.0, End.Range));
		}
		return Detail::Build(Dir, Aim, Speed, Angle, Back, Side, End);
	}
}
