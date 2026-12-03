#include "AmbientNPCCharacter.h"
#include "AmbientNPCController.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/BlendSpace.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "TimerManager.h"

AAmbientNPCCharacter::AAmbientNPCCharacter()
{
	PrimaryActorTick.bCanEverTick = false;
	AIControllerClass = AAmbientNPCController::StaticClass();
	AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
	bUseControllerRotationYaw = false;
	GetCapsuleComponent()->InitCapsuleSize(34.f, 90.f);
	GetCapsuleComponent()->SetCanEverAffectNavigation(false);
	// Background visitors must not physically block participants or complete quest overlaps.
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
	GetCapsuleComponent()->SetGenerateOverlapEvents(false);
	GetMesh()->SetRelativeLocationAndRotation(FVector(0, 0, -90), FRotator(0, -90, 0));
	GetMesh()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	GetMesh()->SetGenerateOverlapEvents(false);
	GetMesh()->SetCanEverAffectNavigation(false);
	GetCharacterMovement()->bOrientRotationToMovement = true;
	GetCharacterMovement()->RotationRate = FRotator(0, 240.f, 0);
	GetCharacterMovement()->MaxAcceleration = 500.f;
	GetCharacterMovement()->BrakingDecelerationWalking = 500.f;
	GetCharacterMovement()->bUseRVOAvoidance = false; // Detour Crowd owns avoidance.
}

void AAmbientNPCCharacter::BeginPlay()
{
	Super::BeginPlay();
	// LOD movement ticks can include a frame hitch. Keep small simulation steps,
	// but allow enough bounded catch-up iterations instead of an oversized final step.
	GetCharacterMovement()->MaxSimulationIterations = FMath::Max(
		GetCharacterMovement()->MaxSimulationIterations, 16);
	Random.Initialize(RandomSeed);
	const float Variation = FMath::Clamp(SpeedVariation, 0.f, 0.3f);
	GetCharacterMovement()->MaxWalkSpeed = FMath::Max(20.f, MoveSpeed) * Random.FRandRange(1.f - Variation, 1.f + Variation);
	GetMesh()->SetCastShadow(bCastNPCShadows);
	GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	GetMesh()->bEnableUpdateRateOptimizations = true;
	if (!GetController()) SpawnDefaultController();
	if (!Cast<AAmbientNPCController>(GetController()))
	{
		LastIssue = TEXT("AI Controller Class must be AmbientNPCController.");
		UE_LOG(LogTemp, Error, TEXT("%s requires AmbientNPCController. Restore AI Controller Class on the NPC BP."), *GetName());
		return;
	}
	if (ActivityPoints.IsEmpty())
	{
		LastIssue = TEXT("No Activity Points assigned.");
		UE_LOG(LogTemp, Warning, TEXT("%s has no Activity Points; it will remain idle."), *GetName());
	}
	if (bAutomaticAnimation && (!CanUseAnimation(IdleAnimation) || !CanUseAnimation(MoveAnimation)))
		UE_LOG(LogTemp, Warning, TEXT("%s: assign same-skeleton, in-place Idle and Move animations (or use a custom AnimBP)."), *GetName());
	NextDecisionTime = GetWorld()->GetTimeSeconds() + Random.FRandRange(0.5f, 2.f);
	// Stagger expensive decisions across actors. Animation selection is light and separate.
	GetWorldTimerManager().SetTimer(BehaviorTimer, this, &AAmbientNPCCharacter::Think, .5f, true, Random.FRandRange(.05f, .5f));
	GetWorldTimerManager().SetTimer(AnimationTimer, this, &AAmbientNPCCharacter::UpdateAnimation, .1f, true);
	UpdateAnimation();
}

void AAmbientNPCCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	GetWorldTimerManager().ClearTimer(BehaviorTimer);
	GetWorldTimerManager().ClearTimer(AnimationTimer);
	State = EAmbientNPCState::Sleeping;
	if (IsValid(CurrentPoint)) CurrentPoint->Release(this);
	CurrentPoint = nullptr;
	if (AAmbientNPCController* AI = Cast<AAmbientNPCController>(GetController()))
	{
		AI->StopMovement();
		AI->Destroy();
	}
	Super::EndPlay(EndPlayReason);
}

void AAmbientNPCCharacter::ChangeState(EAmbientNPCState NewState)
{
	if (State == NewState) return;
	State = NewState;
	bSpeaking = false;
	OnAmbientStateChanged(State);
}

