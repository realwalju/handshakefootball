#include "TouchlineAnimInstance.h"
#include "AnimMath.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

using namespace AnimMath;

static TAutoConsoleVariable<float> CVarSearchInterval(TEXT("td.Anim.SearchInterval"), 0.12f, TEXT("Seconds between looks for a better motion clip"));
static TAutoConsoleVariable<float> CVarKeep(TEXT("td.Anim.Keep"), 0.25f, TEXT("How much better another clip must be to leave the one playing"));
static TAutoConsoleVariable<float> CVarBlend(TEXT("td.Anim.Blend"), 0.08f, TEXT("Half-life of the change from one clip to the next, s"));
static TAutoConsoleVariable<float> CVarSwivel(TEXT("td.Anim.Swivel"), 0.07f, TEXT("Half-life of the body catching up with the capsule's heading, s"));
static TAutoConsoleVariable<float> CVarSlack(TEXT("td.Anim.Slack"), 26.f, TEXT("How far a planted boot may trail its animation before it steps, cm"));

void FTouchlineAnimProxy::PreUpdate(UAnimInstance* Instance, float DeltaSeconds)
{
	FAnimInstanceProxy::PreUpdate(Instance, DeltaSeconds);
	Library = CastChecked<UTouchlineAnimInstance>(Instance)->Library;
	const AFootballerCharacter* Player = Cast<AFootballerCharacter>(Instance->TryGetPawnOwner());
	const AMatchReferee* Referee = Player ? nullptr : Cast<AMatchReferee>(Instance->GetOwningActor());
	if (!Library || (!Player && !Referee)) return;

	const FVector Before = Mesh.GetLocation(), VelocityBefore = Velocity;
	Mesh = Instance->GetSkelMeshComponent()->GetComponentTransform();
	const bool bWasBooked = bBooked;
	bBooked = Player && Player->bBeingBooked;
	bJumpedAway |= bBooked != bWasBooked;
	Velocity = Referee ? Referee->GetVelocity() : bBooked ? Player->DesiredVelocityCm : Player->GetVelocity();
	bJumpedAway |= FVector::Dist2D(Before, Mesh.GetLocation()) > 40.f + 2.f * Velocity.Size2D() * DeltaSeconds;
	const FVector Pushed = bJumpedAway ? FVector::ZeroVector : ((Velocity - VelocityBefore) / FMath::Max(DeltaSeconds, 0.004f)).GetClampedToMaxSize2D(1500.0);
	Push = FMath::Lerp(Pushed, Push, static_cast<double>(Fade(0.09f, DeltaSeconds)));
	PendingTime += DeltaSeconds;

	if (Referee || bBooked)
	{
		Signal = Referee ? Referee->GetSignal() : FRefereeSignal();
		const AActor* Athlete = Instance->GetOwningActor();
		EyesOn = Referee ? Referee->GetFocus() : Athlete->GetActorLocation() + Athlete->GetActorForwardVector() * 170.f + FVector(0.f, 0.f, 12.f);
		NextMood = bBooked ? &FootballMoves::Slump() : nullptr;
		NextMoodShare = bBooked ? 0.55f : 0.f;
		Action = FBallAction();
		Motion = EFootballerMotion::None;
		bNewMotion = bNewAction = bCarries = false;
		WindUp = 0.f;
		SearchTimer -= DeltaSeconds;
		bSearch |= bJumpedAway || SearchTimer <= 0.f || FVector::Dist2D(Velocity, WantedBefore) > 120.f;
		if (bSearch)
		{
			SearchTimer = CVarSearchInterval.GetValueOnGameThread();
			WantedBefore = Velocity;
			Path.Reset();
			for (float Time : FMotionQuery::Times)
			{
				Path.Emplace(Athlete->GetActorQuat(), Athlete->GetActorLocation() + Velocity * Time);
			}
		}
		return;
	}

	const FBallAction& Next = Player->BallAction;
	bNewAction |= Next.IsActive() && (!Action.IsActive() || Next.Motion != Action.Motion || Next.Age < Action.Age);
	Action = Next;
	bNewMotion |= !Next.IsActive() && Player->CurrentMotion != Motion;
	Motion = Player->CurrentMotion;
	MotionLeft = Player->MotionTimer;
	DiveTo = FVector(Mesh.GetLocation().X, Player->DiveTargetYCm, 0.0);
	DiveDelay = Player->DiveDelay;
	WindUp = Player->IsDown() ? 0.f : Player->WindUpPower;
	const ATouchlineGameMode* Match = Player->GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	if (const AFootballBall* MatchBall = Match ? Match->GetBall() : nullptr)
	{
		Ball = MatchBall->GetActorLocation();
		BallVelocity = MatchBall->GetBallVelocity();
		const bool bMayCarry = Player->Attributes.Role == EPlayerRole::GK || MatchBall->bInHands || Motion == EFootballerMotion::ThrowIn || Motion == EFootballerMotion::ThrowRelease;
		bCarries = bMayCarry && MatchBall->OwnerPlayer == Player && Ball.Z > 55.0 && FVector::Dist2D(Ball, Mesh.GetLocation()) < 80.0;
		PickMood(*Player, *Match);
		Glance(*Player, *Match, DeltaSeconds);
	}

	SearchTimer -= DeltaSeconds;
	const FVector Wanted = Player->DesiredVelocityCm;
	const bool bNewCourse = FVector::Dist2D(Wanted, WantedBefore) > 150.f;
	bSearch |= SearchTimer <= 0.f || bNewCourse || bJumpedAway;
	if (bSearch || Move || bFromMove) Player->PredictPath(FMotionQuery::Times, Path);	// a move may end, and the run go on, at any moment
	if (bSearch)
	{
		SearchTimer = CVarSearchInterval.GetValueOnGameThread();
		WantedBefore = Wanted;
	}
}

