#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "AITypes.h"
#include "AmbientActivityPoint.h"
#include "AmbientNPCCharacter.generated.h"

class UAnimSequence;
class UAnimationAsset;
class UBlendSpace;
class UNavigationQueryFilter;

UENUM(BlueprintType)
enum class EAmbientNPCState : uint8
{
	Waiting,
	Moving,
	Yielding,
	Stopping,
	Activity,
	Sleeping
};

/** Low-count, destination-based park visitors. Detour Crowd requires a connected NavMesh. */
UCLASS(Blueprintable)
class KHUGENG_API AAmbientNPCCharacter : public ACharacter
{
	GENERATED_BODY()
public:
	AAmbientNPCCharacter();
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Ambient|Behavior")
	TArray<TObjectPtr<AAmbientActivityPoint>> ActivityPoints;
	// Empty = all activities. Limit e.g. joggers to Rest/LookAround.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Behavior")
	TArray<EAmbientActivity> AllowedActivities;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Behavior")
	int32 RandomSeed = 12345;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Movement", meta=(ClampMin="20.0", Units="cm/s"))
	float MoveSpeed = 140.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Movement", meta=(ClampMin="0.0", ClampMax="0.3"))
	float SpeedVariation = 0.1f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Movement", meta=(ClampMin="10.0", ClampMax="100.0", Units="cm"))
	float ArrivalRadius = 35.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Movement")
	TSubclassOf<UNavigationQueryFilter> NavigationFilter;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Movement", meta=(ClampMin="50.0", Units="cm"))
	float PlayerYieldDistance = 180.f;
	// Zero preserves unrestricted destination selection for existing levels.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Movement", meta=(ClampMin="0.0", Units="cm"))
	float MaxDestinationDistance = 0.f;
	void SetPopulationEnabled(bool bEnabled);
	// Assign same-skeleton, in-place sequences. Root-motion sequences are rejected.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Animation")
	TObjectPtr<UAnimSequence> MoveAnimation;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Animation")
	TObjectPtr<UAnimSequence> IdleAnimation;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Animation")
	TObjectPtr<UAnimSequence> StopAnimation;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Animation")
	TObjectPtr<UAnimSequence> TalkAnimation;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Animation")
	TObjectPtr<UAnimSequence> ListenAnimation;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Animation")
	TObjectPtr<UAnimSequence> LookAroundAnimation;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Animation")
	TObjectPtr<UAnimSequence> DanceAnimation;
	// Optional 1D BlendSpace with horizontal axis Speed in cm/s, for smooth idle/move blending.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Animation")
	TObjectPtr<UBlendSpace> LocomotionBlendSpace;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Animation", meta=(ClampMin="1.0", Units="cm/s"))
	float AnimationReferenceSpeed = 140.f;
	// Disable only when supplying your own Animation Blueprint using the exposed state/velocity.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Animation")
	bool bAutomaticAnimation = true;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Performance", meta=(ClampMin="500.0", Units="cm"))
	float SimulationDistance = 6000.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Performance", meta=(ClampMin="0.0", Units="cm"))
	float SleepHysteresis = 1000.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Performance")
	bool bCastNPCShadows = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Performance")
	bool bDistanceAnimationLOD = true;
	void ApplyDistanceAnimationLOD(float Distance);
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="Ambient|Runtime")
	EAmbientNPCState State = EAmbientNPCState::Waiting;
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="Ambient|Runtime")
	TObjectPtr<AAmbientActivityPoint> CurrentPoint;
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="Ambient|Runtime")
	bool bSpeaking = false;
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="Ambient|Runtime")
	FString LastIssue;
	UFUNCTION(BlueprintImplementableEvent, Category="Ambient|Behavior")
	void OnAmbientStateChanged(EAmbientNPCState NewState);
	void HandleMoveCompleted(FAIRequestID RequestID, bool bSuccess);
protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
private:
	FTimerHandle BehaviorTimer;
	FTimerHandle AnimationTimer;
	FRandomStream Random;
	FAIRequestID MoveRequestID;
	TWeakObjectPtr<AAmbientActivityPoint> LastPoint;
	TMap<TWeakObjectPtr<AAmbientActivityPoint>, double> RetryAfter;
	TSet<TWeakObjectPtr<UAnimationAsset>> WarnedAnimations;
	UPROPERTY(Transient)
	TObjectPtr<UAnimationAsset> PlayingAnimation;
	int32 SlotIndex = INDEX_NONE;
	double StateEndTime = 0.0;
	double NextDecisionTime = 0.0;
	double ProgressCheckTime = 0.0;
	double MoveDeadline = 0.0;
	FVector ProgressLocation = FVector::ZeroVector;
	bool bPopulationEnabled = true;
	bool bStartingMove = false;
	bool bConversationStarted = false;
	bool bPlayingLoop = true;
	int32 AnimationLODTier = INDEX_NONE;
	bool bHasSleepState = false;
	bool bWasMovementTickEnabled = true;
	bool bWasMeshTickEnabled = true;
	ECollisionEnabled::Type SavedCollision = ECollisionEnabled::QueryAndPhysics;
	void Think();
	void ChooseDestination();
	void Arrive();
	void StartActivity();
	void LeavePoint(bool bFailed);
	void ChangeState(EAmbientNPCState NewState);
	void SetSleeping(bool bSleep);
	bool IsPlayerInFront() const;
	bool CanUseAnimation(UAnimationAsset* Animation);
	void UpdateAnimation();
	void PlaySequence(UAnimationAsset* Animation, bool bLoop = true, float Rate = 1.f);
};
