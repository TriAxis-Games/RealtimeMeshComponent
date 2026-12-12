// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCoreFwd.h"
#include "Misc/Crc.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Class.h"
#include "RealtimeMeshKeys.generated.h"

namespace RealtimeMesh
{
	// The slot for FRealtimeMeshBufferSetKey::CreateUnique: a different one on every call in this process (until 2^30
	// calls), from the negative range below -2^30, which hand-picked slots don't use.
	REALTIMEMESHCOMPONENT_API int32 AllocateUniqueKeySlot();
}

USTRUCT(BlueprintType)
struct FRealtimeMeshLODKey
{
	GENERATED_BODY()

private:
	UPROPERTY(VisibleAnywhere, Category="RealtimeMesh|Key")
	int8 LODIndex;

public:
	FRealtimeMeshLODKey() : LODIndex(INDEX_NONE) { }
	FRealtimeMeshLODKey(int32 InLODIndex) : LODIndex(InLODIndex) { }

	operator int32() const { return LODIndex; }
	int32 Index() const { return LODIndex; }

	FORCEINLINE bool operator==(const FRealtimeMeshLODKey& Other) const
	{
		return LODIndex == Other.LODIndex;
	}

	FORCEINLINE bool operator!=(const FRealtimeMeshLODKey& Other) const
	{
		return LODIndex != Other.LODIndex;
	}

	friend FORCEINLINE uint32 GetTypeHash(const FRealtimeMeshLODKey& LOD)
	{
		return GetTypeHash(LOD.LODIndex);
	}

	FString ToString() const { return TEXT("[LODKey:") + FString::FromInt(LODIndex) + TEXT("]"); }

	friend struct FRealtimeMeshBufferSetKey;
	friend struct FRealtimeMeshSectionKey;
	friend REALTIMEMESHCOMPONENT_API FArchive& operator<<(FArchive& Ar, FRealtimeMeshLODKey& Key);

	// Text export (property copy and paste, text serialization) writes every field. Exported against null defaults,
	// fields are compared with zero, so a LOD or slot of 0 would be left out and import as INDEX_NONE.
	REALTIMEMESHCOMPONENT_API bool ExportTextItem(FString& ValueStr, const FRealtimeMeshLODKey& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const;
};

template<>
struct TStructOpsTypeTraits<FRealtimeMeshLODKey> : public TStructOpsTypeTraitsBase2<FRealtimeMeshLODKey>
{
	enum { WithExportTextItem = true };
};

/**
 * Identifies a buffer set inside a LOD.
 *
 * Identity is (LODIndex, SlotIndex); the optional Name is metadata and does not affect
 * equality or hashing. Create(LODKey, FName) derives SlotIndex from the name's CRC32, so a
 * name-based key intentionally equals an explicit-index key with that value.
 */
USTRUCT(BlueprintType)
struct FRealtimeMeshBufferSetKey
{
	GENERATED_BODY()

private:
	UPROPERTY(VisibleAnywhere, Category="RealtimeMesh|Key")
	int8 LODIndex;

	UPROPERTY(VisibleAnywhere, Category="RealtimeMesh|Key")
	int32 SlotIndex;

	UPROPERTY(VisibleAnywhere, Category="RealtimeMesh|Key")
	FName SlotName;

	FRealtimeMeshBufferSetKey(int32 InLODIndex, int32 InSlotIndex, FName InSlotName)
		: LODIndex(InLODIndex)
		, SlotIndex(InSlotIndex)
		, SlotName(InSlotName)
	{ }

public:
	FRealtimeMeshBufferSetKey()
		: LODIndex(INDEX_NONE)
		, SlotIndex(INDEX_NONE)
		, SlotName(NAME_None)
	{ }

	// A key made by any factory, with a LOD in range. Name keys can have negative slots (half of all name CRCs).
	FORCEINLINE bool IsValid() const { return LODIndex >= 0 && LODIndex < REALTIME_MESH_MAX_LODS && (SlotIndex != INDEX_NONE || SlotName != NAME_None); }