bool FTouchlineAnimProxy::Evaluate(FPoseContext& Output)
{
	Output.ResetToRefPose();
	const FBoneContainer& Container = Output.Pose.GetBoneContainer();
	if (!Library) return true;
	if (Container.GetSerialNumber() != MappedSerial) MapBones(Container);

	const float Dt = FMath::Min(PendingTime, 0.1f);
	PendingTime = 0.f;
	SinceSwitch += Dt;
	TurnBody(Dt);
	if (!bBooked) FollowAction(Dt);
	if (bSearch || bFromMove) ChooseClip();
	PlayClip(Dt);
	PlaceFeet(Dt);
	if (Signal.PointWeight > 0.f || Signal.Reach > 0.f) SignalFoul();
	else ReachForBall(Dt);
	StayAboveTurf(Dt);
	LookAtBall(Dt);

	for (int32 Bone = 0; Bone < BoneCount; ++Bone)
	{
		if (Compact[Bone] == INDEX_NONE) continue;
		FTransform& Local = Output.Pose[FCompactPoseBoneIndex(Compact[Bone])];
		Local.SetRotation(FQuat(Pose.Rotation[Bone]));
		if (Bone == Body::Pelvis) Local.SetLocation(FVector(Pose.Pelvis));
	}
	return true;
}

void FTouchlineAnimProxy::MapBones(const FBoneContainer& Container)
{
	MappedSerial = Container.GetSerialNumber();
	const TArray<FName>& Names = Library->GetBones();
	BoneCount = Names.Num();
	for (int32 Bone = 0; Bone < BoneCount; ++Bone)
	{
		const int32 MeshBone = Container.GetPoseBoneIndexForBoneName(Names[Bone]);
		Compact[Bone] = MeshBone == INDEX_NONE ? INDEX_NONE : Container.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshBone)).GetInt();
		FString Other = Names[Bone].ToString();
		if (!Other.ReplaceInline(TEXT("_l"), TEXT("_r"))) Other.ReplaceInline(TEXT("_r"), TEXT("_l"));
		Twin[Bone] = Names.IndexOfByKey(FName(*Other));
	}
	for (int32 Bone = 0; Bone < Body::Num; ++Bone)
	{
		const FCompactPoseBoneIndex Index(Compact[Bone]);
		Offset[Bone] = FVector3f(Container.GetRefPoseTransform(Index).GetLocation());
		Parent[Bone] = INDEX_NONE;
		const int32 Above = Container.GetParentBoneIndex(Index).GetInt();
		for (int32 Other = 0; Other < Bone; ++Other)
		{
			if (Compact[Other] == Above) Parent[Bone] = Other;
		}
		const FQuat4f Local(Container.GetRefPoseTransform(Index).GetRotation());
		Rest[Bone] = Parent[Bone] == INDEX_NONE ? Local : Rest[Parent[Bone]] * Local;
	}
}

/** The body follows the capsule's heading a moment late, and turns with the clip in between. */
void FTouchlineAnimProxy::TurnBody(float Dt)
{
	const float Heading = FMath::DegreesToRadians(static_cast<float>(Mesh.Rotator().Yaw));
	const float ClipTurn = Library->RootVelocity(Clip, Frame).Z * Rate * Dt;
	Swivel = bJumpedAway ? 0.f : FMath::UnwindRadians(Swivel + HeadingBefore - Heading);
	HeadingBefore = Heading;
	BodyTurn = -Swivel;
	Swivel += ClipTurn;
	Settle(Swivel, SwivelSpeed, CVarSwivel.GetValueOnAnyThread(), Dt);
	BodyTurn += Swivel - ClipTurn;

	const FVector Local = Mesh.InverseTransformVector(Velocity);
	Speed = Turned(FVector2f(Local.X, Local.Y), -Swivel);
}