void AAmbientNPCCharacter::SetSleeping(bool bSleep)
{
	if (bHasSleepState && bSleep == (State == EAmbientNPCState::Sleeping)) return;
	if (!bHasSleepState && !bSleep) { bHasSleepState = true; return; }
	bHasSleepState = true;
	AAmbientNPCController* AI = Cast<AAmbientNPCController>(GetController());
	if (bSleep)
	{
		bWasMovementTickEnabled = GetCharacterMovement()->IsComponentTickEnabled();
		bWasMeshTickEnabled = GetMesh()->IsComponentTickEnabled();
		SavedCollision = GetCapsuleComponent()->GetCollisionEnabled();
		// Sleeping visitors must not hold scarce activity slots indefinitely.
		LeavePoint(false);
		ChangeState(EAmbientNPCState::Sleeping);
		GetCharacterMovement()->StopMovementImmediately();
		GetCharacterMovement()->SetComponentTickEnabled(false);
		GetMesh()->SetComponentTickEnabled(false);
		GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		SetActorHiddenInGame(true);
		GetWorldTimerManager().PauseTimer(AnimationTimer);
	}
	else
	{
		GetCapsuleComponent()->SetCollisionEnabled(SavedCollision);
		GetCharacterMovement()->SetComponentTickEnabled(bWasMovementTickEnabled);
		GetMesh()->SetComponentTickEnabled(bWasMeshTickEnabled);
		SetActorHiddenInGame(false);
		ChangeState(EAmbientNPCState::Waiting);
		NextDecisionTime = GetWorld()->GetTimeSeconds() + Random.FRandRange(.1f, 1.f);
		GetWorldTimerManager().UnPauseTimer(AnimationTimer);
	}
	if (AI) AI->SetSimulationPaused(bSleep);
}

void AAmbientNPCCharacter::SetPopulationEnabled(bool bEnabled)
{
	bPopulationEnabled = bEnabled;
	if (!bEnabled) SetSleeping(true);
}

void AAmbientNPCCharacter::Think()
{
	const double Now = GetWorld()->GetTimeSeconds();
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	FVector ViewLocation;
	FRotator ViewRotation;
	if (PC) PC->GetPlayerViewPoint(ViewLocation, ViewRotation);
	const bool bAsleep = State == EAmbientNPCState::Sleeping;
	const float Threshold = FMath::Max(500.f, SimulationDistance) + (bAsleep ? 0.f : FMath::Max(0.f, SleepHysteresis));
	const bool bShouldSleep = !bPopulationEnabled || !PC || FVector::DistSquared(GetActorLocation(), ViewLocation) > FMath::Square(Threshold);
	if (!bHasSleepState || bShouldSleep != bAsleep) SetSleeping(bShouldSleep);
	if (State == EAmbientNPCState::Sleeping) return;
	ApplyDistanceAnimationLOD(FVector::Dist(GetActorLocation(), ViewLocation));
	if (State != EAmbientNPCState::Waiting && (!IsValid(CurrentPoint) || !CurrentPoint->IsReservedBy(this, SlotIndex)))
	{
		LeavePoint(true);
		return;
	}
	AAmbientNPCController* AI = Cast<AAmbientNPCController>(GetController());
	if (!AI) return;
	if (State == EAmbientNPCState::Waiting)
	{
		if (Now >= NextDecisionTime) ChooseDestination();
		return;
	}
	if (State == EAmbientNPCState::Moving || State == EAmbientNPCState::Yielding)
	{
		const bool bPlayerAhead = IsPlayerInFront();
		if (State == EAmbientNPCState::Moving && bPlayerAhead && AI->PauseMove(MoveRequestID))
		{
			ChangeState(EAmbientNPCState::Yielding);
			StateEndTime = Now + 6.f;
			return;
		}
		if (State == EAmbientNPCState::Yielding)
		{
			if (!bPlayerAhead)
			{
				ChangeState(EAmbientNPCState::Moving);
				ProgressLocation = GetActorLocation();
				ProgressCheckTime = Now + 8.f;
				if (!AI->ResumeMove(MoveRequestID)) LeavePoint(true);
			}
			else if (Now >= StateEndTime) LeavePoint(true);
			return;
		}
		if (Now >= MoveDeadline) { LeavePoint(true); return; }
		if (Now >= ProgressCheckTime)
		{
			if (FVector::DistSquared2D(ProgressLocation, GetActorLocation()) < FMath::Square(30.f))
				{ LeavePoint(true); return; }
			ProgressLocation = GetActorLocation();
			ProgressCheckTime = Now + 8.f;
		}
		return;
	}
	if (State == EAmbientNPCState::Stopping && Now >= StateEndTime) StartActivity();
	if (State != EAmbientNPCState::Activity) return;
	const bool bConversation = CurrentPoint->Activity == EAmbientActivity::Conversation;
	if (bConversation)
	{
		const bool bHasPartner = CurrentPoint->GetArrivedCount() >= 2;
		if (!bHasPartner)
		{
			bSpeaking = false;
			if (bConversationStarted || Now >= StateEndTime) LeavePoint(false);
			return;
		}
		if (!bConversationStarted)
		{
			bConversationStarted = true;
			StateEndTime = Now + Random.FRandRange(FMath::Max(1.f, CurrentPoint->MinStaySeconds),
				FMath::Max(1.f, FMath::Max(CurrentPoint->MinStaySeconds, CurrentPoint->MaxStaySeconds)));
		}
		bSpeaking = CurrentPoint->IsSpeakingTurn(SlotIndex, Now);
	}
	if (Now >= StateEndTime) LeavePoint(false);
}

