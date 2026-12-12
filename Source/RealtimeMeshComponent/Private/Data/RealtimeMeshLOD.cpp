// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Data/RealtimeMeshLOD.h"
#include "RealtimeMeshLockChecks.h"
#include "Data/RealtimeMeshShared.h"
#include "Data/RealtimeMeshBufferSet.h"
#include "Core/RealtimeMeshLODConfig.h"
#include "Data/RealtimeMeshUpdateBuilder.h"
#include "RenderProxy/RealtimeMeshLODProxy.h"
#include "RenderProxy/RealtimeMeshProxyCommandBatch.h"
#include "Logging/MessageLog.h"

namespace RealtimeMesh
{
	FRealtimeMeshLOD::FRealtimeMeshLOD(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshLODKey& InKey)
		: Context(InContext)
		, Key(InKey)
	{
	}

	bool FRealtimeMeshLOD::HasBufferSets(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return BufferSets.Num() > 0;
	}

	FRealtimeMeshBufferSetPtr FRealtimeMeshLOD::GetBufferSet(const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSetKey& BufferSetKey) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		if (const FRealtimeMeshBufferSetRef* Found = BufferSets.Find(BufferSetKey))
		{
			return *Found;
		}
		return FRealtimeMeshBufferSetPtr();
	}

	TOptional<FBoxSphereBounds3f> FRealtimeMeshLOD::GetLocalBounds(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return Bounds.Get();
	}

	void FRealtimeMeshLOD::Initialize(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshLODConfig& InConfig)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		Config = InConfig;
		Bounds.Reset();

		InitializeProxy(UpdateContext);
	}

	void FRealtimeMeshLOD::Reset(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		const auto BufferSetsToRemove = GetBufferSetKeys(UpdateContext);

		Config = FRealtimeMeshLODConfig();
		BufferSets.Empty();
		Bounds.Reset();

		// Otherwise the proxy keeps the stale buffer sets until an unrelated recreate.
		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			for (const FRealtimeMeshBufferSetKey& BufferSetKey : BufferSetsToRemove)
			{
				ProxyBuilder->AddLODTask(Key, [BufferSetKey](FRHICommandListBase& RHICmdList, FRealtimeMeshLODProxy& Proxy)
				{
					Proxy.RemoveBufferSet(BufferSetKey);
				});
			}
		}

		InitializeProxy(UpdateContext);

		UpdateContext.GetState().ConfigDirtyTree.Flag(Key);
		UpdateContext.GetState().BoundsDirtyTree.Flag(Key);
		UpdateContext.GetState().bNeedsCollisionUpdate = true;
	}

	void FRealtimeMeshLOD::UpdateConfig(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshLODConfig& InConfig)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		Config = InConfig;

		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			ProxyBuilder->AddLODTask(Key, [Config = Config](FRHICommandListBase& RHICmdList, FRealtimeMeshLODProxy& Proxy)
			{
				Proxy.UpdateConfig(Config);
			});
		}

		UpdateContext.GetState().ConfigDirtyTree.Flag(Key);
	}
	
	void FRealtimeMeshLOD::CreateOrUpdateBufferSet(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshBufferSetConfig& InConfig)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (!BufferSets.Contains(BufferSetKey))
		{
			BufferSets.Add(Context->CreateBufferSet(BufferSetKey));

			if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
			{
				ProxyBuilder->AddLODTask(Key, [BufferSetKey](FRHICommandListBase& RHICmdList, FRealtimeMeshLODProxy& Proxy)
				{
					Proxy.CreateBufferSetIfNotExists(BufferSetKey);
				});
			}
		}

		const auto& BufferSet = *BufferSets.Find(BufferSetKey);
		BufferSet->Initialize(UpdateContext, InConfig);
	}

	void FRealtimeMeshLOD::RemoveBufferSet(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshBufferSetKey& BufferSetKey)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (BufferSets.Remove(BufferSetKey))
		{
			if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
			{
				ProxyBuilder->AddLODTask(Key, [BufferSetKey](FRHICommandListBase& RHICmdList, FRealtimeMeshLODProxy& Proxy)
				{
					Proxy.RemoveBufferSet(BufferSetKey);
				});
			}
			MarkBoundsDirtyIfNotOverridden(UpdateContext);
			// The buffer set's collision, if it had any, goes too.
			UpdateContext.GetState().bNeedsCollisionUpdate = true;
		}
	}


	bool FRealtimeMeshLOD::Serialize(FArchive& Ar)
	{
		int32 NumBufferSets = BufferSets.Num();
		Ar << NumBufferSets;

		if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) < FRealtimeMeshVersion::DataRestructure)
		{
			BufferSets.Empty();
			for (int32 Index = 0; Index < NumBufferSets; Index++)
			{
				int32 BufferSetIndex;
				Ar << BufferSetIndex;

				FRealtimeMeshBufferSetKey BufferSetKey = FRealtimeMeshBufferSetKey::Create(Key, BufferSetIndex);
				auto BufferSet = Context->CreateBufferSet(BufferSetKey);
				BufferSet->Serialize(Ar);
				BufferSets.Add(BufferSet);
			}
		}
		else if (Ar.IsLoading())
		{
			// Key identity is (LODIndex, SlotIndex); Name is metadata. Assets older than
			// SerializeSectionGroupKeySlotIndex stored only the Name and derive the slot from its
			// CRC, which collapses same-named groups (e.g. every "PMC" group) into one key.
			const bool bHasDirectSlotIndex =
				Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) >= FRealtimeMeshVersion::SerializeSectionGroupKeySlotIndex;

			BufferSets.Empty();
			for (int32 Index = 0; Index < NumBufferSets; Index++)
			{
				FName BufferSetName;
				Ar << BufferSetName;

				FRealtimeMeshBufferSetKey BufferSetKey = FRealtimeMeshBufferSetKey::Create(Key, BufferSetName);
				if (bHasDirectSlotIndex)
				{
					int32 BufferSetSlotIndex;
					Ar << BufferSetSlotIndex;
					BufferSetKey = FRealtimeMeshBufferSetKey::Create(Key, BufferSetSlotIndex, BufferSetName);
				}

				auto BufferSet = Context->CreateBufferSet(BufferSetKey);
				BufferSet->Serialize(Ar);
				BufferSets.Add(BufferSet);
			}
		}
		else
		{
			// Always write the SlotIndex; name-only would collapse same-named groups (see load branch).
			for (const auto& BufferSet : BufferSets)
			{
				const FRealtimeMeshBufferSetKey BufferSetKey = BufferSet->GetKey_AssumesLocked();
				FName BufferSetName = BufferSetKey.Name();
				Ar << BufferSetName;
				int32 BufferSetSlotIndex = BufferSetKey.Index();
				Ar << BufferSetSlotIndex;
				BufferSet->Serialize(Ar);
			}
		}

		Ar << Config;
		Ar << Bounds;
		return true;
	}

	void FRealtimeMeshLOD::InitializeProxy(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			ProxyBuilder->AddLODTask(Key, [Config = Config](FRHICommandListBase& RHICmdList, FRealtimeMeshLODProxy& Proxy)
			{
				Proxy.UpdateConfig(Config);
			});
		
			for (const auto& BufferSet : BufferSets)
			{
				ProxyBuilder->AddLODTask(Key, [BufferSetKey = BufferSet->GetKey(UpdateContext)](FRHICommandListBase& RHICmdList, FRealtimeMeshLODProxy& Proxy)
				{
					Proxy.CreateBufferSetIfNotExists(BufferSetKey);
				});

				BufferSet->InitializeProxy(UpdateContext);
			}
		}
	}


	TSet<FRealtimeMeshBufferSetKey> FRealtimeMeshLOD::GetBufferSetKeys(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		TSet<FRealtimeMeshBufferSetKey> BufferSetKeys;
		for (const auto& BufferSet : BufferSets)
		{
			BufferSetKeys.Add(BufferSet->GetKey(LockContext));
		}
		return BufferSetKeys;
	}

	void FRealtimeMeshLOD::FinalizeUpdate(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		// Only descend into groups the update touched, found from the dirty trees (which hold only what this update
		// flagged) so the cost follows the edit, not the number of groups. Stream-only edits don't flag the bounds
		// tree, so the stream trees count too. A group's FinalizeUpdate only flags itself and this LOD.
		FRealtimeMeshUpdateState& State = UpdateContext.GetState();
		TBitArray<TInlineAllocator<16>> Touched(false, BufferSets.GetMaxIndex());
		auto MarkTouched = [&](const FRealtimeMeshBufferSetKey& BufferSetKey)
		{
			const FSetElementId Id = BufferSets.FindId(BufferSetKey);
			if (Id.IsValidId())
			{
				Touched[Id.AsInteger()] = true;
			}
		};
		State.BoundsDirtyTree.ForEachDirtyEntry([&](int32 LODIndex, int32 BufferSetSlot)
		{
			if (LODIndex == Key.Index() && BufferSetSlot != INDEX_NONE)
			{
				MarkTouched(FRealtimeMeshBufferSetKey::Create(Key, BufferSetSlot));
			}
		});
		State.StreamRangeDirtyTree.ForEach([&](const FRealtimeMeshSectionKey& SectionKey)
		{
			if (SectionKey.LOD() == Key)
			{
				MarkTouched(SectionKey.BufferSet());
			}
		});
		State.StreamDirtyTree.ForEachDirtyGroup([&](const FRealtimeMeshBufferSetKey& BufferSetKey)
		{
			if (BufferSetKey.LOD() == Key)
			{
				MarkTouched(BufferSetKey);
			}
		});
		for (TConstSetBitIterator<TInlineAllocator<16>> It(Touched); It; ++It)
		{
			BufferSets[FSetElementId::FromInteger(It.GetIndex())]->FinalizeUpdate(UpdateContext);
		}

		if (UpdateContext.GetState().BoundsDirtyTree.IsDirty(Key) && !Bounds.HasUserSetBounds())
		{
			const TOptional<FBoxSphereBounds3f> NewBounds = AccumulateBounds(BufferSets,
				[&UpdateContext](const FRealtimeMeshBufferSetRef& BufferSet) { return BufferSet->GetLocalBounds(UpdateContext); });

			if (NewBounds)
			{
				Bounds.SetComputedBounds(*NewBounds);
			}
			else
			{
				Bounds.ClearCachedValue();
			}

			UpdateContext.GetState().bNeedsBoundsUpdate = true;
		}
	}

	void FRealtimeMeshLOD::MarkBoundsDirtyIfNotOverridden(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		Bounds.ClearCachedValue();
		if (!Bounds.HasUserSetBounds())
		{
			UpdateContext.GetState().BoundsDirtyTree.Flag(Key);
		}
	}


}
