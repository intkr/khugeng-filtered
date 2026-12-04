// Fill out your copyright notice in the Description page of Project Settings.

#include "Guidance/GuidanceModelSettings.h"

UGuidanceModelSettings::UGuidanceModelSettings()
{
	CategoryName = TEXT("Plugins");
	SectionName = TEXT("Guidance Models");
}

FString UGuidanceModelSettings::GetIntentModelEnvValue() const
{
	switch (IntentModel)
	{
	case EGuidanceIntentModel::Rule:   return TEXT("rule");
	case EGuidanceIntentModel::Hybrid: return TEXT("hybrid");
	case EGuidanceIntentModel::RandomForest:
	default:                           return TEXT("rf");
	}
}

FString UGuidanceModelSettings::GetLostnessAlgorithmEnvValue() const
{
	switch (LostnessAlgorithm)
	{
	case EGuidanceLostnessAlgorithm::MockWeighted: return TEXT("mock_weighted");
	case EGuidanceLostnessAlgorithm::GoalProgress:
	default:                                       return TEXT("goal_progress");
	}
}