FMotionQuery FTouchlineAnimProxy::Ask() const
{
	// The fastest clip runs at 7 m/s; beyond that the same strides are taken longer and quicker.
	const float Squash = FMath::Min(1.f, 700.f / FMath::Max(1.f, Speed.Size()));
	FMotionQuery Query;
	for (int32 i = 0; i < FMotionQuery::Horizons; ++i)
	{
		const FVector Position = Mesh.InverseTransformPosition(Path[i].GetLocation());
		const FVector Facing = Mesh.InverseTransformVectorNoScale(Path[i].GetRotation().GetForwardVector());
		Query.Position[i] = Turned(FVector2f(Position.X, Position.Y), -Swivel) * Squash;
		Query.Facing[i] = Turned(FVector2f(Facing.X, Facing.Y), -Swivel);
	}
	Query.Velocity = Speed * Squash;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		if (bFromMove)
		{
			// No clip has a boot up at the hips. What counts is which one comes down in front.
			const FQuat4f Back(Up, -Swivel);
			Query.Toe[Side] = Back.RotateVector(FVector3f(Mesh.InverseTransformPosition(ToeShown[Side])));
			Query.Toe[Side].Z = FMath::Min(Query.Toe[Side].Z, 15.f);
			Query.ToeVelocity[Side] = bLegChanged[Side] && !Feet[Side].bPlanted ? FVector3f::ZeroVector
				: Back.RotateVector(FVector3f(Mesh.InverseTransformVector(ToeSpeed[Side] - Velocity)));
			continue;
		}
		Query.Toe[Side] = Library->ToePosition(Clip, Frame, Side);
		Query.ToeVelocity[Side] = Library->ToeVelocity(Clip, Frame, Side);
	}
	return Query;
}

void FTouchlineAnimProxy::ChooseClip()
{
	bSearch = false;
	const FMotionQuery Query = Ask();
	int32 BestClip;
	float BestFrame;
	const float Best = Library->Search(Query, BestClip, BestFrame);
	if (bJumpedAway)
	{
		bJumpedAway = false;
		bSnap = true;
		Clip = BestClip;
		Frame = BestFrame;
		auto Clear = [](auto& List) { for (FVector3f& Each : List) Each = FVector3f::ZeroVector; };
		Clear(Bend);
		Clear(BendSpeed);
		Clear(Lag);
		Clear(LagSpeed);
		PelvisGap = PelvisGapSpeed = FVector3f::ZeroVector;
		Feet[0] = Feet[1] = FFootHold();
		SwivelSpeed = 0.f;
		Move = nullptr;
		Swings[0] = Swings[1] = FBootSwing();
		bLegChanged[0] = bLegChanged[1] = bNewPlan = bStanding = bCocked = bDiving = bSliding = bMirrored = bFromMove = false;
		HeightLag = HeightLagSpeed = MoodShare = PlayUntil = Grip[0] = Grip[1] = 0.f;
		HipsShift = HipsShiftSpeed = FVector::ZeroVector;
		return;
	}
	if (PlayUntil > 0.f) return;

	const FMotionClip& Playing = Library->GetClip(Clip);
	const bool bEnding = bFromMove || (!Playing.bLoop && Frame > Playing.Length() - 6.f);
	bFromMove = false;
	const bool bSamePlace = BestClip == Clip && FMath::Abs(BestFrame - Frame) < 5.f;
	const float Current = Library->Cost(Query, Clip, Frame);
	if (bEnding || (!bSamePlace && Best + CVarKeep.GetValueOnAnyThread() < Current && (SinceSwitch > 0.15f || Current > 4.f)))
	{
		SwitchTo(BestClip, BestFrame, false);
	}
}

/** A frame of a clip as it is, or as its mirror image. */
void FTouchlineAnimProxy::SampleClip(int32 AtClip, float AtFrame, bool bInMirror, FMotionPose& Out) const
{
	if (!bInMirror)
	{
		Library->Sample(AtClip, AtFrame, Out);
		return;
	}
	FMotionPose Seen;
	Library->Sample(AtClip, AtFrame, Seen);
	Out.Pelvis = Seen.Pelvis * FVector3f(-1.f, 1.f, 1.f);
	for (int32 Bone = 0; Bone < BoneCount; ++Bone)
	{
		// Limbs hang on the skeleton in mirror image already. Whatever joins the trunk is turned over in the mesh's space.
		const int32 Other = Twin[Bone];
		Out.Rotation[Bone] = Seen.Rotation[Other];
		if (Bone >= Body::Num || (Other != Bone && Parent[Bone] != Parent[Other])) continue;
		const FQuat4f Above = Parent[Bone] == INDEX_NONE ? FQuat4f::Identity : Rest[Parent[Bone]];
		const FQuat4f Turn = Above * Seen.Rotation[Other] * Rest[Other].Inverse();
		Out.Rotation[Bone] = Above.Inverse() * FQuat4f(Turn.X, -Turn.Y, -Turn.Z, Turn.W) * Rest[Bone];
	}
}

