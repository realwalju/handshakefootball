#include "FootballMoves.h"
#include "BallPlay.h"

FStance FStance::Between(const FStance& A, const FStance& B, float Alpha)
{
	FStance Out;
	Out.Height = FMath::Lerp(A.Height, B.Height, Alpha);
	Out.HipsTurn = FMath::Lerp(A.HipsTurn, B.HipsTurn, Alpha);
	Out.HipsLean = FMath::Lerp(A.HipsLean, B.HipsLean, Alpha);
	Out.HipsTip = FMath::Lerp(A.HipsTip, B.HipsTip, Alpha);
	Out.ChestTurn = FMath::Lerp(A.ChestTurn, B.ChestTurn, Alpha);
	Out.ChestLean = FMath::Lerp(A.ChestLean, B.ChestLean, Alpha);
	Out.ChestTip = FMath::Lerp(A.ChestTip, B.ChestTip, Alpha);
	Out.Spread = FMath::Lerp(A.Spread, B.Spread, Alpha);
	for (int32 i = 0; i < 2; ++i)
	{
		Out.KickArm[i] = FMath::Lerp(A.KickArm[i], B.KickArm[i], Alpha);
		Out.OtherArm[i] = FMath::Lerp(A.OtherArm[i], B.OtherArm[i], Alpha);
	}
	return Out;
}

FStance FMove::At(float Time) const
{
	// Whoever strikes the ball goes through it at full speed; whoever takes it comes to rest there.
	const bool bStrikes = Part != EBallPart::None && Part != EBallPart::Hands && !bMeetsBall;
	const float Gone = FMath::Clamp(Time < 0.f ? 1.f + Time / BackTime : Time / ThroughTime, 0.f, 1.f);
	const float Smooth = FMath::SmoothStep(0.f, 1.f, Gone);
	if (Time < 0.f)
	{
		FStance Out = FStance::Between(Back, Contact, bStrikes ? Gone * Gone : Smooth);
		if (bLeaves) Out.Height = FMath::Lerp(Back.Height, Contact.Height, Smooth);
		return Out;
	}
	FStance Out = FStance::Between(Contact, Through, bStrikes ? Gone * (2.f - Gone) : Smooth);
	if (bLeaves) Out.Height = FMath::Lerp(Contact.Height, Through.Height, FMath::Square(FMath::Min(1.f, Time / ThroughTime)));	// falls
	return Out;
}

namespace
{
	/** Arms the same on both sides, written for the kicking one. */
	FStance Even(float Height, float HipsLean, float ChestLean, const FVector3f& Upper, const FVector3f& Fore, float Spread = 0.f)
	{
		FStance S;
		S.Height = Height;
		S.HipsLean = HipsLean;
		S.ChestLean = ChestLean;
		S.Spread = Spread;
		const FVector3f Mirror(-1.f, 1.f, 1.f);
		S.KickArm[0] = Upper;
		S.KickArm[1] = Fore;
		S.OtherArm[0] = Upper * Mirror;
		S.OtherArm[1] = Fore * Mirror;
		return S;
	}

	/** Laces through the ball: long backswing, the other arm thrown out for balance, chest over the ball. */
	FMove Drive()
	{
		FMove M;
		M.Back = { 86.f, 30.f, 2.f, 10.f, -12.f, -2.f, 12.f,
			{ FVector3f(-0.55f, -0.25f, -0.75f), FVector3f(-0.35f, 0.55f, -0.7f) }, { FVector3f(0.92f, 0.1f, -0.1f), FVector3f(0.75f, 0.55f, 0.3f) } };
		M.Contact = { 82.f, 4.f, -8.f, 12.f, 6.f, 14.f, 16.f,
			{ FVector3f(-0.55f, -0.5f, -0.65f), FVector3f(-0.6f, 0.05f, -0.75f) }, { FVector3f(0.85f, 0.35f, -0.25f), FVector3f(0.5f, 0.85f, 0.05f) } };
		M.Through = { 88.f, -26.f, -12.f, 6.f, 16.f, 22.f, 6.f,
			{ FVector3f(-0.5f, -0.75f, -0.4f), FVector3f(-0.65f, -0.4f, -0.6f) }, { FVector3f(0.5f, 0.75f, -0.35f), FVector3f(-0.3f, 0.9f, 0.05f) } };
		M.BackBoot = { FVector3f(-12.f, -58.f, 54.f), 12.f, 62.f };
		M.ContactBoot = { FVector3f(0.f, -16.f, -5.f), 14.f, 42.f };
		M.ThroughBoot = { FVector3f(10.f, 84.f, 94.f), 0.f, 25.f };
		M.Speed = 2150.f;
		M.Dip = 250.f;
		M.KneeOut = 12.f;
		M.Stand = FVector2f(24.f, -5.f);
		M.Hips = FVector2f(12.f, -36.f);
		M.ThroughTime = 0.19f;
		M.EndTime = 0.3f;
		return M;
	}

