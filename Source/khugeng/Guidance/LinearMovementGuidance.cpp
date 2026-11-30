// Fill out your copyright notice in the Description page of Project Settings.


#include "Guidance/LinearMovementGuidance.h"

ALinearMovementGuidance::ALinearMovementGuidance()
{
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

	Mesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Mesh"));
	Mesh->SetupAttachment(RootComponent);

	FadeTimeline = CreateDefaultSubobject<UTimelineComponent>(TEXT("FadeTimeline"));
	MovementTimeline = CreateDefaultSubobject<UTimelineComponent>(TEXT("MovementTimeline"));
}

void ALinearMovementGuidance::InitializeGuide(float Duration, FLinearMovementGuidanceParameters Parameters)
{
	ScaleMesh(Parameters.Scale);

	float FadeDuration = GetFadeAnimationDuration(Duration);
	SetupFadeAnimation(FadeDuration);
	SetupMovement(Duration, Parameters.Speed);
	StartTimers(Duration, FadeDuration);
}

void ALinearMovementGuidance::StartTimers(float Duration, float AnimationDuration)
{
	double Seconds = UGameplayStatics::GetTimeSeconds(this);

	FTimerManager& TimerManager = GetWorldTimerManager();

	PlayIntroAnimation();
	SetTimerOrCall(FadeOutTimerHandle, [this]() { PlayOutroAnimation(); }, Duration - AnimationDuration);
	SetTimerOrCall(LifetimeTimerHandle, [this]() { DestroySelf(); }, Duration);

	PlayMovementAnimation();
}

float ALinearMovementGuidance::GetFadeAnimationDuration(float Lifetime) const
{
	return FMath::Min(Lifetime * 0.25f, 0.6f);
}

void ALinearMovementGuidance::SetupFadeAnimation(float Duration)
{
	UCurveFloat* Curve = NewObject<UCurveFloat>(this);
	FRichCurve& FloatCurve = Curve->FloatCurve;
	AddToCurve(FloatCurve, 0.0f, 0.0f, RCIM_Cubic);
	AddToCurve(FloatCurve, Duration, 1.0f, RCIM_Cubic);

	FOnTimelineFloat ProgressCallback;
	ProgressCallback.BindUFunction(this, FName("UpdateOpacity"));
	FadeTimeline->AddInterpFloat(Curve, ProgressCallback);
}

void ALinearMovementGuidance::PlayIntroAnimation()
{
	FadeTimeline->PlayFromStart();
}

void ALinearMovementGuidance::PlayOutroAnimation()
{
	FadeTimeline->ReverseFromEnd();
}

void ALinearMovementGuidance::DestroySelf()
{
	Destroy();
}

void ALinearMovementGuidance::ScaleMesh(double ScalarScale)
{
	FVector Scale = FVector(ScalarScale);
	SetActorScale3D(Scale);
}

void ALinearMovementGuidance::SetupMovement(float Duration, double Speed)
{
	FVector Location = GetActorLocation();
	FVector Velocity = GetActorRotation().Vector() * Speed;
	FVector TargetLocation = Location + Velocity * Duration;

	UCurveVector* Curve = NewObject<UCurveVector>(this);
	for (int32 Index = 0; Index < 3; Index++)
	{
		EAxis::Type Axis = (EAxis::Type)(Index + 1);
		float Start = (float)Location.GetComponentForAxis(Axis);
		float End = (float)TargetLocation.GetComponentForAxis(Axis);

		FRichCurve& FloatCurve = Curve->FloatCurves[Index];
		AddToCurve(FloatCurve, 0.0f, Start);
		AddToCurve(FloatCurve, Duration, End);
	}

	FOnTimelineVector ProgressCallback;
	ProgressCallback.BindUFunction(this, FName("UpdateLocation"));
	MovementTimeline->AddInterpVector(Curve, ProgressCallback);
}

void ALinearMovementGuidance::PlayMovementAnimation()
{
	MovementTimeline->PlayFromStart();
}

void ALinearMovementGuidance::UpdateLocation(FVector Location)
{
	SetActorLocation(Location);
}