/** Starts another clip from the present pose: the difference, and the speed at which it was changing, dies away. */
void FTouchlineAnimProxy::SwitchTo(int32 NewClip, float NewFrame, bool bInMirror)
{
	FMotionPose From, FromNext, To, ToNext;
	SampleClip(Clip, Frame, bMirrored, From);
	SampleClip(Clip, Frame + 1.f, bMirrored, FromNext);
	SampleClip(NewClip, NewFrame, bInMirror, To);
	SampleClip(NewClip, NewFrame + 1.f, bInMirror, ToNext);
	const float PerSecond = UMotionLibrary::FrameRate * Rate;
	if (bNewPlan) bLegChanged[0] = bLegChanged[1] = true;	// they hang on hips that are picked up from the screen
	for (int32 Bone = 0; Bone < BoneCount; ++Bone)
	{
		// What a move has moved is picked up from the screen, not from the clip underneath.
		if (Bone < Body::ThighL ? bNewPlan : Bone < Body::Num && bLegChanged[Bone >= Body::ThighR])
		{
			Bend[Bone] = BendSpeed[Bone] = FVector3f::ZeroVector;
			continue;
		}
		const FQuat4f Shown = FQuat4f::MakeFromRotationVector(Bend[Bone]) * From.Rotation[Bone];
		Bend[Bone] = Difference(Shown, To.Rotation[Bone]);
		BendSpeed[Bone] += (Difference(FromNext.Rotation[Bone], From.Rotation[Bone]) - Difference(ToNext.Rotation[Bone], To.Rotation[Bone])) * PerSecond;
	}
	PelvisGap += From.Pelvis - To.Pelvis;
	PelvisGapSpeed += (FromNext.Pelvis - From.Pelvis - ToNext.Pelvis + To.Pelvis) * PerSecond;
	Clip = NewClip;
	Frame = NewFrame;
	bMirrored = bInMirror;
	SinceSwitch = 0.f;
}

void FTouchlineAnimProxy::PlayClip(float Dt)
{
	// Fit the clip's speed to the capsule's: partly by quicker feet, partly by longer strides, turned the right way.
	const FVector3f Root = Library->RootVelocity(Clip, Frame);
	const FVector2f ClipSpeed(Root.X, Root.Y);
	float WantedRate = 1.f, WantedStride = 1.f, WantedSteer = 0.f;
	if (PlayUntil > 0.f)
	{
		WantedRate = Rate;
	}
	else if (ClipSpeed.Size() > 60.f && Speed.Size() > 40.f)
	{
		const float Ratio = Speed.Size() / ClipSpeed.Size();
		WantedRate = FMath::Clamp(FMath::Pow(Ratio, 0.55f), 0.75f, 1.25f);
		WantedStride = FMath::Clamp(Ratio / WantedRate, 0.4f, 1.35f);
		const float Angle = FMath::Atan2(FVector2f::CrossProduct(ClipSpeed, Speed), FVector2f::DotProduct(ClipSpeed, Speed));
		WantedSteer = FMath::Clamp(Angle, -0.9f, 0.9f);
		WantedStride *= FMath::Clamp(1.f - (FMath::Abs(Angle) - 0.9f) / 0.9f, 0.2f, 1.f);
	}
	const float Follow = 1.f - Fade(0.05f, Dt);
	Rate += (WantedRate - Rate) * Follow;
	Stride += (WantedStride - Stride) * Follow;
	const float SteerStep = (WantedSteer - Steer) * Follow;
	Steer += SteerStep;
	BodyTurn += SteerStep;

	Frame += Dt * UMotionLibrary::FrameRate * Rate;
	const FMotionClip& Playing = Library->GetClip(Clip);
	if (Playing.bLoop) Frame = FMath::Fmod(Frame, static_cast<float>(Playing.Length()));
	if (PlayUntil > 0.f && Frame > PlayUntil)
	{
		PlayUntil = 0.f;
		bFromMove = true;
	}
	SampleClip(Clip, Frame, bMirrored, Pose);

	const float HalfLife = CVarBlend.GetValueOnAnyThread();
	for (int32 Bone = 0; Bone < BoneCount; ++Bone)
	{
		if (Bend[Bone].SizeSquared() + BendSpeed[Bone].SizeSquared() * 0.01f < 1e-6f) continue;
		Settle(Bend[Bone], BendSpeed[Bone], HalfLife, Dt);
		Pose.Rotation[Bone] = FQuat4f::MakeFromRotationVector(Bend[Bone]) * Pose.Rotation[Bone];
	}
	Settle(PelvisGap, PelvisGapSpeed, HalfLife, Dt);
	Pose.Pelvis += PelvisGap;
}

void FTouchlineAnimProxy::ChainFrom(int32 FirstBone)
{
	for (int32 Bone = FirstBone; Bone < Body::Num; ++Bone)
	{
		if (Parent[Bone] == INDEX_NONE)
		{
			Posed.Rotation[Bone] = Pose.Rotation[Bone];
			Posed.Position[Bone] = Pose.Pelvis;
			continue;
		}
		const FQuat4f& Above = Posed.Rotation[Parent[Bone]];
		Posed.Rotation[Bone] = Above * Pose.Rotation[Bone];
		Posed.Position[Bone] = Posed.Position[Parent[Bone]] + Above.RotateVector(Offset[Bone]);
	}
}

