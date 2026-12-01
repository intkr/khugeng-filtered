#include "QuestEncounterSpawner.h"
#include "QuestGiverActor.h"
#include "QuestActor.h"
#include "QuestObjectiveActor.h"
#include "QuestInteractionActor.h"
#include "QuestJournalSubsystem.h"
#include "PlayerTelemetrySubsystem.h"
#include "AIController.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"

namespace
{
	bool HasOpenDialogue(UWorld* World)
	{
		for (TActorIterator<AQuestInteractionActor> It(World); It; ++It)
			if (It->IsDialogueOpen()) return true;
		return false;
	}
}

AQuestApproachCharacter::AQuestApproachCharacter()
{
	PrimaryActorTick.bCanEverTick = false;
	AIControllerClass = AAIController::StaticClass();
	AutoPossessAI = EAutoPossessAI::Spawned;
	bUseControllerRotationYaw = false;
	GetCapsuleComponent()->InitCapsuleSize(34.f, 90.f);
	GetCapsuleComponent()->SetCanEverAffectNavigation(false);
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
	GetCapsuleComponent()->SetGenerateOverlapEvents(false);
	GetMesh()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	GetMesh()->SetComponentTickEnabled(false);
	GetMesh()->SetVisibility(false);
	GetCharacterMovement()->bOrientRotationToMovement = true;
	GetCharacterMovement()->RotationRate = FRotator(0, 360, 0);
	GetCharacterMovement()->MaxAcceleration = 1000.f;
	GetCharacterMovement()->BrakingDecelerationWalking = 1000.f;
}

void AQuestApproachCharacter::StartApproach(APawn* Player, AQuestGiverActor* Visual, AQuestEncounterSpawner* Source)
{
	TargetPlayer = Player;
	VisualNPC = Visual;
	Spawner = Source;
	Origin = GetActorLocation();
	Deadline = GetWorld()->GetTimeSeconds() + 35;
	GetCharacterMovement()->MaxWalkSpeed = Source->RunSpeed;
	if (!GetController()) SpawnDefaultController();
	Visual->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
	Visual->SetRunning(true);
	GetWorldTimerManager().SetTimer(ApproachTimer, this, &AQuestApproachCharacter::UpdateApproach, .35f, true);
	UpdateApproach();
}

void AQuestApproachCharacter::UpdateApproach()
{
	if (!TargetPlayer.IsValid() || !IsValid(VisualNPC) || !IsValid(Spawner)) { Destroy(); return; }
	AAIController* AI = Cast<AAIController>(GetController());
	if (!AI) { Spawner->LastIssue = TEXT("Encounter has no AI controller."); Destroy(); return; }
	const double Now = GetWorld()->GetTimeSeconds();
	if (!bStartedConversation && VisualNPC->IsInConversation())
	{
		bStartedConversation = true;
		Spawner->MarkPresented();
	}
	if (bStartedConversation && !bDeparting)
	{
		if (VisualNPC->IsInConversation()) return;
		bDeparting = true;
		VisualNPC->BeginDeparture();
		Deadline = Now + 15;
		VisualNPC->SetRunning(true);
		AI->MoveToLocation(Origin, 100.f, false, true, true, false, nullptr, false);
	}
	if (bDeparting)
	{
		if (Now >= Deadline || FVector::Dist2D(GetActorLocation(), Origin) < 150.f) Destroy();
		return;
	}
	if (Now >= Deadline || !Spawner->CanScheduleEncounter())
	{
		Spawner->LastIssue = TEXT("Approach timed out or quest eligibility ended.");
		Spawner->RecordEncounterEvent(TEXT("encounter_aborted"));
		Destroy();
		return;
	}
	if (HasOpenDialogue(GetWorld())) { AI->StopMovement(); return; }
	const APawn* Player = TargetPlayer.Get();
	GetCharacterMovement()->MaxWalkSpeed = FMath::Max(Spawner->RunSpeed,
		FMath::Min(Spawner->CatchUpSpeed, static_cast<float>(Player->GetVelocity().Size2D()) + 120.f));
	const FVector Forward = (Player->GetController() ? Player->GetController()->GetControlRotation().Vector() : Player->GetActorForwardVector()).GetSafeNormal2D();
	const FVector ToNPC = (VisualNPC->GetActorLocation() - Player->GetActorLocation()).GetSafeNormal2D();
	if (FVector::Dist(VisualNPC->GetActorLocation(), Player->GetActorLocation()) <= VisualNPC->InteractionDistance * .85f
		&& FVector::DotProduct(Forward, ToNPC) > .2f)
	{
		AI->StopMovement();
		SetActorRotation(FRotator(0, (Player->GetActorLocation() - GetActorLocation()).Rotation().Yaw, 0));
		VisualNPC->SetRunning(false);
		for (TActorIterator<AQuestInteractionActor> It(GetWorld()); It; ++It)
		{
			if (It->TryStartConversation(VisualNPC))
			{
				bStartedConversation = true;
				Spawner->MarkPresented();
				Spawner->RecordEncounterEvent(TEXT("encounter_dialogue_started"));
				return;
			}
		}
	}
	VisualNPC->SetRunning(true);
	// Enter the participant's forward view before opening dialogue; do not freeze
	// their camera with the requesting NPC still behind them.
	const FVector MeetPoint = Player->GetActorLocation() + Forward * 200.f;
	if (!bHasMeetPoint || FVector::DistSquared(MeetPoint, LastMeetPoint) > FMath::Square(100.f) || AI->GetMoveStatus() == EPathFollowingStatus::Idle)
	{
		LastMeetPoint = MeetPoint;
		bHasMeetPoint = true;
		if (AI->MoveToLocation(MeetPoint, 40.f, false, true, true, false, nullptr, false) == EPathFollowingRequestResult::Failed)
		{
			Spawner->LastIssue = TEXT("No complete path to the player.");
			Spawner->RecordEncounterEvent(TEXT("encounter_aborted"));
			Destroy();
		}
	}
}

