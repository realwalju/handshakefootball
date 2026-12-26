// Running with weight: how velocity and facing chase what the stick or the AI asks for.
#include "FootballerMovementComponent.h"
#include "FootballerCharacter.h"
#include "HAL/IConsoleManager.h"

namespace
{
	// Overridable at launch (-dpcvars=td.Move.Drive=12) so tuning runs need no rebuild.
	// Limits come in pairs, m/s2: up to a jog, where one planted step does it, and flat out.
	TAutoConsoleVariable<float> CVarDrive(TEXT("td.Move.Drive"), 19.f, TEXT("Push forward from standing."));
	TAutoConsoleVariable<float> CVarDriveTop(TEXT("td.Move.DriveTop"), 2.8f, TEXT("Push forward left at top speed."));
	TAutoConsoleVariable<float> CVarBrake(TEXT("td.Move.Brake"), 24.f, TEXT("Braking from a jog."));
	TAutoConsoleVariable<float> CVarBrakeTop(TEXT("td.Move.BrakeTop"), 12.f, TEXT("Braking from a sprint."));
	TAutoConsoleVariable<float> CVarCut(TEXT("td.Move.Cut"), 24.f, TEXT("Sideways grip at a jog."));
	TAutoConsoleVariable<float> CVarCutTop(TEXT("td.Move.CutTop"), 11.f, TEXT("Sideways grip at a sprint."));
	TAutoConsoleVariable<float> CVarChase(TEXT("td.Move.Chase"), 15.f, TEXT("How eagerly the last of a difference in speed is closed, 1/s."));
	TAutoConsoleVariable<float> CVarBite(TEXT("td.Move.Bite"), 1.35f, TEXT("How much a turn puts killing the old direction before gaining the new one."));
	TAutoConsoleVariable<float> CVarTurn(TEXT("td.Move.Turn"), 840.f, TEXT("Turn rate of the body when slow, deg/s."));
	TAutoConsoleVariable<float> CVarTurnTop(TEXT("td.Move.TurnTop"), 380.f, TEXT("Turn rate of the body at top speed, deg/s."));

	constexpr float TopSpeedCm = 900.f;
	constexpr float JogEndsCm = 600.f;
	constexpr float SprintBeginsCm = 860.f;
	constexpr float CoastCm = 500.f;		// easing off, cm/s2
	constexpr float StoppingCm = 900.f;		// planned when running to a spot, cm/s2
	constexpr float StillCm = 30.f;			// below this there is no direction of travel
	constexpr float FootingBack = 1.8f;		// 1/s
	constexpr float KnockFades = 9.f;		// 1/s
	constexpr float SpinUpDeg = 7000.f;		// deg/s2
	constexpr float ForecastStep = 1.f / 60.f;

	float YawOf(const FVector2D& Way)
	{
		return FMath::RadiansToDegrees(FMath::Atan2(Way.Y, Way.X));
	}

	float DegreesTo(float From, float To)
	{
		return FMath::FindDeltaAngleDegrees(From, To);
	}
}

FVector2D FRunIntent::GetAskedVelocity(const FVector2D& Here) const
{
	if (!bToGoal) return Velocity;
	const FVector2D Way = Goal - Here;
	const float Distance = Way.Size();
	const float Speed = FMath::Min3(GoalSpeed, Distance * Urgency, FMath::Sqrt(2.f * StoppingCm * Distance));
	return Way * (Speed / FMath::Max(Distance, 1.f));
}

void UFootballerMovementComponent::Run(const FRunIntent& InIntent, const FRunBody& InBody)
{
	Intent = InIntent;
	Body = InBody;
	bDriven = true;
}

void UFootballerMovementComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	if (!bDriven)
	{
		Intent = FRunIntent();
		Body = FRunBody();
	}
	bDriven = false;
	Knock *= FMath::Exp(-KnockFades * DeltaTime);
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
}

void UFootballerMovementComponent::StopMovementImmediately()
{
	Super::StopMovementImmediately();
	Intent = FRunIntent();
	Shoved = FVector2D::ZeroVector;
	Knock = 0.f;
	YawRate = 0.f;
	Footing = 1.f;
}

FRunState UFootballerMovementComponent::GetState() const
{
	FRunState State;
	State.Position = FVector2D(GetActorLocation());
	State.Velocity = FVector2D(Velocity);
	State.Yaw = GetOwner()->GetActorRotation().Yaw;
	State.YawRate = YawRate;
	State.Footing = Footing;
	return State;
}