void FTouchlineAnimProxy::PlaceFeet(float Dt)
{
	// The turf is flat at zero; the capsule floats a little above it.
	Turf = static_cast<float>(-Mesh.GetLocation().Z / Mesh.GetScale3D().Z);
	const FQuat4f Heading(Up, Swivel);
	Pose.Rotation[Body::Pelvis] = Heading * Pose.Rotation[Body::Pelvis];
	Pose.Pelvis = Heading.RotateVector(Pose.Pelvis) + Up * Turf;
	ChainFrom(Body::Pelvis);

	FVector3f Toe[2];
	FQuat4f FootRotation[2];
	for (int32 Side = 0; Side < 2; ++Side)
	{
		Toe[Side] = FitToe(Side, Dt);
		FootRotation[Side] = FQuat4f(Up, Steer) * Posed.Rotation[Side == 0 ? Body::FootL : Body::FootR];
	}
	HoldTrunk(Dt);

	if (Move) SwingBoots();
	const bool bInAir = Move && Move->bLeaves;
	const FQuat4f FromWorld = FQuat4f(Mesh.GetRotation()).Inverse();
	FVector3f Hinge[2] = { FVector3f::ZeroVector, FVector3f::ZeroVector };	// of the knees, if a move leads them
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const float Out = Side == 0 ? 1.f : -1.f;
		Toe[Side] += Heading.RotateVector(Left) * (Out * Spread);
		const int32 Foot = Side == 0 ? Body::FootL : Body::FootR;
		const bool bStands = bStanding && Side != Striker;
		if (bStands || Swings[Side].bActive) Hinge[Side] = FQuat4f(Up, StrikeHeading).RotateVector(Left);
		if (Swings[Side].bActive)
		{
			Toe[Side] = FVector3f(Mesh.InverseTransformPosition(Swings[Side].Toe + FVector(Mesh.GetLocation().X, Mesh.GetLocation().Y, 0.0)));
			FootRotation[Side] = FromWorld * Swings[Side].Turn;
			Hinge[Side] = bInAir ? (Pose.Rotation[Body::Pelvis] * Rest[Body::Pelvis].Inverse()).RotateVector(Left)
				: FQuat4f(Up, FMath::DegreesToRadians(-Out * Move->KneeOut)).RotateVector(Hinge[Side]);
			Feet[Side].bPlanted = false;
			continue;
		}

		const int32 ClipSide = bMirrored ? 1 - Side : Side;
		bool bDown = Library->IsToeDown(Clip, Frame, ClipSide);
		float StepTime = bDown ? 0.2f : FMath::Clamp(Library->TimeToLanding(Clip, Frame, ClipSide) * 0.9f / Rate, 0.12f, 0.3f);
		if (bStands)
		{
			// Flat beside the ball before the other boot gets there.
			Toe[Side] = FVector3f(Mesh.InverseTransformPosition(StandingSpot + FVector(0.0, 0.0, 2.2)));
			FootRotation[Side] = FQuat4f(Up, StrikeHeading) * Rest[Foot];
			bDown = true;
			StepTime = FMath::Clamp(-0.85f * MoveTime, 0.07f, 0.2f);
		}
		if (bLegChanged[Side])
		{
			Feet[Side].Gap = ToeShown[Side] - Mesh.TransformPosition(FVector(Toe[Side]));
			Feet[Side].SwingAge = Feet[Side].Hop = Feet[Side].Twist = Feet[Side].LiftedTwist = 0.f;
			Feet[Side].SwingLength = bStands ? StepTime : FMath::Max(StepTime, static_cast<float>(Feet[Side].Gap.Size()) / 400.f);
			FootLag[Side] = Difference(FromWorld * FootShown[Side], FootRotation[Side]);
			FootLagSpeed[Side] = FVector3f::ZeroVector;
			bLegChanged[Side] = false;
		}
		HoldFoot(Side, Dt, bDown, StepTime, Toe[Side]);
		if (bStands) Feet[Side].Twist = 0.f;
		Settle(FootLag[Side], FootLagSpeed[Side], 0.05f, Dt);
		FootRotation[Side] = FQuat4f::MakeFromRotationVector(FootLag[Side]) * FQuat4f(Up, Feet[Side].Twist) * FootRotation[Side];
	}

	// Hips drop just enough for a boot to stay where it stands, or to get to the ball.
	constexpr float Reach = 81.2f;
	ChainFrom(Body::Pelvis);
	float Needed = 0.f;
	for (int32 Side = 0; Side < 2 && !bInAir && PlayUntil <= 0.f; ++Side)
	{
		const bool bAtBall = Swings[Side].bActive && FMath::Abs(MoveTime) < 0.05f;
		if (!Feet[Side].bPlanted && !bAtBall) continue;
		const int32 Thigh = Side == 0 ? Body::ThighL : Body::ThighR;
		const FVector3f Leg = Posed.Position[Thigh] - (Toe[Side] - FootRotation[Side].RotateVector(Offset[Thigh + 3]));
		const float Across = FMath::Min(Leg.Size2D(), Reach);
		const float Most = !bAtBall ? 9.f : Move->bWholeBody ? 16.f : 5.f;
		Needed = FMath::Max(Needed, FMath::Min(Most, Leg.Z - FMath::Sqrt(FMath::Square(Reach) - FMath::Square(Across))));
	}
	Sink += (Needed - Sink) * (1.f - Fade(0.03f, Dt));
	Pose.Pelvis.Z -= Sink;
	ChainFrom(Body::Pelvis);
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const int32 Foot = Side == 0 ? Body::FootL : Body::FootR;
		const FQuat4f Straight = Rest[Foot].Inverse() * Rest[Foot + 1];
		const FQuat4f ToeRotation = FootRotation[Side] * (Swings[Side].bActive ? Straight : Pose.Rotation[Foot + 1]);
		Toe[Side].Z = FMath::Max(Toe[Side].Z, Turf + 2.f);
		SolveLeg(Side, Toe[Side], FootRotation[Side], ToeRotation, Hinge[Side], Dt);

		const FVector Shown = Mesh.TransformPosition(FVector(Posed.Position[Foot + 1]));
		ToeSpeed[Side] = Dt > 0.f && FVector::Dist(Shown, ToeShown[Side]) < 80.f ? (Shown - ToeShown[Side]) / Dt : Velocity;
		ToeShown[Side] = Shown;
		FootShown[Side] = FQuat4f(Mesh.GetRotation()) * Posed.Rotation[Foot];
	}
}