void AQuestApproachCharacter::EndPlay(const EEndPlayReason::Type Reason)
{
	GetWorldTimerManager().ClearTimer(ApproachTimer);
	if (IsValid(VisualNPC)) VisualNPC->Destroy();
	if (AAIController* AI = Cast<AAIController>(GetController())) { AI->StopMovement(); AI->Destroy(); }
	Super::EndPlay(Reason);
}

AQuestEncounterSpawner::AQuestEncounterSpawner()
{
	PrimaryActorTick.bCanEverTick = false;
}

bool AQuestEncounterSpawner::CanScheduleEncounter() const
{
	return GetEligibilityIssue().IsEmpty();
}

FString AQuestEncounterSpawner::GetEligibilityIssue() const
{
	if (!bEnabled) return TEXT("Encounter is disabled.");
	if (bEncounterResolved) return TEXT("Encounter has already been presented.");
	if (!IsValid(NPCDefinition) || !NPCDefinition->bEncounterTemplate) return TEXT("Assign an NPC with Encounter Template enabled.");
	if (!IsValid(NPCDefinition->QuestToOffer)) return TEXT("NPC definition has no quest to offer.");
	if (NPCDefinition->QuestToOffer->bQuestActive || NPCDefinition->QuestToOffer->bQuestCompleted) return TEXT("Side quest already accepted or completed.");
	if (bRequireSpecificMainQuest)
		return IsValid(RequiredMainQuest) && RequiredMainQuest->QuestType == EQuestType::Main && RequiredMainQuest->bQuestActive
			? FString() : TEXT("Waiting for the specified main quest to be accepted.");
	for (TActorIterator<AQuestActor> It(GetWorld()); It; ++It)
		if (It->QuestType == EQuestType::Main && It->bQuestActive) return FString();
	return TEXT("Waiting for any main quest to be accepted.");
}

void AQuestEncounterSpawner::BeginPlay()
{
	Super::BeginPlay();
	Random.Initialize(RandomSeed);
	if (!IsValid(NPCDefinition) || !NPCDefinition->bEncounterTemplate)
	{
		LastIssue = TEXT("Assign an NPC definition with Encounter Template enabled.");
		UE_LOG(LogTemp, Warning, TEXT("%s: %s"), *GetName(), *LastIssue);
		return;
	}
	GetWorldTimerManager().SetTimer(SchedulerTimer, this, &AQuestEncounterSpawner::CheckEncounter, 1.f, true);
}

void AQuestEncounterSpawner::EndPlay(const EEndPlayReason::Type Reason)
{
	GetWorldTimerManager().ClearTimer(SchedulerTimer);
	if (ActiveEncounter.IsValid()) ActiveEncounter->Destroy();
	Super::EndPlay(Reason);
}

void AQuestEncounterSpawner::MarkPresented()
{
	bEncounterResolved = true;
	GetWorldTimerManager().ClearTimer(SchedulerTimer);
}