void AAmbientNPCCharacter::ApplyDistanceAnimationLOD(float Distance)
{
	const int32 Tier = !bDistanceAnimationLOD || Distance < 2000.f ? 0 : Distance < 4000.f ? 1 : 2;
	if (Tier == AnimationLODTier) return;
	AnimationLODTier = Tier;
	GetMesh()->SetComponentTickInterval(Tier == 0 ? 0.f : Tier == 1 ? .1f : .25f);
	GetMesh()->SetForcedLOD(Tier == 0 ? 0 : FMath::Min(Tier + 1, GetMesh()->GetNumLODs()));
	// Keep near-player avoidance responsive; distant locomotion runs at 20/10 Hz.
	GetCharacterMovement()->SetComponentTickInterval(Tier == 0 ? 0.f : Tier == 1 ? .05f : .1f);
	GetWorldTimerManager().SetTimer(AnimationTimer, this, &AAmbientNPCCharacter::UpdateAnimation, Tier == 0 ? .1f : Tier == 1 ? .3f : 1.f, true);
}

bool AAmbientNPCCharacter::IsPlayerInFront() const
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	APawn* Player = PC ? PC->GetPawn() : nullptr;
	if (!Player) return false;
	FVector ToPlayer = Player->GetActorLocation() - GetActorLocation();
	if (FMath::Abs(ToPlayer.Z) > 150.f) return false;
	ToPlayer.Z = 0;
	if (ToPlayer.SizeSquared() > FMath::Square(FMath::Max(50.f, PlayerYieldDistance))) return false;
	return FVector::DotProduct(GetActorForwardVector(), ToPlayer.GetSafeNormal()) > .35f;
}

