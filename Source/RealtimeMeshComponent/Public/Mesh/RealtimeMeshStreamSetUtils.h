// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Core/RealtimeMeshDataStream.h"
#include "Core/RealtimeMeshLayoutDispatch.h"
#include "Math/Box.h"

// General stream-set utilities. The RealtimeMeshAlgo namespace name is kept for source compatibility.
namespace RealtimeMeshAlgo
{
	/**
	 * Bounds of the position stream (FVector3f or FVector3d layouts).
	 * Returns an empty box if there's no position stream or it's empty.
	 */
	inline FBox3f ComputeBounds(const RealtimeMesh::FRealtimeMeshStreamSet& Streams)
	{
		FBox3f Box(ForceInit);
		const RealtimeMesh::FRealtimeMeshStream* PosStream = Streams.Find(RealtimeMesh::FRealtimeMeshStreams::Position);
		if (!PosStream || PosStream->Num() == 0)
		{
			return Box;
		}

		RealtimeMesh::TLayoutDispatch<FVector3f, FVector3d>::Visit(*PosStream,
			[&Box](auto View)
			{
				const int32 Count = View.Num();
				for (int32 i = 0; i < Count; ++i)
				{
					Box += FVector3f(View[i]);
				}
			});

		return Box;
	}
}
