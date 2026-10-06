// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Algo/Sort.h"

#include "GuidanceUtils.h"

#include "KD2Tree.generated.h"

/**
 * 
 */
UCLASS()
class KHUGENG_API UKD2Tree : public UObject
{
	GENERATED_BODY()
	
public:
	void Empty();
	void Build(const TArray<FVector>& Source);
	TPair<int32, double> SearchNearest(FVector Point);
	int32 Num() const { return Vectors.Num(); }
	FVector Get(int32 Index) const;

private:
	void Sort(int32 LeftIndex, int32 RightIndex, int32 Depth);
	void Search(int32 LeftIndex, int32 RightIndex, int32 Depth);
	void UpdateSearch(int32 Index, double DistanceSqr);

	UPROPERTY()
	TArray<FVector> Vectors;

	int32 BestIndex;
	double BestDistSqr;
	FVector Target;
};