/** The clip's toe with the stride stretched and turned to the capsule's real velocity. */
FVector3f FTouchlineAnimProxy::FitToe(int32 Side, float Dt)
{
	const FVector3f Root = Library->RootVelocity(Clip, Frame);
	const FVector2f Along = Turned(FVector2f(Root.X, Root.Y).GetSafeNormal(), Swivel);
	const FVector3f& Animated = Posed.Position[Side == 0 ? Body::ToeL : Body::ToeR];
	const FVector2f Out = FVector2f(Animated.X, Animated.Y) - FVector2f(Pose.Pelvis.X, Pose.Pelvis.Y);
	const FVector2f Fit = Turned(Out + Along * ((Stride - 1.f) * FVector2f::DotProduct(Out, Along)), Steer) - Out;
	if (SinceSwitch == 0.f) FitGap[Side] = FitBefore[Side] - Fit;
	else FitGap[Side] *= Fade(0.05f, Dt);
	FitBefore[Side] = Fit + FitGap[Side];
	return FVector3f(Animated.X + FitBefore[Side].X, Animated.Y + FitBefore[Side].Y, FMath::Max(Animated.Z, Turf + 2.f));
}

/** Decides whether a boot stands or swings, and corrects its toe accordingly. */
void FTouchlineAnimProxy::HoldFoot(int32 Side, float Dt, bool bDown, float StepTime, FVector3f& Toe)
{
	FFootHold& Foot = Feet[Side];
	const FVector Animated = Mesh.TransformPosition(FVector(Toe));
	if (Foot.bPlanted)
	{
		Foot.Twist -= BodyTurn;
		const FVector Gap = (Foot.Spot - Animated) * FVector(1.0, 1.0, 0.0);
		const bool bDragged = Gap.Size() > CVarSlack.GetValueOnAnyThread() || FMath::Abs(Foot.Twist) > 0.8f;
		const bool bWaits = Speed.Size() < 120.f && Feet[1 - Side].Hop > 0.f && !Feet[1 - Side].bPlanted;
		if (!bDown || (bDragged && !bWaits))
		{
			Foot.bPlanted = false;
			Foot.Gap = FVector(Gap.X, Gap.Y, ToeShown[Side].Z - Animated.Z);
			Foot.LiftedTwist = Foot.Twist;
			Foot.SwingAge = 0.f;
			Foot.SwingLength = StepTime;
			Foot.Hop = bDown ? FMath::Clamp(Gap.Size() * 0.25f, 3.f, 9.f) : 0.f;
		}
	}
	else
	{
		Foot.SwingAge += Dt;
		// If the place it is going to leaps, it sets off again from where it is.
		const FVector Next = Animated + Foot.Gap * (1.f - FMath::SmoothStep(0.f, 1.f, FMath::Min(1.f, Foot.SwingAge / FMath::Max(Foot.SwingLength, 0.01f))));
		const FVector Leap = ToeShown[Side] + ToeSpeed[Side] * Dt - Next;
		if (Leap.Size() > 8.f + 1200.f * Dt)
		{
			Foot.Gap = ToeShown[Side] + ToeSpeed[Side] * Dt - Animated;
			Foot.SwingAge = 0.f;
			Foot.SwingLength = FMath::Max(StepTime, static_cast<float>(Foot.Gap.Size()) / 700.f);
		}
	}

	if (!Foot.bPlanted)
	{
		const float Done = Foot.SwingLength > 0.f ? FMath::Min(1.f, Foot.SwingAge / Foot.SwingLength) : 1.f;
		const float Remaining = 1.f - FMath::SmoothStep(0.f, 1.f, Done);
		Foot.Twist = Foot.LiftedTwist * Remaining;
		FVector At = Animated + Foot.Gap * Remaining;
		At.Z += Foot.Hop * FMath::Sin(UE_PI * Done);
		if (bDown && Done > 0.8f && At.Z < 6.f)
		{
			Foot.bPlanted = true;
			Foot.Spot = At;
		}
		Toe = FVector3f(Mesh.InverseTransformPosition(At));
	}
	else
	{
		Toe = FVector3f(Mesh.InverseTransformPosition(FVector(Foot.Spot.X, Foot.Spot.Y, Animated.Z)));
	}
}