	/** Inside of the foot, ankle firm: short backswing, and the boot stays square to the pass. */
	FMove SideFoot()
	{
		FMove M;
		M.Back = { 87.f, 22.f, 4.f, 5.f, -4.f, 8.f, 5.f,
			{ FVector3f(-0.5f, -0.2f, -0.85f), FVector3f(-0.3f, 0.65f, -0.65f) }, { FVector3f(0.7f, 0.05f, -0.7f), FVector3f(0.5f, 0.7f, -0.35f) } };
		M.Contact = { 84.f, 12.f, 0.f, 7.f, 4.f, 12.f, 8.f,
			{ FVector3f(-0.5f, -0.35f, -0.8f), FVector3f(-0.4f, 0.4f, -0.8f) }, { FVector3f(0.7f, 0.25f, -0.65f), FVector3f(0.35f, 0.85f, -0.3f) } };
		M.Through = { 87.f, 0.f, -2.f, 4.f, 8.f, 12.f, 4.f,
			{ FVector3f(-0.5f, -0.5f, -0.7f), FVector3f(-0.45f, 0.2f, -0.85f) }, { FVector3f(0.55f, 0.45f, -0.7f), FVector3f(0.1f, 0.9f, -0.3f) } };
		M.BackBoot = { FVector3f(-14.f, -38.f, 26.f), 45.f, 25.f };
		M.ContactBoot = { FVector3f(-7.f, -15.f, -2.f), 78.f, 6.f };
		M.ThroughBoot = { FVector3f(4.f, 58.f, 30.f), 60.f, 2.f };
		M.Speed = 1250.f;
		M.Dip = 120.f;
		M.KneeOut = 42.f;
		M.Stand = FVector2f(20.f, -3.f);
		M.BackTime = 0.12f;
		M.ThroughTime = 0.14f;
		M.EndTime = 0.18f;
		return M;
	}

	/** Boot under the ball, body leaning away, high finish. */
	FMove Loft()
	{
		FMove M = Drive();
		M.Contact.HipsLean = -14.f;
		M.Contact.ChestLean = -6.f;
		M.Contact.ChestTip = 20.f;
		M.Contact.HipsTip = 16.f;
		M.Through.HipsLean = -16.f;
		M.Through.ChestLean = 2.f;
		M.BackBoot.Toe = FVector3f(-14.f, -50.f, 44.f);
		M.ContactBoot = { FVector3f(-2.f, -11.f, -9.f), 26.f, 34.f };
		M.ThroughBoot = { FVector3f(10.f, 74.f, 100.f), 10.f, 5.f };
		M.Speed = 1600.f;
		M.Dip = 150.f;
		M.KneeOut = 18.f;
		M.Stand = FVector2f(26.f, -14.f);
		M.Hips = FVector2f(14.f, -42.f);
		return M;
	}

