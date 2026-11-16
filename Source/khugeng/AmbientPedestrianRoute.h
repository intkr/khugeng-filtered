#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "AmbientPedestrianRoute.generated.h"

class USplineComponent;
class USkeletalMeshComponent;
class USkeletalMesh;
class UAnimSequence;

/** A small, decorative crowd following a hand-authored footpath; no navigation or collision. */
UCLASS(Blueprintable)
class KHUGENG_API AAmbientPedestrianRoute : public AActor
{
	GENERATED_BODY()
public:
	AAmbientPedestrianRoute();
	virtual void Tick(float DeltaSeconds) override;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Ambient NPC")
	TObjectPtr<USplineComponent> Route;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient NPC|Appearance")
	TObjectPtr<USkeletalMesh> PersonMesh;
	// Use an in-place sequence compatible with PersonMesh's skeleton.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient NPC|Appearance")
	TObjectPtr<UAnimSequence> MovementAnimation;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient NPC|Appearance")
	FRotator MeshRotationOffset = FRotator(0.f, -90.f, 0.f);
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient NPC|Appearance")
	FVector MeshOffset = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient NPC|Appearance", meta=(ClampMin="0.01"))
	float PersonScale = 1.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient NPC|Movement", meta=(ClampMin="1", ClampMax="20"))
	int32 PersonCount = 4;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient NPC|Movement", meta=(ClampMin="1.0", Units="cm/s"))
	float Speed = 140.f;
	// Speed represented by the animation at playback rate 1. Match this to avoid foot sliding.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient NPC|Movement", meta=(ClampMin="1.0", Units="cm/s"))
	float AnimationReferenceSpeed = 140.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient NPC|Movement", meta=(ClampMin="0.0", ClampMax="0.3"))
	float SpeedVariation = 0.1f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient NPC|Movement")
	bool bReverseDirection = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient NPC|Movement")
	int32 RandomSeed = 12345;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient NPC|Performance", meta=(ClampMin="100.0", Units="cm"))
	float NearDistance = 2000.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient NPC|Performance", meta=(ClampMin="200.0", Units="cm"))
	float HideDistance = 8000.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient NPC|Performance")
	bool bCastShadows = false;
protected:
	virtual void BeginPlay() override;
private:
	UPROPERTY(Transient)
	TArray<TObjectPtr<USkeletalMeshComponent>> People;
	TArray<float> StartDistances;
	TArray<float> Speeds;
	double StartTime = 0.0;
	void UpdatePeople();
};