/** A sliding, falling or lying body rests on the turf: it is lifted as a whole, then either arm by itself. */
void FTouchlineAnimProxy::StayAboveTurf(float Dt)
{
	// Half the thickness of the body at each joint, with shorts, socks and boots on.
	static constexpr struct { int32 Bone; float Radius; } Joints[] = {
		{ Body::Pelvis, 15.f }, { Body::Spine3, 13.f }, { Body::Spine5, 13.f }, { Body::Head, 11.f }, { Body::UpperArmL, 8.f }, { Body::UpperArmR, 8.f },
		{ Body::ThighL, 11.5f }, { Body::ThighR, 11.5f }, { Body::CalfL, 7.5f }, { Body::CalfR, 7.5f }, { Body::FootL, 6.f }, { Body::FootR, 6.f } };
	if (Pose.Pelvis.Z - Turf > 75.f && LyingLift < 0.1f) return;
	ChainFrom(Body::Pelvis);
	float Needed = 0.f;
	for (const auto& Joint : Joints) Needed = FMath::Max(Needed, Turf + Joint.Radius - Posed.Position[Joint.Bone].Z);
	LyingLift = FMath::Max(FMath::Min(Needed, 25.f), LyingLift * Fade(0.06f, Dt));
	Pose.Pelvis.Z += LyingLift;
	for (int32 Bone = 0; Bone < Body::Num; ++Bone) Posed.Position[Bone].Z += LyingLift;
	for (FVector& Toe : ToeShown) Toe.Z += LyingLift;

	for (int32 Side = 0; Side < 2; ++Side)
	{
		constexpr float Fingers = 17.f;
		const int32 Upper = Side == 0 ? Body::UpperArmL : Body::UpperArmR;
		const FVector3f Ends[3] = { Offset[Upper + 1], Offset[Upper + 2], FVector3f(Side == 0 ? Fingers : -Fingers, 0.f, 0.f) };
		constexpr float Radius[3] = { 6.f, 5.f, 3.f };
		FVector3f At = Posed.Position[Upper];
		FQuat4f Above = Posed.Rotation[Upper - 1];
		for (int32 i = 0; i < 3; ++i)
		{
			FQuat4f Whole = Posed.Rotation[Upper + i];
			const FVector3f Along = Whole.RotateVector(Ends[i]);
			const float Lowest = Turf + Radius[i] - At.Z;
			if (Along.Z < Lowest)
			{
				const float Length = Along.Size();
				const float Rise = FMath::Min(Lowest, 0.95f * Length);
				const FVector3f Level = FVector3f(Along.X, Along.Y, 0.f).GetSafeNormal(UE_SMALL_NUMBER, Ahead);
				Whole = FQuat4f::FindBetweenVectors(Along, Level * FMath::Sqrt(Length * Length - Rise * Rise) + Up * Rise) * Whole;
			}
			Pose.Rotation[Upper + i] = Above.Inverse() * Whole;
			At += Whole.RotateVector(Ends[i]);
			Above = Whole;
		}
	}
}

/**
 * Bends and turns a leg so that its toe reaches the target. The knee is a hinge about the shin's own Z axis. It keeps
 * pointing the way the clip has it unless a move gives the axis it should bend about.
 */