	/** A dribbling touch in stride with the front of the boot, or with the side of it if the ball is to go off to one. */
	FMove Nudge(float Outward)
	{
		FMove M;
		M.bWholeBody = false;
		M.ContactBoot = { FVector3f(0.f, -15.f, -5.f), -12.f, 28.f };
		M.ThroughBoot = { FVector3f(-9.f, 52.f, 12.f), -4.f, 10.f };
		if (Outward > 25.f)
		{
			M.ContactBoot = { FVector3f(4.f, -14.f, -4.f), -30.f - 0.6f * FMath::Min(Outward, 80.f), 20.f };
			M.ThroughBoot = { FVector3f(-6.f, 34.f, 12.f), -40.f, 15.f };
		}
		else if (Outward < -25.f)
		{
			M.ContactBoot = { FVector3f(-6.f, -14.f, -3.f), 25.f + 0.6f * FMath::Min(-Outward, 80.f), 8.f };
			M.ThroughBoot = { FVector3f(-2.f, 34.f, 12.f), 40.f, 5.f };
		}
		M.Speed = 820.f;
		M.Dip = 60.f;
		M.KneeOut = 4.f;
		M.Lead = 0.17f;
		M.BackTime = 0.17f;
		M.ThroughTime = 0.1f;
		M.EndTime = 0.1f;
		return M;
	}

	/** First touch: the inside of the foot waits for the ball and gives way with it. */
	FMove Cushion()
	{
		FMove M = SideFoot();
		M.Back = M.Contact;
		M.Back.HipsTurn = 16.f;
		M.Through = M.Contact;
		M.Through.Height = 86.f;
		M.BackBoot = { FVector3f(-8.f, 34.f, 16.f), 74.f, 0.f };
		M.ContactBoot = { FVector3f(-7.f, -15.f, 0.f), 74.f, 0.f };
		M.ThroughBoot = { FVector3f(-10.f, 14.f, 6.f), 60.f, 0.f };
		M.bMeetsBall = true;
		M.Speed = -220.f;
		M.Dip = 40.f;
		M.KneeOut = 38.f;
		M.Hips = FVector2f(6.f, -44.f);
		M.Stand = FVector2f(22.f, -34.f);
		M.BackTime = 0.09f;
		M.ThroughTime = 0.16f;
		M.EndTime = 0.18f;
		return M;
	}

	/** The thigh comes up under a dropping ball and sinks with it. The knee follows from the ball's height. */
	FMove ThighUp()
	{
		FMove M;
		M.Part = EBallPart::Thigh;
		M.Contact = Even(87.f, -6.f, 6.f, FVector3f(-0.8f, 0.05f, -0.55f), FVector3f(-0.5f, 0.75f, -0.3f));
		M.Contact.HipsTip = M.Contact.ChestTip = 5.f;
		M.Back = M.Through = M.Contact;
		M.Back.ChestLean = 2.f;
		M.Through.ChestLean = 14.f;
		M.BackBoot = { FVector3f(-9.f, 4.f, 24.f), 0.f, 30.f };
		M.ThroughBoot = { FVector3f(-9.f, 14.f, 4.f), 5.f, 10.f };
		M.bMeetsBall = true;
		M.Speed = -60.f;
		M.Dip = 60.f;
		M.KneeOut = 4.f;
		M.Hips = FVector2f(8.6f, -30.f);
		M.Stand = FVector2f(18.f, -28.f);
		M.BackTime = 0.12f;
		M.ThroughTime = 0.2f;
		M.EndTime = 0.2f;
		return M;
	}

	/** Chest out and arms wide to meet the ball, then it gives way and closes over it. */
	FMove ChestOut()
	{
		FMove M;
		M.Part = EBallPart::Chest;
		M.Back = Even(86.f, -2.f, 0.f, FVector3f(-0.75f, 0.f, -0.6f), FVector3f(-0.5f, 0.7f, -0.2f));
		M.Contact = Even(84.f, -12.f, -22.f, FVector3f(-0.9f, -0.2f, -0.35f), FVector3f(-0.65f, 0.55f, 0.15f));
		M.Through = Even(80.f, 0.f, 12.f, FVector3f(-0.75f, 0.1f, -0.6f), FVector3f(-0.3f, 0.85f, -0.3f));
		M.bMeetsBall = true;
		M.Reach = 30.f;
		M.BackTime = 0.16f;
		M.ThroughTime = 0.2f;
		M.EndTime = 0.26f;
		return M;
	}