void AAmbientNPCCharacter::ChooseDestination()
{
	const double Now = GetWorld()->GetTimeSeconds();
	NextDecisionTime = Now + 3.f; // Failed paths never cause a per-frame retry loop.
	AAmbientNPCController* AI = Cast<AAmbientNPCController>(GetController());
	UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	if (!AI || !Nav) { LastIssue = TEXT("Navigation system or AmbientNPCController is unavailable."); return; }
	TArray<AAmbientActivityPoint*> Candidates;
	TArray<float> Weights;
	float Total = 0.f;
	for (AAmbientActivityPoint* Point : ActivityPoints)
	{
		if (!IsValid(Point) || Point->GetWorld() != GetWorld() || Point->GetAvailableSlots() == 0 || Candidates.Contains(Point)) continue;
		if (!AllowedActivities.IsEmpty() && !AllowedActivities.Contains(Point->Activity)) continue;
		if (const double* Retry = RetryAfter.Find(Point); Retry && Now < *Retry) continue;
		if (MaxDestinationDistance > 0.f && FVector::DistSquared2D(GetActorLocation(), Point->GetActorLocation()) > FMath::Square(MaxDestinationDistance)) continue;
		float Weight = FMath::Max(0.f, Point->SelectionWeight) / (1.f + FVector::Dist2D(GetActorLocation(), Point->GetActorLocation()) / 2000.f);
		if (LastPoint.Get() == Point) Weight *= .1f;
		if (Weight <= 0.f) continue;
		Candidates.Add(Point);
		Weights.Add(Weight);
		Total += Weight;
	}
	if (Candidates.IsEmpty()) { LastIssue = TEXT("No free, enabled, allowed activity point (or failed points are cooling down)."); return; }
	float Draw = Random.FRand() * Total;
	int32 Selected = Candidates.Num() - 1;
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		Draw -= Weights[Index];
		if (Draw <= 0.f) { Selected = Index; break; }
	}
	CurrentPoint = Candidates[Selected];
	SlotIndex = CurrentPoint->Reserve(this);
	if (SlotIndex == INDEX_NONE) { CurrentPoint = nullptr; return; }
	const FVector Goal = CurrentPoint->GetSlotTransform(SlotIndex).GetLocation();
	FNavLocation Projected;
	// Small projection extent catches misplaced POIs instead of silently moving them far away.
	if (!Nav->ProjectPointToNavigation(Goal, Projected, FVector(75, 75, 150), &GetNavAgentPropertiesRef())
		|| FVector::DistSquared2D(Goal, Projected.Location) > FMath::Square(75.f))
	{
		LastIssue = FString::Printf(TEXT("%s slot %d is outside the NavMesh."), *CurrentPoint->GetName(), SlotIndex);
		UE_LOG(LogTemp, Warning, TEXT("%s: activity point %s slot %d is outside the NavMesh."), *GetName(), *CurrentPoint->GetName(), SlotIndex);
		LeavePoint(true);
		return;
	}
	FAIMoveRequest Request(Projected.Location);
	Request.SetUsePathfinding(true);
	Request.SetAllowPartialPath(false);
	Request.SetProjectGoalLocation(false);
	Request.SetAcceptanceRadius(FMath::Clamp(ArrivalRadius, 10.f, 100.f));
	Request.SetReachTestIncludesAgentRadius(false);
	Request.SetReachTestIncludesGoalRadius(false);
	Request.SetNavigationFilter(NavigationFilter);
	LastIssue.Reset();
	ChangeState(EAmbientNPCState::Moving);
	bStartingMove = true;
	const FPathFollowingRequestResult Result = AI->MoveTo(Request);
	bStartingMove = false;
	MoveRequestID = Result.MoveId;
	ProgressLocation = GetActorLocation();
	ProgressCheckTime = Now + 8.f;
	MoveDeadline = Now + FMath::Clamp(FVector::Dist2D(GetActorLocation(), Projected.Location)
		/ FMath::Max(20.f, GetCharacterMovement()->MaxWalkSpeed) * 4.0 + 30.0, 60.0, 600.0);
	if (Result.Code == EPathFollowingRequestResult::AlreadyAtGoal) Arrive();
	else if (Result.Code == EPathFollowingRequestResult::Failed)
	{
		LastIssue = TEXT("No complete path to the destination. Check connected NavMesh and query filter.");
		LeavePoint(true);
	}
}

void AAmbientNPCCharacter::HandleMoveCompleted(FAIRequestID RequestID, bool bSuccess)
{
	if (bStartingMove || RequestID != MoveRequestID || (State != EAmbientNPCState::Moving && State != EAmbientNPCState::Yielding)) return;
	if (bSuccess) Arrive();
	else { LastIssue = TEXT("Move failed, was blocked or was interrupted."); LeavePoint(true); }
}

void AAmbientNPCCharacter::Arrive()
{
	if (!IsValid(CurrentPoint)) { LeavePoint(true); return; }
	GetCharacterMovement()->StopMovementImmediately();
	if (CanUseAnimation(StopAnimation))
	{
		ChangeState(EAmbientNPCState::Stopping);
		StateEndTime = GetWorld()->GetTimeSeconds() + StopAnimation->GetPlayLength();
		UpdateAnimation();
	}
	else StartActivity();
}

void AAmbientNPCCharacter::StartActivity()
{
	if (!IsValid(CurrentPoint)) { LeavePoint(true); return; }
	ChangeState(EAmbientNPCState::Activity);
	CurrentPoint->MarkArrived(this);
	bConversationStarted = false;
	const double Now = GetWorld()->GetTimeSeconds();
	StateEndTime = Now + (CurrentPoint->Activity == EAmbientActivity::Conversation
		? FMath::Max(1.f, CurrentPoint->PartnerWaitSeconds)
		: Random.FRandRange(FMath::Max(1.f, CurrentPoint->MinStaySeconds), FMath::Max(1.f, FMath::Max(CurrentPoint->MinStaySeconds, CurrentPoint->MaxStaySeconds))));
	UpdateAnimation();
}