	FORCEINLINE int32 Index() const { return SlotIndex; }
	FORCEINLINE const FName& Name() const { return SlotName; }

	UE_DEPRECATED(5.8, "Use Name().")
	FORCEINLINE const FName& GroupName() const { return SlotName; }

	FORCEINLINE FRealtimeMeshLODKey LOD() const { return FRealtimeMeshLODKey(LODIndex); }
	FORCEINLINE operator FRealtimeMeshLODKey() const { return FRealtimeMeshLODKey(LODIndex); }

	FORCEINLINE bool IsPartOf(const FRealtimeMeshLODKey& InLOD) const
	{
		return LOD() == InLOD;
	}

	// Identity by (LODIndex, SlotIndex). Name is metadata.
	FORCEINLINE bool operator==(const FRealtimeMeshBufferSetKey& Other) const
	{
		return LODIndex == Other.LODIndex && SlotIndex == Other.SlotIndex;
	}

	FORCEINLINE bool operator!=(const FRealtimeMeshBufferSetKey& Other) const
	{
		return !(*this == Other);
	}

	friend FORCEINLINE uint32 GetTypeHash(const FRealtimeMeshBufferSetKey& Key)
	{
		return HashCombine(GetTypeHash(Key.SlotIndex), GetTypeHash(Key.LODIndex));
	}

	FString ToString() const
	{
		return TEXT("[LODKey:") + FString::FromInt(LODIndex)
			+ TEXT(", BufferSetKey:") + FString::FromInt(SlotIndex)
			+ (SlotName != NAME_None ? (TEXT("(") + SlotName.ToString() + TEXT(")")) : FString())
			+ TEXT("]");
	}

	static FRealtimeMeshBufferSetKey Create(const FRealtimeMeshLODKey& LODKey, int32 SlotIndex, FName SlotName = NAME_None)
	{
		return FRealtimeMeshBufferSetKey(LODKey, SlotIndex, SlotName);
	}

	// Legacy name-based factory: slot index is the CRC32 of the name, stable across runs and builds.
	static FRealtimeMeshBufferSetKey Create(const FRealtimeMeshLODKey& LODKey, FName BufferSetName)
	{
		const FString NameString = BufferSetName.ToString();
		const int32 Slot = static_cast<int32>(FCrc::StrCrc32(*NameString));
		return FRealtimeMeshBufferSetKey(LODKey, Slot, BufferSetName);
	}

	// A key no other CreateUnique call in this process returns. A key saved with a mesh in another run can come up
	// again (rarely); URealtimeMeshSimple::CreateBufferSetUnique skips the slots its mesh holds.
	static FRealtimeMeshBufferSetKey CreateUnique(const FRealtimeMeshLODKey& LODKey)
	{
		const int32 Slot = RealtimeMesh::AllocateUniqueKeySlot();
		const int32 Number = Slot & 0x3FFFFFFF;
		return FRealtimeMeshBufferSetKey(LODKey, Slot, FName(TEXT("Group_Unique"), NAME_EXTERNAL_TO_INTERNAL(Number)));
	}

	friend struct FRealtimeMeshSectionKey;
	friend REALTIMEMESHCOMPONENT_API FArchive& operator<<(FArchive& Ar, FRealtimeMeshBufferSetKey& Key);