FVector2D UFootballerMovementComponent::WantedVelocity(const FRunState& State, const FRunIntent& Intent)
{
	FVector2D Wanted = Intent.GetAskedVelocity(State.Position);
	if (Intent.Facing != EBodyFacing::Run)
	{
		// Nobody goes sideways or backwards as fast as forwards.
		const FVector2D Chest(FMath::Cos(FMath::DegreesToRadians(State.Yaw)), FMath::Sin(FMath::DegreesToRadians(State.Yaw)));
		Wanted *= 0.86f + 0.14f * FVector2D::DotProduct(Wanted.GetSafeNormal(), Chest);
	}
	return Wanted;
}

void UFootballerMovementComponent::StepVelocity(FRunState& State, const FRunIntent& Intent, const FRunBody& Body, float DeltaTime)
{
	State.Footing = FMath::Min(1.f, State.Footing + FootingBack * DeltaTime);

	const FVector2D Wanted = WantedVelocity(State, Intent);
	FVector2D Missing = Wanted - State.Velocity;
	const FVector2D Line = Wanted.GetSafeNormal();
	const FVector2D Across = Missing - Line * FVector2D::DotProduct(Missing, Line);
	if (!Line.IsZero())
	{
		Missing += Across * (CVarBite.GetValueOnAnyThread() - 1.f);
	}
	const float Size = Missing.Size();
	if (Size < KINDA_SMALL_NUMBER) return;

	const FVector2D Push = Missing * ((1.f - FMath::Exp(-CVarChase.GetValueOnAnyThread() * DeltaTime)) / DeltaTime);

	const float Speed = State.Velocity.Size();
	const FVector2D Ahead = Speed > StillCm ? State.Velocity / Speed : Missing / Size;
	const float PushAhead = FVector2D::DotProduct(Push, Ahead);
	const float PushAside = (Push - Ahead * PushAhead).Size();

	const float Balance = 100.f * FMath::Lerp(0.3f, 1.f, State.Footing);
	const float Haste = FMath::SmoothStep(JogEndsCm, SprintBeginsCm, Speed);
	const float Grip = Balance * Body.Grip;
	const float Aside = Grip * FMath::Lerp(CVarCut.GetValueOnAnyThread(), CVarCutTop.GetValueOnAnyThread(), Haste);
	float Along;
	if (PushAhead > 0.f)
	{
		Along = Balance * Body.Push * FMath::Lerp(CVarDrive.GetValueOnAnyThread(), CVarDriveTop.GetValueOnAnyThread(), FMath::Min(1.f, Speed / TopSpeedCm));
	}
	else
	{
		// Easing off is a coast; the more of the present speed has to go, the harder the feet dig in.
		const float Unwanted = FMath::Clamp(1.f - FVector2D::DotProduct(Wanted, Ahead) / FMath::Max(Speed, 1.f), 0.f, 1.f);
		const float Hard = Grip * FMath::Lerp(CVarBrake.GetValueOnAnyThread(), CVarBrakeTop.GetValueOnAnyThread(), Haste);
		Along = FMath::Lerp(FMath::Min(CoastCm, Hard), Hard, FMath::Min(1.f, Unwanted * 2.f));
	}

	const float Effort = FMath::Sqrt(FMath::Square(PushAhead / Along) + FMath::Square(PushAside / Aside));
	State.Velocity += Push * (DeltaTime / FMath::Max(1.f, Effort));
}