void AAmbientNPCCharacter::LeavePoint(bool bFailed)
{
	// Switch state before StopMovement: abort completion may be delivered synchronously.
	ChangeState(EAmbientNPCState::Waiting);
	if (IsValid(CurrentPoint))
	{
		if (bFailed)
		{
			RetryAfter.Add(CurrentPoint.Get(), GetWorld()->GetTimeSeconds() + 30.f);
			if (LastIssue.IsEmpty()) LastIssue = TEXT("Target unavailable, movement stalled, timed out, or player remained in the way.");
		}
		else LastPoint = CurrentPoint;
		CurrentPoint->Release(this);
	}
	CurrentPoint = nullptr;
	SlotIndex = INDEX_NONE;
	bConversationStarted = false;
	if (AAmbientNPCController* AI = Cast<AAmbientNPCController>(GetController())) AI->StopMovement();
	NextDecisionTime = GetWorld()->GetTimeSeconds() + Random.FRandRange(1.f, 3.f);
}

bool AAmbientNPCCharacter::CanUseAnimation(UAnimationAsset* Animation)
{
	if (!Animation) return false;
	const USkeletalMesh* NPCMeshAsset = GetMesh()->GetSkeletalMeshAsset();
	const UAnimSequence* Sequence = Cast<UAnimSequence>(Animation);
	const bool bValid = NPCMeshAsset && NPCMeshAsset->GetSkeleton() && Animation->GetSkeleton() == NPCMeshAsset->GetSkeleton()
		&& (!Sequence || !Sequence->HasRootMotion());
	if (!bValid && !WarnedAnimations.Contains(Animation))
	{
		WarnedAnimations.Add(Animation);
		UE_LOG(LogTemp, Warning, TEXT("%s: %s must use the NPC's exact skeleton and have root motion disabled. Use an in-place/retargeted copy."), *GetName(), *Animation->GetName());
	}
	return bValid;
}

void AAmbientNPCCharacter::PlaySequence(UAnimationAsset* Animation, bool bLoop, float Rate)
{
	if (!CanUseAnimation(Animation)) return;
	if (PlayingAnimation != Animation || bPlayingLoop != bLoop)
	{
		GetMesh()->PlayAnimation(Animation, bLoop);
		PlayingAnimation = Animation;
		bPlayingLoop = bLoop;
	}
	GetMesh()->SetPlayRate(FMath::Clamp(Rate, .1f, 3.f));
}

void AAmbientNPCCharacter::UpdateAnimation()
{
	if (State == EAmbientNPCState::Sleeping) return;
	// Turn smoothly toward a landmark/partner instead of snapping at arrival.
	if ((State == EAmbientNPCState::Activity || State == EAmbientNPCState::Stopping) && IsValid(CurrentPoint))
	{
		FRotator Facing = CurrentPoint->GetSlotTransform(SlotIndex).Rotator();
		if (IsValid(CurrentPoint->LookAtActor))
			Facing = (CurrentPoint->LookAtActor->GetActorLocation() - GetActorLocation()).Rotation();
		Facing.Pitch = Facing.Roll = 0.f;
		SetActorRotation(FMath::RInterpConstantTo(GetActorRotation(), Facing, .1f, 120.f));
	}
	if (!bAutomaticAnimation) return;
	if (State == EAmbientNPCState::Stopping && CanUseAnimation(StopAnimation))
	{
		PlaySequence(StopAnimation, false);
		return;
	}
	UAnimSequence* ActivityAnimation = nullptr;
	if (State == EAmbientNPCState::Activity && IsValid(CurrentPoint))
	{
		switch (CurrentPoint->Activity)
		{
		case EAmbientActivity::LookAround: ActivityAnimation = LookAroundAnimation; break;
		case EAmbientActivity::Dance: ActivityAnimation = DanceAnimation; break;
		case EAmbientActivity::Conversation:
			if (bConversationStarted && CurrentPoint->GetArrivedCount() >= 2)
				ActivityAnimation = bSpeaking ? TalkAnimation.Get() : ListenAnimation.Get();
			break;
		default: break;
		}
	}
	if (CanUseAnimation(ActivityAnimation)) { PlaySequence(ActivityAnimation); return; }
	const float CurrentSpeed = GetVelocity().Size2D();
	if (CanUseAnimation(LocomotionBlendSpace))
	{
		PlaySequence(LocomotionBlendSpace);
		if (UAnimSingleNodeInstance* Instance = GetMesh()->GetSingleNodeInstance())
			Instance->SetBlendSpacePosition(FVector(CurrentSpeed, 0, 0));
	}
	else if (State == EAmbientNPCState::Moving && CurrentSpeed > 10.f && CanUseAnimation(MoveAnimation))
		PlaySequence(MoveAnimation, true, CurrentSpeed / FMath::Max(1.f, AnimationReferenceSpeed));
	else PlaySequence(IdleAnimation);
}