	// Text export (property copy and paste, text serialization) writes every field. Exported against null defaults,
	// fields are compared with zero, so a LOD or slot of 0 would be left out and import as INDEX_NONE.
	REALTIMEMESHCOMPONENT_API bool ExportTextItem(FString& ValueStr, const FRealtimeMeshBufferSetKey& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const;
};

template<>
struct TStructOpsTypeTraits<FRealtimeMeshBufferSetKey> : public TStructOpsTypeTraitsBase2<FRealtimeMeshBufferSetKey>
{
	enum { WithExportTextItem = true };
};

// Blueprints use a CoreRedirect for the old struct name.
using FRealtimeMeshSectionGroupKey UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetKey.") = FRealtimeMeshBufferSetKey;

/**
 * Identifies a section inside a LOD.
 *
 * Identity is (LODIndex, buffer set it was created with, Index); Name is metadata. Sections of
 * different buffer sets can share a name (every buffer set's poly group 0 is "Section_PolyGroup_0")
 * and stay distinct. The section object keeps its own BufferSetIndex binding, so rebinding it
 * doesn't change its key.
 */
USTRUCT(BlueprintType)
struct FRealtimeMeshSectionKey
{
	GENERATED_BODY()

private:
	UPROPERTY(VisibleAnywhere, Category="RealtimeMesh|Key")
	int8 LODIndex;

	UPROPERTY(VisibleAnywhere, Category="RealtimeMesh|Key")
	int32 SlotIndex;

	UPROPERTY(VisibleAnywhere, Category="RealtimeMesh|Key")
	FName SlotName;

	// Buffer set the section was created against (INDEX_NONE if none); part of the identity. The
	// section object's BufferSetIndex is authoritative for drawing and may differ after a rebind.
	UPROPERTY(VisibleAnywhere, Category="RealtimeMesh|Key")
	int32 BufferSetSlotIndex;

	FRealtimeMeshSectionKey(int32 InLODIndex, int32 InSlotIndex, FName InSlotName, int32 InBufferSetSlotIndex)
		: LODIndex(InLODIndex)
		, SlotIndex(InSlotIndex)
		, SlotName(InSlotName)
		, BufferSetSlotIndex(InBufferSetSlotIndex)
	{ }

public:
	FRealtimeMeshSectionKey()
		: LODIndex(INDEX_NONE)
		, SlotIndex(INDEX_NONE)
		, SlotName(NAME_None)
		, BufferSetSlotIndex(INDEX_NONE)
	{ }

	// A key made by any factory, with a LOD in range. Name keys can have negative slots (half of all name CRCs).
	FORCEINLINE bool IsValid() const { return LODIndex >= 0 && LODIndex < REALTIME_MESH_MAX_LODS && (SlotIndex != INDEX_NONE || SlotName != NAME_None); }

	FORCEINLINE int32 Index() const { return SlotIndex; }
	FORCEINLINE const FName& Name() const { return SlotName; }

	FORCEINLINE FRealtimeMeshLODKey LOD() const { return FRealtimeMeshLODKey(LODIndex); }
	FORCEINLINE operator FRealtimeMeshLODKey() const { return LOD(); }

	// Buffer set the section was created with; the section object's binding may differ.
	FORCEINLINE FRealtimeMeshBufferSetKey BufferSet() const
	{
		return FRealtimeMeshBufferSetKey::Create(LOD(), BufferSetSlotIndex);
	}

	UE_DEPRECATED(5.8, "Use BufferSet().")
	FORCEINLINE FRealtimeMeshBufferSetKey SectionGroup() const { return BufferSet(); }

	// Back-compat implicit conversion; prefer calling BufferSet() explicitly.
	FORCEINLINE operator FRealtimeMeshBufferSetKey() const { return BufferSet(); }

	FORCEINLINE bool IsPartOf(const FRealtimeMeshLODKey& InLOD) const
	{
		return LOD() == InLOD;
	}

	FORCEINLINE bool IsPartOf(const FRealtimeMeshBufferSetKey& InBufferSet) const
	{
		return LODIndex == InBufferSet.LOD().Index() && BufferSetSlotIndex == InBufferSet.Index();
	}

	FORCEINLINE bool IsPolyGroupKey() const
	{
		// FNameBuilder avoids FName::ToString()'s heap allocation.
		FNameBuilder Builder(SlotName);
		return Builder.ToView().StartsWith(TEXT("Section_PolyGroup"));
	}

