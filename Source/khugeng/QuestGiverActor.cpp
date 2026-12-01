#include "QuestGiverActor.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"

AQuestGiverActor::AQuestGiverActor()
{
	PrimaryActorTick.bCanEverTick = false;
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	PersonMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("PersonMesh"));
	PersonMesh->SetupAttachment(SceneRoot);
	PersonMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PersonMesh->SetCanEverAffectNavigation(false);
	StaticPersonMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("StaticPersonMesh"));
	StaticPersonMesh->SetupAttachment(SceneRoot);
	StaticPersonMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	StaticPersonMesh->SetCanEverAffectNavigation(false);
	DisplayName = NSLOCTEXT("QuestNPC", "Visitor", "공원 방문객");
	DialogueLines.Add(NSLOCTEXT("QuestNPC", "Greeting", "안녕하세요. 잠시 이야기 나눌 수 있을까요?"));
	DialogueLines.Add(NSLOCTEXT("QuestNPC", "Request", "공원에서 확인해 주셨으면 하는 곳이 있어요."));
	InProgressDialogue = NSLOCTEXT("QuestNPC", "InProgress", "부탁드린 일은 잘 되어 가고 있나요?");
	CompletedDialogue = NSLOCTEXT("QuestNPC", "Completed", "도와주셔서 감사합니다. 남은 산책도 즐겁게 보내세요!");
}

FName AQuestGiverActor::GetStableNPCId() const
{
	return NPCId.IsNone() ? GetFName() : NPCId;
}

void AQuestGiverActor::BeginPlay()
{
	Super::BeginPlay();
	PersonMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	PersonMesh->bEnableUpdateRateOptimizations = true;
	PlayNPCAnimation(IdleAnimation);
	if (bEncounterTemplate)
	{
		SetActorHiddenInGame(true);
		PersonMesh->SetComponentTickEnabled(false);
		return;
	}
	GetWorldTimerManager().SetTimer(AnimationLODTimer, this, &AQuestGiverActor::UpdateAnimationLOD, .5f, true);
	UpdateAnimationLOD();
}

void AQuestGiverActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	GetWorldTimerManager().ClearTimer(AnimationLODTimer);
	Super::EndPlay(EndPlayReason);
}

void AQuestGiverActor::ApplyAnimationLOD(float Distance)
{
	const bool bSleep = bEncounterTemplate || (bDistanceAnimationLOD && !bInConversation && Distance >= FMath::Max(500.f, AnimationSleepDistance));
	PersonMesh->SetComponentTickEnabled(!bSleep);
	const float Interval = !bDistanceAnimationLOD || bInConversation || Distance < 2000.f ? 0.f : Distance < 4000.f ? .1f : .25f;
	PersonMesh->SetComponentTickInterval(Interval);
	// Use existing mesh LODs only; do not change imported assets or skeletons.
	PersonMesh->SetForcedLOD(Interval == 0.f ? 0 : FMath::Min(Interval < .2f ? 2 : 3, PersonMesh->GetNumLODs()));
}

void AQuestGiverActor::UpdateAnimationLOD()
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APawn* Player = PC ? PC->GetPawn() : nullptr;
	ApplyAnimationLOD(Player ? FVector::Dist(Player->GetActorLocation(), GetActorLocation()) : TNumericLimits<float>::Max());
}

void AQuestGiverActor::SetRunning(bool bNewRunning)
{
	if (bRunning == bNewRunning) return;
	bRunning = bNewRunning;
	PlayNPCAnimation(bNewRunning ? RunningAnimation : IdleAnimation);
}

bool AQuestGiverActor::PlayNPCAnimation(UAnimSequence* Animation)
{
	if (!Animation) return false;
	const USkeletalMesh* Mesh = PersonMesh->GetSkeletalMeshAsset();
	if (!Mesh || !Mesh->GetSkeleton() || Mesh->GetSkeleton() != Animation->GetSkeleton() || Animation->HasRootMotion())
	{
		UE_LOG(LogTemp, Warning, TEXT("%s: NPC animation %s must use the same skeleton and have root motion disabled."), *GetName(), *Animation->GetName());
		return false;
	}
	PersonMesh->PlayAnimation(Animation, true);
	return true;
}

void AQuestGiverActor::NotifyConversationStarted()
{
	bInConversation = true;
	bRunning = false;
	ApplyAnimationLOD(0.f);
	// Only enable the automatic pair when an idle sequence exists to return to.
	if (IdleAnimation && PlayNPCAnimation(IdleAnimation)) PlayNPCAnimation(TalkingAnimation);
	OnConversationStarted();
}

void AQuestGiverActor::NotifyConversationEnded()
{
	bInConversation = false;
	PlayNPCAnimation(IdleAnimation);
	UpdateAnimationLOD();
	OnConversationEnded();
}