	/** Back arched, arms out in front, then the forehead goes through the ball and the arms are pulled back. */
	FMove Nod()
	{
		FMove M;
		M.Part = EBallPart::Head;
		M.Back = Even(78.f, 4.f, -30.f, FVector3f(-0.75f, 0.45f, -0.3f), FVector3f(-0.3f, 0.85f, 0.4f));
		M.Contact = Even(88.f, -4.f, 12.f, FVector3f(-0.75f, -0.25f, -0.55f), FVector3f(-0.45f, 0.75f, -0.2f));
		M.Through = Even(80.f, 6.f, 38.f, FVector3f(-0.65f, -0.6f, -0.45f), FVector3f(-0.6f, 0.25f, -0.7f));
		M.Air[0] = { FVector3f(-10.f, -50.f, -50.f), 0.f, 60.f };
		M.Air[1] = { FVector3f(9.f, -14.f, -72.f), 0.f, 45.f };
		M.Land[0] = M.Land[1] = { FVector3f::ZeroVector, 6.f, 10.f };	// under him or in his stride
		M.Reach = 42.f;
		return M;
	}

	/** A long step into the tackle: low hips, the back leg bent, the boot prodding past the ball. */
	FMove Poke()
	{
		FMove M;
		M.Back = Even(80.f, 6.f, 16.f, FVector3f(-0.8f, 0.05f, -0.55f), FVector3f(-0.55f, 0.75f, -0.1f));
		M.Contact = Even(68.f, -10.f, 14.f, FVector3f(-0.9f, -0.1f, -0.35f), FVector3f(-0.75f, 0.6f, 0.f));
		M.Contact.HipsTurn = -14.f;
		M.Contact.ChestTip = 10.f;
		M.Through = Even(74.f, 0.f, 22.f, FVector3f(-0.8f, 0.05f, -0.55f), FVector3f(-0.5f, 0.8f, -0.25f));
		M.BackBoot = { FVector3f(-9.f, 26.f, 14.f), 5.f, 8.f };
		M.ContactBoot = { FVector3f(-2.f, -16.f, -5.f), 28.f, 6.f };
		M.ThroughBoot = { FVector3f(-6.f, 66.f, 6.f), 15.f, 4.f };
		M.Speed = 900.f;
		M.Dip = 40.f;
		M.KneeOut = 14.f;
		M.Hips = FVector2f(6.f, -62.f);
		M.Stand = FVector2f(16.f, -78.f);
		M.Reach = 42.f;
		M.BackTime = 0.11f;
		M.ThroughTime = 0.12f;
		M.EndTime = 0.22f;
		return M;
	}

	/** The leading boot of a slide. The rest of the body comes from a clip. */
	FMove SlideIn()
	{
		FMove M;
		M.bWholeBody = false;
		M.ContactBoot = { FVector3f(-2.f, -17.f, -3.f), 12.f, -6.f };
		M.ThroughBoot = { FVector3f(-4.f, 86.f, 9.f), 4.f, 10.f };
		M.Speed = 900.f;
		M.Dip = 20.f;
		M.KneeOut = 6.f;
		M.Hips = FVector2f(4.f, -92.f);
		M.Reach = 45.f;
		M.Lead = 0.22f;
		M.BackTime = 0.22f;
		M.ThroughTime = 0.14f;
		M.EndTime = 0.2f;
		return M;
	}

	/** A dropped shoulder one way before going the other. */
	FMove DropShoulder()
	{
		FMove M;
		M.Part = EBallPart::None;
		M.Back = Even(84.f, 6.f, 14.f, FVector3f(-0.6f, 0.f, -0.75f), FVector3f(-0.3f, 0.75f, -0.45f));
		M.Contact = Even(72.f, 8.f, 20.f, FVector3f(-0.85f, 0.05f, -0.45f), FVector3f(-0.6f, 0.7f, -0.05f));
		M.Contact.HipsTip = -9.f;
		M.Contact.ChestTip = -26.f;
		M.Contact.ChestTurn = 24.f;
		M.Contact.HipsTurn = 8.f;
		M.Through = Even(80.f, 10.f, 24.f, FVector3f(-0.65f, 0.f, -0.7f), FVector3f(-0.35f, 0.75f, -0.4f));
		M.Through.HipsTip = 8.f;
		M.Through.ChestTip = 14.f;
		M.Through.ChestTurn = -16.f;
		M.Hips = FVector2f::ZeroVector;
		M.BackTime = 0.13f;
		M.ThroughTime = 0.17f;
		M.EndTime = 0.2f;
		return M;
	}

