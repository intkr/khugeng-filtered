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
	template<class T>
	TFunction<void()> ToTFunction(T* Object, void (T::* Function)());
	void AddToCurve(FRichCurve& Curve, float Time, float Value, ERichCurveInterpMode Mode = RCIM_Linear);
};

template<class T>
inline TFunction<void()> AGuidance::ToTFunction(T* Object, void(T::* Function)())
{
	return [Object, Function]() { if (Object) (Object->*Function)(); };
}