	// Identity by (LODIndex, BufferSetSlotIndex, SlotIndex). Name is metadata.
	FORCEINLINE bool operator==(const FRealtimeMeshSectionKey& Other) const
	{
		return LODIndex == Other.LODIndex && BufferSetSlotIndex == Other.BufferSetSlotIndex && SlotIndex == Other.SlotIndex;
	}

	FORCEINLINE bool operator!=(const FRealtimeMeshSectionKey& Other) const
	{
		return !(*this == Other);
	}

	friend FORCEINLINE uint32 GetTypeHash(const FRealtimeMeshSectionKey& Key)
	{
		return HashCombine(HashCombine(GetTypeHash(Key.SlotIndex), GetTypeHash(Key.BufferSetSlotIndex)), GetTypeHash(Key.LODIndex));
	}

	FString ToString() const
	{
		return TEXT("[LODKey:") + FString::FromInt(LODIndex)
			+ TEXT(", BufferSetKey:") + FString::FromInt(BufferSetSlotIndex)
			+ TEXT(", SectionKey:") + FString::FromInt(SlotIndex)
			+ (SlotName != NAME_None ? (TEXT("(") + SlotName.ToString() + TEXT(")")) : FString())
			+ TEXT("]");
	}

	// Does not bind a buffer set; bind when creating the section on the LOD or via SetBufferSetIndex.
	static FRealtimeMeshSectionKey Create(const FRealtimeMeshLODKey& LODKey, int32 SlotIndex, FName SlotName = NAME_None, int32 BufferSetSlotIndex = INDEX_NONE)
	{
		return FRealtimeMeshSectionKey(LODKey, SlotIndex, SlotName, BufferSetSlotIndex);
	}

	// Legacy factories: slot index is the name's CRC32; the buffer set is recorded for BufferSet()
	// and FRealtimeMeshLODProxy::CreateSectionIfNotExists binds the section object to it.
	static FRealtimeMeshSectionKey Create(const FRealtimeMeshBufferSetKey& BufferSetKey, FName SectionName)
	{
		const FString NameString = SectionName.ToString();
		const int32 Slot = static_cast<int32>(FCrc::StrCrc32(*NameString));
		return FRealtimeMeshSectionKey(BufferSetKey.LOD(), Slot, SectionName, BufferSetKey.Index());
	}

	static FRealtimeMeshSectionKey Create(const FRealtimeMeshBufferSetKey& BufferSetKey, int32 SectionID)
	{
		return Create(BufferSetKey, FName(*(TEXT("Section_") + FString::FromInt(SectionID))));
	}

	// A key from a new unique name. Sections save only their name and get their slot back from it, so the slot is the
	// name's CRC, as for every name key.
	static FRealtimeMeshSectionKey CreateUnique(const FRealtimeMeshBufferSetKey& BufferSetKey)
	{
		return Create(BufferSetKey, FName(*(TEXT("Section_") + FGuid::NewGuid().ToString())));
	}

	static FRealtimeMeshSectionKey CreateForPolyGroup(const FRealtimeMeshBufferSetKey& BufferSetKey, int32 PolyGroup)
	{
		return Create(BufferSetKey, FName(*(TEXT("Section_PolyGroup_") + FString::FromInt(PolyGroup))));
	}

	friend REALTIMEMESHCOMPONENT_API FArchive& operator<<(FArchive& Ar, FRealtimeMeshSectionKey& Key);

	// Text export (property copy and paste, text serialization) writes every field. Exported against null defaults,
	// fields are compared with zero, so a LOD or slot of 0 would be left out and import as INDEX_NONE.
	REALTIMEMESHCOMPONENT_API bool ExportTextItem(FString& ValueStr, const FRealtimeMeshSectionKey& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const;
};

template<>
struct TStructOpsTypeTraits<FRealtimeMeshSectionKey> : public TStructOpsTypeTraitsBase2<FRealtimeMeshSectionKey>
{
	enum { WithExportTextItem = true };
};