	/** Knocked off balance: pitched over the feet with the arms flung out. */
	FMove Reel()
	{
		FMove M;
		M.Part = EBallPart::None;
		M.Back = Even(82.f, 4.f, 8.f, FVector3f(-0.7f, 0.2f, -0.6f), FVector3f(-0.45f, 0.8f, 0.f));
		M.Contact = Even(70.f, 20.f, 44.f, FVector3f(-0.85f, 0.45f, 0.f), FVector3f(-0.5f, 0.85f, 0.1f));
		M.Contact.ChestTip = -12.f;
		M.Contact.ChestTurn = -18.f;
		M.Through = Even(80.f, 12.f, 24.f, FVector3f(-0.8f, 0.1f, -0.5f), FVector3f(-0.5f, 0.75f, -0.2f));
		M.BackTime = 0.13f;
		M.ThroughTime = 0.26f;
		M.EndTime = 0.3f;
		return M;
	}

	/** Gloves behind the ball, standing. Down with the knees bent for a low one, off the toes for a high one. */
	FMove Catch(float Height)
	{
		const FStance Low = Even(54.f, 34.f, 66.f, FVector3f(-0.3f, 0.8f, -0.5f), FVector3f(-0.05f, 0.75f, -0.65f), 8.f);
		const FStance Middle = Even(82.f, 6.f, 14.f, FVector3f(-0.35f, 0.45f, -0.8f), FVector3f(-0.05f, 0.95f, 0.2f), 6.f);
		const FStance High = Even(90.f, -2.f, -4.f, FVector3f(-0.35f, 0.5f, 0.8f), FVector3f(0.05f, 0.35f, 0.95f), 3.f);
		FMove M;
		M.Part = EBallPart::Hands;
		M.Contact = Height < 100.f ? FStance::Between(Low, Middle, FMath::GetRangePct(14.f, 100.f, FMath::Max(Height, 14.f)))
			: FStance::Between(Middle, High, FMath::GetRangePct(130.f, 195.f, FMath::Clamp(Height, 130.f, 195.f)));
		M.Back = FStance::Between(FootballMoves::KeeperReady(), M.Contact, 0.3f);
		M.Through = FStance::Between(M.Contact, Middle, 0.6f);
		M.Hips = FVector2f(0.f, Height < 100.f ? -50.f : FMath::GetMappedRangeValueClamped(FVector2f(130.f, 200.f), FVector2f(-44.f, -18.f), Height));
		M.Air[0] = { FVector3f(-9.f, -12.f, -80.f), 4.f, 50.f };
		M.Air[1] = { FVector3f(9.f, 22.f, -52.f), 4.f, 30.f };
		M.Land[0] = M.Land[1] = { FVector3f::ZeroVector, 6.f, 10.f };
		M.Reach = 40.f;
		M.BackTime = 0.18f;
		M.ThroughTime = 0.2f;
		M.EndTime = 0.3f;
		return M;
	}

	/** Overarm: chest open and the weight back, then through. The hands follow the ball. */
	FMove Throw()
	{
		FMove M;
		M.Part = EBallPart::Hands;
		M.Back = { 86.f, 16.f, -4.f, 0.f, 34.f, -10.f, 6.f,
			{ FVector3f(-0.85f, -0.3f, 0.3f), FVector3f(-0.2f, -0.3f, 0.9f) }, { FVector3f(0.5f, 0.8f, 0.f), FVector3f(0.15f, 0.95f, 0.15f) } };
		M.Contact = { 84.f, -4.f, 4.f, 0.f, -10.f, 12.f, 8.f,
			{ FVector3f(-0.75f, 0.35f, 0.55f), FVector3f(-0.25f, 0.55f, 0.8f) }, { FVector3f(0.6f, 0.15f, -0.75f), FVector3f(0.3f, 0.7f, -0.6f) } };
		M.Through = { 82.f, -14.f, 10.f, 0.f, -36.f, 30.f, 4.f,
			{ FVector3f(-0.1f, 0.9f, -0.35f), FVector3f(0.35f, 0.7f, -0.6f) }, { FVector3f(0.65f, -0.45f, -0.6f), FVector3f(0.45f, 0.4f, -0.8f) } };
		M.Reach = 0.f;
		M.BackTime = 0.12f;
		M.ThroughTime = 0.2f;
		M.EndTime = 0.28f;
		return M;
	}