void FTouchlineAnimProxy::SolveLeg(int32 Side, const FVector3f& Toe, const FQuat4f& FootRotation, const FQuat4f& ToeRotation, const FVector3f& Hinge, float Dt)
{
	const int32 Thigh = Side == 0 ? Body::ThighL : Body::ThighR;
	const int32 Shin = Thigh + 1;
	const int32 Foot = Thigh + 2;
	const FVector3f Hip = Posed.Position[Thigh];
	const float Upper = Offset[Shin].Size();
	const float Lower = Offset[Foot].Size();
	const float Reach = (Upper + Lower) * 0.997f;

	// Out of reach, the heel comes up: the foot turns about its toe.
	FQuat4f FootTurn = FootRotation;
	FVector3f Heel = -FootRotation.RotateVector(Offset[Foot + 1]);
	const FVector3f ToHip = Hip - Toe;
	const float Far = ToHip.Size();
	const float Sole = Heel.Size();
	if ((Toe + Heel - Hip).Size() > Reach)
	{
		const float Cos = FMath::Clamp((Far * Far + Sole * Sole - Reach * Reach) / (2.f * Far * Sole), -1.f, 1.f);
		const float Now = FMath::Acos(FMath::Clamp(FVector3f::DotProduct(ToHip, Heel) / (Far * Sole), -1.f, 1.f));
		const FVector3f Axis = FVector3f::CrossProduct(Heel, ToHip).GetSafeNormal();
		const FQuat4f Lift(Axis, Now - FMath::Acos(Cos));
		Heel = Lift.RotateVector(Heel);
		FootTurn = Lift * FootRotation;
	}
	const FVector3f Ankle = Toe + Heel;

	const float Length = FMath::Clamp((Ankle - Hip).Size(), 26.f, Reach);
	const float Straight = (Posed.Position[Foot] - Hip).Size();
	auto KneeAngle = [Upper, Lower](float Span)
	{
		return FMath::Acos(FMath::Clamp((Upper * Upper + Lower * Lower - Span * Span) / (2.f * Upper * Lower), -1.f, 1.f));
	};
	Pose.Rotation[Shin] = Pose.Rotation[Shin] * FQuat4f(Up, KneeAngle(Straight) - KneeAngle(Length));

	const FQuat4f& Hips = Posed.Rotation[Body::Pelvis];
	FQuat4f ThighTurn = Posed.Rotation[Thigh];
	FQuat4f ShinTurn = ThighTurn * Pose.Rotation[Shin];
	const FVector3f Reached = ThighTurn.RotateVector(Offset[Shin]) + ShinTurn.RotateVector(Offset[Foot]);
	const FQuat4f Aim = FQuat4f::FindBetweenVectors(Reached, Ankle - Hip);
	ThighTurn = Aim * ThighTurn;
	ShinTurn = Aim * ShinTurn;

	// The knee can only go round the line from hip to ankle.
	const FVector3f Line = (Ankle - Hip).GetSafeNormal();
	auto Round = [&Line](const FVector3f& From, const FVector3f& To)
	{
		return FMath::Atan2(FVector3f::DotProduct(FVector3f::CrossProduct(From, To), Line), FVector3f::DotProduct(From, To) - FVector3f::DotProduct(From, Line) * FVector3f::DotProduct(To, Line));
	};
	const FVector3f Knee = FVector3f::VectorPlaneProject(ThighTurn.RotateVector(Offset[Shin]), Line).GetSafeNormal();
	const bool bLed = !Hinge.IsZero();
	const FVector3f Wanted = bLed ? FVector3f::CrossProduct(Hinge, Line) : Knee;
	if (bLed != bLedKnee[Side] || FMath::Abs(FMath::UnwindRadians(Round(Wanted, KneeShown[Side]) - KneeLag[Side])) > 0.1f + 18.f * Dt)
	{
		bLedKnee[Side] = bLed;
		KneeLag[Side] = Round(Wanted, KneeShown[Side]);
	}
	KneeLag[Side] *= Fade(0.05f, Dt);
	const FQuat4f Turn(Line, (bLed ? Round(Knee, Wanted) : 0.f) + KneeLag[Side]);
	ThighTurn = Turn * ThighTurn;
	ShinTurn = Turn * ShinTurn;
	KneeShown[Side] = Turn.RotateVector(Knee);

	Pose.Rotation[Thigh] = (Hips.Inverse() * ThighTurn).GetNormalized();
	Pose.Rotation[Foot] = (ShinTurn.Inverse() * FootTurn).GetNormalized();
	Pose.Rotation[Foot + 1] = (FootTurn.Inverse() * ToeRotation).GetNormalized();
	Posed.Rotation[Foot] = FootTurn;
	Posed.Position[Foot + 1] = Hip + ThighTurn.RotateVector(Offset[Shin]) + ShinTurn.RotateVector(Offset[Foot]) + FootTurn.RotateVector(Offset[Foot + 1]);
}

void UTouchlineAnimInstance::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();
	Library = UMotionLibrary::Get();
	if (const AFootballerCharacter* Player = Cast<AFootballerCharacter>(TryGetPawnOwner()))
	{
		FTouchlineAnimProxy& Proxy = GetProxyOnGameThread<FTouchlineAnimProxy>();
		Proxy.SearchTimer = FMath::Frac(Player->PlayerId * 0.618f) * CVarSearchInterval.GetValueOnGameThread();
		Proxy.Whims.Initialize(Player->PlayerId * 7919 + 17);
		Proxy.OwnPosture = FVector2f(Proxy.Whims.FRandRange(-0.05f, 0.05f), Proxy.Whims.FRandRange(-0.03f, 0.1f));
		Proxy.Breath = Proxy.Whims.FRandRange(0.f, UE_TWO_PI);
	}
	// Match logic still nudges players apart after they have moved. Pose them where they end up.
	if (const UWorld* World = GetWorld())
	{
		if (ATouchlineGameMode* Match = World->GetAuthGameMode<ATouchlineGameMode>()) GetSkelMeshComponent()->AddTickPrerequisiteActor(Match);
	}
}