void UFootballerMovementComponent::StepFacing(FRunState& State, const FRunIntent& Intent, const FRunBody& Body, float DeltaTime)
{
	const FVector2D Wanted = WantedVelocity(State, Intent);
	const float Speed = State.Velocity.Size();
	const bool bGoing = Wanted.Size() > StillCm;
	const bool bMoving = bGoing || Speed > StillCm;
	const float Pace = FMath::Min(1.f, Speed / TopSpeedCm);

	float Goal = State.Yaw;
	if (bMoving)
	{
		// The hips lead a turn, but the faster the run the less they can get ahead of it.
		const float Travel = Speed > StillCm ? YawOf(State.Velocity) : YawOf(Wanted);
		const float Lead = FMath::Lerp(180.f, 40.f, Pace);
		float Turning = bGoing ? DegreesTo(Travel, YawOf(Wanted)) : 0.f;
		if (FMath::Abs(Turning) > 150.f && Turning * State.YawRate < 0.f)
		{
			Turning = -Turning;	// a reversal can go either way round; keep the way it has begun
		}
		Goal = Travel + FMath::Clamp(Turning, -Lead, Lead);
	}
	if (Intent.Facing != EBodyFacing::Run)
	{
		const float Look = YawOf(Intent.LookAt - State.Position);
		if (!bMoving)
		{
			// Standing players shift their feet once the ball has gone well round them, not with every roll of it.
			const float Off = FMath::Abs(DegreesTo(State.Yaw, Look));
			const bool bTurning = FMath::Abs(State.YawRate) > 1.f;
			if (Off > (bTurning ? 4.f : 35.f)) Goal = Look;
		}
		else
		{
			const float Hurry = FMath::Max(Speed, static_cast<float>(Wanted.Size()));
			const float Opens = Intent.Facing == EBodyFacing::Square ? 180.f : FMath::GetMappedRangeValueClamped(FVector2f(150.f, 450.f), FVector2f(180.f, 0.f), Hurry);
			Goal += FMath::Clamp(DegreesTo(Goal, Look), -Opens, Opens);
		}
	}

	float Off = DegreesTo(State.Yaw, Goal);
	if (FMath::Abs(Off) > 150.f && Off * State.YawRate < 0.f)
	{
		Off -= FMath::Sign(Off) * 360.f;
	}
	const float Fastest = Body.Turn * State.Footing * FMath::Lerp(CVarTurn.GetValueOnAnyThread(), CVarTurnTop.GetValueOnAnyThread(), Pace);
	const float Closing = (1.f - FMath::Exp(-14.f * DeltaTime)) / DeltaTime;
	const float Rate = FMath::Sign(Off) * FMath::Min3(Fastest, FMath::Abs(Off) * Closing, FMath::Sqrt(2.f * SpinUpDeg * FMath::Abs(Off)));
	const float Before = State.YawRate;
	State.YawRate = FMath::FInterpConstantTo(Before, Rate, DeltaTime, SpinUpDeg);
	State.Yaw += (FMath::Abs(State.YawRate) > FMath::Abs(Before) ? 0.5f * (Before + State.YawRate) : State.YawRate) * DeltaTime;
}

void UFootballerMovementComponent::CalcVelocity(float DeltaTime, float Friction, bool bFluid, float BrakingDeceleration)
{
	if (DeltaTime < MIN_TICK_TIME) return;

	if (AFootballerCharacter* Player = Cast<AFootballerCharacter>(CharacterOwner); Player && Player->CurrentMotion == EFootballerMotion::SlideTackle)
	{
		// Move by the exact distance lost to friction over this step.
		FFootballSlide& Slide = Player->Slide;
		const float Before = Slide.Distance(Slide.Age);
		Slide.Age += DeltaTime;
		Velocity = Slide.Direction * ((Slide.Distance(Slide.Age) - Before) / DeltaTime);
		Shoved = FVector2D::ZeroVector;
		return;
	}

	FRunState State = GetState();
	StepVelocity(State, Intent, Body, DeltaTime);
	Velocity = FVector(State.Velocity + Shoved, 0.f);
	Shoved = FVector2D::ZeroVector;
	Footing = State.Footing;
}

FVector2D UFootballerMovementComponent::GetNextVelocity(float DeltaTime) const
{
	FRunState State = GetState();
	StepVelocity(State, Intent, Body, DeltaTime);
	return State.Velocity;
}

float UFootballerMovementComponent::Shove(const FVector2D& Change)
{
	Shoved += Change;
	Knock += Change.Size();
	return Knock;
}

void UFootballerMovementComponent::PhysicsRotation(float DeltaTime)
{
	FRunState State = GetState();
	StepFacing(State, Intent, Body, DeltaTime);
	YawRate = State.YawRate;
	MoveUpdatedComponent(FVector::ZeroVector, FRotator(0.f, State.Yaw, 0.f), false);
}

void UFootballerMovementComponent::PredictRun(const FVector2D& AskedCm, TConstArrayView<float> Times, TArray<FTransform>& Out) const
{
	FRunIntent Asked = Intent;
	Asked.bToGoal = false;
	Asked.Velocity = AskedCm;
	Predict(Asked, Times, Out);
}

void UFootballerMovementComponent::Predict(const FRunIntent& Asked, TConstArrayView<float> Times, TArray<FTransform>& Out) const
{
	Out.Reset(Times.Num());
	FRunState State = GetState();
	const float Height = GetActorLocation().Z;
	float Now = 0.f;
	for (const float Time : Times)
	{
		while (Time - Now > MIN_TICK_TIME)
		{
			const float Step = FMath::Min(ForecastStep, Time - Now);
			StepVelocity(State, Asked, Body, Step);
			State.Position += State.Velocity * Step;
			StepFacing(State, Asked, Body, Step);
			Now += Step;
		}
		Out.Emplace(FRotator(0.f, State.Yaw, 0.f), FVector(State.Position, Height));
	}
}