	/** The softer the kick, the lower the boot finishes. */
	FMove Weighted(FMove M, float Power)
	{
		M.ThroughBoot.Toe *= FVector3f(1.f, FMath::Lerp(0.8f, 1.f, Power), FMath::Lerp(0.45f, 1.f, Power));
		return M;
	}

	/**
	 * For a volley the leg comes up to the ball, stretched, and the body falls away from it. The higher the ball,
	 * the more the leg comes round from the side with the knee turned out, over a body tipped the other way.
	 */
	FMove OffTheGround(FMove M, float Height)
	{
		const float Above = FMath::Clamp(Height - 14.f, 0.f, 90.f);
		const float Round = FMath::Max(0.f, Above - 25.f) / 65.f;
		M.Hips += FVector2f(30.f * Round, -0.5f * Above + 24.f * Round);
		M.Stand += FVector2f(22.f * Round, -0.3f * Above);
		M.Reach += 0.25f * Above;
		M.Contact.HipsLean -= 0.25f * Above - 10.f * Round;
		M.Contact.ChestLean -= 0.25f * Above - 14.f * Round;
		M.Through.HipsLean -= 0.2f * Above;
		M.Back.HipsTurn += 14.f * Round;
		M.Back.HipsTip += 12.f * Round;
		M.Back.ChestTip += 16.f * Round;
		M.Contact.HipsTip += 26.f * Round;
		M.Contact.ChestTip += 34.f * Round;
		M.Through.HipsTip += 14.f * Round;
		M.Through.ChestTip += 20.f * Round;
		M.BackBoot.Toe += FVector3f(-26.f, 14.f, 16.f) * Round;
		M.ThroughBoot.Toe += FVector3f(42.f, -20.f, -8.f) * Round;
		M.KneeOut += 48.f * Round;
		M.ContactBoot.Down *= 1.f - Above / 130.f;
		M.Dip = FMath::Lerp(M.Dip, -200.f, FMath::Min(1.f, Above / 40.f));
		return M;
	}

	FMove PickTouch(const FMeetingBall& Ball)
	{
		if (Ball.Height > BallReach::Thigh) return ChestOut();
		if (Ball.Height > BallReach::Foot) return ThighUp();
		return Ball.Closing > 450.f ? Cushion() : Nudge(Ball.Outward);
	}
}

FMove FootballMoves::Pick(const FBallAction& Action, const FMeetingBall& Ball)
{
	switch (Action.Motion)
	{
	case EFootballerMotion::Kick: return OffTheGround(Weighted(Action.Kind == EKickKind::Shoot ? Drive() : SideFoot(), Action.Power), Ball.Height);
	case EFootballerMotion::Lob: return OffTheGround(Weighted(Loft(), Action.Power), Ball.Height);
	case EFootballerMotion::Header: return Nod();
	case EFootballerMotion::StandTackle: return Poke();
	case EFootballerMotion::SlideTackle: return SlideIn();
	case EFootballerMotion::Fall: return Fall();
	case EFootballerMotion::Block: return Catch(Ball.Height);
	case EFootballerMotion::ThrowRelease: return Throw();
	default: return PickTouch(Ball);
	}
}

const FMove& FootballMoves::Feint()
{
	static const FMove Move = DropShoulder();
	return Move;
}

const FMove& FootballMoves::Stagger()
{
	static const FMove Move = Reel();
	return Move;
}

