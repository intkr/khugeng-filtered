// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GuidanceUtils.h"
#include "Guidance.generated.h"

UCLASS()
class KHUGENG_API AGuidance : public AActor
{
	GENERATED_BODY()

public:
	AGuidance();

protected:
	void SetTimerOrCall(FTimerHandle& Handle, TFunction<void()>&& Function, float Delay);
	void AddToCurve(FRichCurve& Curve, float Time, float Value, ERichCurveInterpMode Mode = RCIM_Linear);
};
