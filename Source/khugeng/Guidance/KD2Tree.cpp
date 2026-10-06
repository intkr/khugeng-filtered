// Fill out your copyright notice in the Description page of Project Settings.


#include "Guidance/KD2Tree.h"

void UKD2Tree::Empty()
{
	Vectors.Empty();
}

void UKD2Tree::Build(const TArray<FVector>& Source)
{
	Vectors.Append(Source);
	Sort(0, Vectors.Num(), 0);
}

TPair<int32, double> UKD2Tree::SearchNearest(FVector Point)
{
	Target = Point;
	BestIndex = -1;
	BestDistSqr = TNumericLimits<double>::Max();

	if (!Vectors.IsEmpty())
	{
		Search(0, Vectors.Num(), 0);
	}

	return TPair<int32, double>(BestIndex, BestDistSqr);
}

FVector UKD2Tree::Get(int32 Index) const
{
	return Vectors[Index];
}

void UKD2Tree::Sort(int32 LeftIndex, int32 RightIndex, int32 Depth)
{
	if (RightIndex - LeftIndex <= 1)
	{
		return;
	}

	EAxis::Type Axis = (EAxis::Type)((Depth & 1) + 1);
	TArrayView<FVector> Range(Vectors.GetData() + LeftIndex, RightIndex - LeftIndex);
	Algo::Sort(
		Range,
		[Axis](const FVector& Lhs, const FVector& Rhs)
		{
			return Lhs.GetComponentForAxis(Axis) < Rhs.GetComponentForAxis(Axis);
		}
	);

	int32 MidIndex = (LeftIndex + RightIndex) / 2;
	Sort(LeftIndex, MidIndex, Depth + 1);
	Sort(MidIndex + 1, RightIndex, Depth + 1);
}

void UKD2Tree::Search(int32 LeftIndex, int32 RightIndex, int32 Depth)
{
	if (RightIndex <= LeftIndex)
	{
		return;
	}

	int32 MidIndex = (LeftIndex + RightIndex) / 2;
	const FVector& Mid = Vectors[MidIndex];

	double DistSqr = FVector::DistSquared2D(Target, Mid);
	if (DistSqr < BestDistSqr)
	{
		UpdateSearch(MidIndex, DistSqr);
	}

	EAxis::Type Axis = (EAxis::Type)((Depth & 1) + 1);
	double Diff = Target.GetComponentForAxis(Axis) - Mid.GetComponentForAxis(Axis);
	double DiffSqr = Diff * Diff;

	if (Diff < 0.0)
	{
		Search(LeftIndex, MidIndex, Depth + 1);
		if (DiffSqr < BestDistSqr)
		{
			Search(MidIndex + 1, RightIndex, Depth + 1);
		}
	}
	else
	{
		Search(MidIndex + 1, RightIndex, Depth + 1);
		if (DiffSqr < BestDistSqr)
		{
			Search(LeftIndex, MidIndex, Depth + 1);
		}
	}
}

void UKD2Tree::UpdateSearch(int32 Index, double DistanceSqr)
{
	BestIndex = Index;
	BestDistSqr = DistanceSqr;
}