const FMove& FootballMoves::Fall()
{
	static const FMove Move = []
	{
		FMove M;
		M.Part = EBallPart::None;
		M.bLeaves = true;
		M.Back = Even(83.f, 14.f, 28.f, FVector3f(-0.6f, 0.5f, -0.5f), FVector3f(-0.2f, 0.95f, 0.3f));
		// Palms down first, then the elbows give as the legs trail behind.
		M.Contact = Even(36.f, 60.f, 68.f, FVector3f(-0.35f, 0.9f, 0.3f), FVector3f(0.15f, 0.95f, -0.25f));
		M.Through = Even(18.f, 82.f, 80.f, FVector3f(-0.5f, 0.38f, -0.8f), FVector3f(0.15f, 0.42f, 0.9f));
		M.Air[0] = { FVector3f(-10.f, -20.f, -77.f), 5.f, 22.f };
		M.Air[1] = { FVector3f(14.f, -6.f, -72.f), 8.f, 24.f };
		M.Land[0] = { FVector3f(-12.f, 0.f, -83.f), 6.f, 5.f };
		M.Land[1] = { FVector3f(16.f, -6.f, -80.f), 8.f, 6.f };
		M.BackTime = 0.31f;
		M.ThroughTime = 0.14f;
		M.EndTime = 0.22f;
		return M;
	}();
	return Move;
}

const FMove& FootballMoves::Cocked()
{
	static const FMove Move = []
	{
		FMove M = Drive();
		M.BackBoot = { FVector3f(-13.f, -46.f, 34.f), 14.f, 52.f };
		return M;
	}();
	return Move;
}

const FMove& FootballMoves::Dive()
{
	static const FMove Move = []
	{
		FMove M;
		M.Part = EBallPart::Hands;
		M.Back = Even(62.f, 14.f, 26.f, FVector3f(-0.7f, 0.4f, -0.5f), FVector3f(-0.4f, 0.85f, 0.1f), 10.f);
		M.Back.HipsTip = -12.f;
		M.Back.ChestTip = -20.f;
		M.Contact = Even(90.f, 0.f, 0.f, FVector3f(-0.3f, 0.25f, 0.9f), FVector3f(0.f, 0.2f, 0.97f));
		M.Through = Even(17.f, 4.f, 10.f, FVector3f(-0.3f, 0.35f, 0.9f), FVector3f(0.f, 0.5f, 0.85f));
		M.Through.HipsTip = -84.f;
		M.Through.ChestTip = -78.f;
		M.Air[0] = { FVector3f(-5.f, -16.f, -84.f), 0.f, 60.f };
		M.Air[1] = { FVector3f(9.f, 14.f, -62.f), 0.f, 45.f };
		M.Land[0] = { FVector3f(-6.f, 8.f, -80.f), 0.f, 50.f };
		M.Land[1] = { FVector3f(12.f, 26.f, -58.f), 0.f, 40.f };
		M.bLeaves = true;
		M.BackTime = 0.22f;
		return M;
	}();
	return Move;
}

const FStance& FootballMoves::WindUp()
{
	static const FStance Stance = Drive().Back;
	return Stance;
}

const FStance& FootballMoves::KeeperReady()
{
	static const FStance Stance = Even(72.f, 14.f, 30.f, FVector3f(-0.65f, 0.4f, -0.65f), FVector3f(-0.35f, 0.9f, 0.15f), 14.f);
	return Stance;
}

const FStance& FootballMoves::Jockey()
{
	static const FStance Stance = Even(79.f, 10.f, 20.f, FVector3f(-0.75f, 0.05f, -0.65f), FVector3f(-0.5f, 0.75f, -0.35f), 6.f);
	return Stance;
}

const FStance& FootballMoves::ArmsUp()
{
	static const FStance Stance = Even(91.f, -4.f, -8.f, FVector3f(-0.8f, 0.15f, 0.55f), FVector3f(-0.35f, 0.25f, 0.9f));
	return Stance;
}

const FStance& FootballMoves::Wings()
{
	static const FStance Stance = Even(88.f, 2.f, 4.f, FVector3f(-1.f, 0.f, 0.05f), FVector3f(-0.98f, 0.1f, 0.1f));
	return Stance;
}

/** Hands on hips, head down. */
const FStance& FootballMoves::Slump()
{
	static const FStance Stance = Even(90.f, 2.f, 14.f, FVector3f(-0.65f, -0.35f, -0.7f), FVector3f(0.5f, 0.35f, -0.6f));
	return Stance;
}
