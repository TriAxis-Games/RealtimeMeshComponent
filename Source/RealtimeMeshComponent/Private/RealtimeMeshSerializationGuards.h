// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Serialization/Archive.h"

/**
 * Checks for loads of untrusted input. An archive marks its input as untrusted by setting a max
 * serialize size, as UE's net archives do; disk, cooked and text loads never do, and nothing here
 * runs for them (some of their archives can't even report a size).
 */
namespace RealtimeMesh::SerializationGuards
{
	inline bool IsUntrustedLoad(FArchive& Ar)
	{
		return Ar.IsLoading() && Ar.GetMaxSerializeSize() > 0 && !Ar.IsTextFormat();
	}

	/** Bytes left to read in an untrusted load, or INDEX_NONE for any other archive. */
	inline int64 UntrustedRemainingBytes(FArchive& Ar)
	{
		if (!IsUntrustedLoad(Ar))
		{
			return INDEX_NONE;
		}
		const int64 Total = Ar.TotalSize();
		const int64 Position = Ar.Tell();
		return (Total >= 0 && Position >= 0 && Position <= Total) ? Total - Position : INDEX_NONE;
	}

	/**
	 * In an untrusted load, checks the element count of the TArray about to be loaded before TArray
	 * serialization allocates for it: each element takes at least MinElementBytes on the wire, so a
	 * count above the bytes left divided by that is impossible. Returns false and flags the archive
	 * when the count is negative or impossible. Other archives pass unchecked.
	 */
	inline bool CheckNextArrayCount(FArchive& Ar, int32 MinElementBytes)
	{
		const int64 Remaining = UntrustedRemainingBytes(Ar);
		if (Remaining == INDEX_NONE || Ar.IsError())
		{
			return true;
		}
		if (Remaining < static_cast<int64>(sizeof(int32)))
		{
			Ar.SetError();
			return false;
		}
		const int64 Start = Ar.Tell();
		int32 Num = 0;
		Ar << Num;
		Ar.Seek(Start);
		const int64 ElementBytes = FMath::Max(MinElementBytes, 1);
		if (Num < 0 || Num * ElementBytes > Remaining - static_cast<int64>(sizeof(int32)))
		{
			Ar.SetError();
			return false;
		}
		return true;
	}

	/** Ar << Array, with CheckNextArrayCount in front. On a rejected count the array is emptied. */
	template <typename ArrayType>
	void SerializeArrayChecked(FArchive& Ar, ArrayType& Array, int32 MinElementBytes)
	{
		if (CheckNextArrayCount(Ar, MinElementBytes))
		{
			Ar << Array;
		}
		else
		{
			Array.Empty();
		}
	}
}