void AQuestEncounterSpawner::CheckEncounter()
{
	if (ActiveEncounter.IsValid()) return;
	const FString Issue = GetEligibilityIssue();
	if (!Issue.IsEmpty())
	{
		if (LastIssue != Issue) UE_LOG(LogTemp, Log, TEXT("%s: %s"), *GetName(), *Issue);
		LastIssue = Issue;
		SpawnAt = -1;
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	if (SpawnAt < 0)
	{
		LastIssue.Reset();
		SpawnAt = Now + Random.FRandRange(FMath::Max(1.f, MinimumDelay), FMath::Max(FMath::Max(1.f, MinimumDelay), MaximumDelay));
		RecordEncounterEvent(TEXT("encounter_scheduled"));
		return;
	}
	if (Now < SpawnAt || HasOpenDialogue(GetWorld())) return;
	// One approaching quest NPC at a time across all spawners.
	for (TActorIterator<AQuestApproachCharacter> It(GetWorld()); It; ++It) return;
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	APawn* Player = PC ? PC->GetPawn() : nullptr;
	if (Player && SpawnEncounter(Player)) SpawnAt = -1;
	else
	{
		UE_LOG(LogTemp, Log, TEXT("%s: %s"), *GetName(), *LastIssue);
		RecordEncounterEvent(TEXT("encounter_spawn_deferred"));
		SpawnAt = Now + 10.f;
	}
}

bool AQuestEncounterSpawner::SpawnEncounter(APawn* Player)
{
	UNavigationSystemV1* Nav = UNavigationSystemV1::GetCurrent(GetWorld());
	if (!Nav) { LastIssue = TEXT("No navigation system; encounter deferred."); return false; }
	const APlayerController* PC = Cast<APlayerController>(Player->GetController());
	FVector Eye = Player->GetActorLocation();
	FRotator View = Player->GetActorRotation();
	if (PC) PC->GetPlayerViewPoint(Eye, View);
	const float MinDistance = FMath::Max(500.f, SpawnMinimumDistance);
	const float MaxDistance = FMath::Max(MinDistance, SpawnMaximumDistance);
	FNavLocation PlayerNav;
	if (!Nav->ProjectPointToNavigation(Player->GetActorLocation(), PlayerNav, FVector(250,250,600)))
	{
		LastIssue = TEXT("Player is outside navigation coverage; waiting for a reachable path.");
		return false;
	}
	int32 ProjectedCount = 0, PathCount = 0, BlockedCount = 0;
	for (int32 Attempt = 0; Attempt < 12; ++Attempt)
	{
		// Side/rear hemisphere keeps the creation outside the player's current view.
		const float Angle = View.Yaw + Random.FRandRange(100.f, 260.f);
		const FVector Candidate = Player->GetActorLocation() + FRotator(0, Angle, 0).Vector() * Random.FRandRange(MinDistance, MaxDistance);
		FNavLocation Point;
		if (!Nav->ProjectPointToNavigation(Candidate, Point, FVector(350,350,600))) continue;
		++ProjectedCount;
		if (FVector::Dist2D(Point.Location, Player->GetActorLocation()) < MinDistance) continue;
		const FVector Direction = (Point.Location - Eye).GetSafeNormal2D();
		if (FVector::DotProduct(View.Vector().GetSafeNormal2D(), Direction) > -.1f) continue;
		const UNavigationPath* Path = Nav->FindPathToLocationSynchronously(GetWorld(), Point.Location, PlayerNav.Location);
		if (!Path || !Path->IsValid() || Path->IsPartial()) continue;
		++PathCount;
		const FRotator Facing = (Player->GetActorLocation() - Point.Location).Rotation();
		FActorSpawnParameters CarrierParams;
		CarrierParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButDontSpawnIfColliding;
		AQuestApproachCharacter* Carrier = GetWorld()->SpawnActor<AQuestApproachCharacter>(Point.Location + FVector(0,0,92), FRotator(0,Facing.Yaw,0), CarrierParams);
		if (!Carrier) { ++BlockedCount; continue; }
		FActorSpawnParameters VisualParams;
		VisualParams.Template = NPCDefinition;
		VisualParams.bDeferConstruction = true;
		VisualParams.Owner = this;
		VisualParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		const FTransform Transform(FRotator(0,Facing.Yaw,0), Carrier->GetActorLocation() - FVector(0,0,90), NPCDefinition->GetActorScale3D());
		AQuestGiverActor* Visual = GetWorld()->SpawnActor<AQuestGiverActor>(NPCDefinition->GetClass(), Transform, VisualParams);
		if (!Visual) { Carrier->Destroy(); continue; }
		Visual->bEncounterTemplate = false;
		Visual->SetActorHiddenInGame(false);
		Visual->FinishSpawning(Transform);
		// A placed actor template carries a non-identity root transform. Construction
		// may compose it with the spawn transform; normalize the finished instance
		// before attaching it to the navigation carrier.
		Visual->SetActorTransform(Transform, false, nullptr, ETeleportType::TeleportPhysics);
		ActiveEncounter = Carrier;
		LastIssue.Reset();
		RecordEncounterEvent(TEXT("encounter_spawned"));
		Carrier->StartApproach(Player, Visual, this);
		return true;
	}
	LastIssue = FString::Printf(TEXT("No safe encounter point: projected=%d, complete_paths=%d, blocked_spawns=%d; retrying later."), ProjectedCount, PathCount, BlockedCount);
	return false;
}

void AQuestEncounterSpawner::RecordEncounterEvent(const FString& EventName) const
{
	if (!IsValid(NPCDefinition)) return;
	UGameInstance* GI = GetWorld()->GetGameInstance();
	UPlayerTelemetrySubsystem* Recorder = GI ? GI->GetSubsystem<UPlayerTelemetrySubsystem>() : nullptr;
	UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>();
	if (!Recorder || !Journal) return;
	AQuestActor* Quest = NPCDefinition->QuestToOffer;
	AQuestActor* Tracked = Journal->GetTrackedQuest();
	TArray<FString> IDs;
	for (AQuestActor* Active : Journal->GetActiveQuests()) IDs.Add(Active->GetStableQuestId());
	Recorder->RecordQuestEvent(EventName, Quest ? Quest->GetStableQuestId() : FString(), TEXT("side"), FString(),
		NPCDefinition->GetStableNPCId().ToString(), Tracked ? Tracked->GetStableQuestId() : FString(), FString::Join(IDs, TEXT("|")), TEXT("encounter"));
}
