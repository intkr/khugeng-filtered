// Fill out your copyright notice in the Description page of Project Settings.


#include "Guidance/Guidance.h"

// Sets default values
AGuidance::AGuidance()
{
	PrimaryActorTick.bCanEverTick = false;
}

void AGuidance::SetTimerOrCall(FTimerHandle& Handle, TFunction<void()>&& Function, float Delay)
{
	if (Delay <= 0.0f)
	{
		Function();
	}
	else
	{
		FTimerManager& TimerManager = GetWorldTimerManager();
		FTimerManagerTimerParameters Parameters;
		TimerManager.SetTimer(Handle, MoveTemp(Function), Delay, Parameters);
	}
}

void AGuidance::AddToCurve(FRichCurve& Curve, float Time, float Value, ERichCurveInterpMode Mode)
{
	FKeyHandle KeyHandle = Curve.UpdateOrAddKey(Time, Value);
	Curve.SetKeyInterpMode(KeyHandle, Mode);
}
