// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Data/RealtimeMeshBufferSet.h"
#include "RealtimeMeshLockChecks.h"
#include "Data/RealtimeMeshShared.h"
#include "Data/RealtimeMeshSection.h"
#include "Data/RealtimeMeshUpdateBuilder.h"
#include "RenderProxy/RealtimeMeshGPUBuffer.h"
#include "RenderProxy/RealtimeMeshProxyCommandBatch.h"
#include "RenderProxy/RealtimeMeshBufferSetProxy.h"
#include "RenderProxy/RealtimeMeshLODProxy.h"
#include "Logging/MessageLog.h"

namespace RealtimeMesh
{
	// Kill switch for the in-place GPU fast-update path; turn off to isolate rendering issues.
	static int32 GRealtimeMeshEnableInPlaceUpdate = 1;
	static FAutoConsoleVariableRef CVarRealtimeMeshEnableInPlaceUpdate(
		TEXT("RealtimeMesh.InPlaceUpdate.Enabled"),
		GRealtimeMeshEnableInPlaceUpdate,
		TEXT("Enable the in-place GPU stream fast-update path for CPU-writable buffer sets (1, default) or force the full reallocating update (0)."),
		ECVF_Default);

	FRealtimeMeshBufferSet::FRealtimeMeshBufferSet(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshBufferSetKey& InKey)
		: Context(InContext)
		, Key(InKey)
	{
	}

	FRealtimeMeshStreamRange FRealtimeMeshBufferSet::GetInUseRange(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		const TOptional<FRealtimeMeshStreamRange> NewRange = AccumulateStreamRangeHull(Sections,
			[&LockContext](const FRealtimeMeshSectionRef& Section) { return Section->GetStreamRange(LockContext); });

		return NewRange.IsSet() ? *NewRange : FRealtimeMeshStreamRange::Empty();
	}

	TOptional<FBoxSphereBounds3f> FRealtimeMeshBufferSet::GetLocalBounds(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return Bounds.Get();
	}

	bool FRealtimeMeshBufferSet::HasSections(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return Sections.Num() > 0;
	}

	int32 FRealtimeMeshBufferSet::NumSections(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return Sections.Num();
	}

	bool FRealtimeMeshBufferSet::HasStreams(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return Streams.Num() > 0;
	}

	TSet<FRealtimeMeshStreamKey> FRealtimeMeshBufferSet::GetStreamKeys(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return Streams.GetStreamKeys();
	}

	TSet<FRealtimeMeshSectionKey> FRealtimeMeshBufferSet::GetSectionKeys(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		TSet<FRealtimeMeshSectionKey> SectionKeys;
		for (const auto& Section : Sections)
		{
			SectionKeys.Add(Section->GetKey(LockContext));
		}
		return SectionKeys;
	}

	FRealtimeMeshSectionPtr FRealtimeMeshBufferSet::GetSection(const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshSectionKey& SectionKey) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		if (SectionKey.IsPartOf(Key))
		{
			if (const FRealtimeMeshSectionRef* Found = Sections.Find(SectionKey))
			{
				return *Found;
			}
		}
		return nullptr;
	}

	void FRealtimeMeshBufferSet::Initialize(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshBufferSetConfig& InConfig)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		// Streams stay: a managed buffer set keeps its CPU copy across a re-initialization, and InitializeProxy sends it again.
		Config = InConfig;
		// One by one, so the render proxy drops them too and their collision goes.
		for (const FRealtimeMeshSectionKey& SectionKey : GetSectionKeys(UpdateContext))
		{
			RemoveSection(UpdateContext, SectionKey);
		}
		Bounds.Reset();

		InitializeProxy(UpdateContext);

		UpdateContext.GetState().ConfigDirtyTree.Flag(Key);
		UpdateContext.GetState().BoundsDirtyTree.Flag(Key);
	}

	void FRealtimeMeshBufferSet::Reset(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		Streams.Empty();
		Initialize(UpdateContext, FRealtimeMeshBufferSetConfig());
	}

	void FRealtimeMeshBufferSet::SetOverrideBounds(FRealtimeMeshUpdateContext& UpdateContext, const FBoxSphereBounds3f& InBounds)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		Bounds.SetUserSetBounds(InBounds);
		UpdateContext.GetState().BoundsDirtyTree.Flag(Key);
	}

	void FRealtimeMeshBufferSet::ClearOverrideBounds(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		Bounds.ClearUserSetBounds();
		UpdateContext.GetState().BoundsDirtyTree.Flag(Key);
	}

	void FRealtimeMeshBufferSet::UpdateConfig(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshBufferSetConfig& InConfig)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		UpdateConfig(UpdateContext, [InConfig](FRealtimeMeshBufferSetConfig& ExistingConfig) { ExistingConfig = InConfig; });
	}

	void FRealtimeMeshBufferSet::UpdateConfig(FRealtimeMeshUpdateContext& UpdateContext, TFunction<void(FRealtimeMeshBufferSetConfig&)> EditFunc)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		EditFunc(Config);

		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			ProxyBuilder->AddBufferSetTask(Key, [Config = Config](FRHICommandListBase& RHICmdList, FRealtimeMeshBufferSetProxy& Proxy)
			{
				Proxy.UpdateConfig(Config);
			});
		}

		UpdateContext.GetState().ConfigDirtyTree.Flag(Key);
	}

	void FRealtimeMeshBufferSet::CreateOrUpdateStream(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStream&& Stream)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		const FRealtimeMeshStreamKey StreamKey = Stream.GetStreamKey();
		// The upload takes the rows: this function doesn't keep a CPU copy (a subclass may, in Streams).
		RecordStream(StreamKey, Stream.GetLayout());
		UploadStream(UpdateContext, StreamKey, MakeShared<const FRealtimeMeshStream>(MoveTemp(Stream)));
		UpdateContext.GetState().StreamDirtyTree.Flag(Key, StreamKey);
	}

	void FRealtimeMeshBufferSet::RecordStream(const FRealtimeMeshStreamKey& StreamKey, const FRealtimeMeshBufferLayout& Layout)
	{
		// Rows a subclass keeps in Streams stay; an entry without rows takes the uploaded stream's layout.
		const FRealtimeMeshStream* Existing = AsConst(Streams).Find(StreamKey);
		if (!Existing || (Existing->Num() == 0 && Existing->GetLayout() != Layout))
		{
			Streams.AddStream(StreamKey, Layout);
		}
	}

	void FRealtimeMeshBufferSet::UploadStream(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshStreamKey& StreamKey, const TSharedRef<const FRealtimeMeshStream>& Payload)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (!Context->WantsStreamOnGPU(StreamKey))
		{
			return;
		}
		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			if (Payload->Num() > 0)
			{
				const auto UpdateData = MakeShared<FRealtimeMeshBufferSetStreamUpdateData>(StreamKey, Payload, GetGPUBufferUsageFlags());
				UpdateData->CreateBufferAsyncIfPossible(UpdateContext);

				ProxyBuilder->AddBufferSetTask(Key, [UpdateData = UpdateData](FRHICommandListBase& RHICmdList, FRealtimeMeshBufferSetProxy& Proxy)
				{
					Proxy.CreateOrUpdateStream(RHICmdList, UpdateData);
				});
			}
			else
			{
				ProxyBuilder->AddBufferSetTask(Key, [StreamKey](FRHICommandListBase& RHICmdList, FRealtimeMeshBufferSetProxy& Proxy)
				{
					Proxy.RemoveStream(StreamKey);
				});
			}
		}
	}

	void FRealtimeMeshBufferSet::UploadStreamInPlace(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshStreamKey& StreamKey,
		const TSharedRef<const FRealtimeMeshStream>& Payload, const FInt32Range& ElementRange)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		// A stream the GPU doesn't have yet passes too: the render thread then publishes instead.
		const bool bEligible =
			GRealtimeMeshEnableInPlaceUpdate != 0 &&
			Config.IsCPUWritable() &&
			StreamKey.IsVertexStream() &&
			Payload->Num() > 0 &&
			Context->WantsStreamOnGPU(StreamKey);

		if (!bEligible)
		{
			UploadStream(UpdateContext, StreamKey, Payload);
			return;
		}

		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			// Empty range = whole stream.
			const int32 Num = Payload->Num();
			int32 Offset = 0;
			int32 Count = Num;
			if (!ElementRange.IsEmpty())
			{
				// Half-open [lower, upper), matching FRealtimeMeshStreamRange.
				Offset = FMath::Clamp(ElementRange.GetLowerBoundValue(), 0, Num);
				const int32 Span = ElementRange.GetUpperBoundValue() - ElementRange.GetLowerBoundValue();
				Count = FMath::Clamp(Span, 0, Num - Offset);
			}
			if (Count <= 0)
			{
				Offset = 0;
				Count = Num;
			}

			ProxyBuilder->AddInPlaceStreamUpdate(Key, MakeShared<FRealtimeMeshBufferSetStreamUpdateData>(StreamKey, Payload, GetGPUBufferUsageFlags()), Offset, Count);
		}
	}

	void FRealtimeMeshBufferSet::CommitStreamEdit(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshStreamKey& StreamKey, const FInt32Range& ElementRange)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (const TSharedPtr<const FRealtimeMeshStream> Payload = Streams.Share(StreamKey))
		{
			UploadStreamInPlace(UpdateContext, StreamKey, Payload.ToSharedRef(), ElementRange);
		}

		UpdateContext.GetState().StreamDirtyTree.Flag(Key, StreamKey);
		if (StreamKey == FRealtimeMeshStreams::Position)
		{
			UpdateContext.GetState().BoundsDirtyTree.Flag(Key);
		}
	}

	void FRealtimeMeshBufferSet::FastUpdateStream(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStream&& Stream, const FInt32Range& ElementRange)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		const FRealtimeMeshStreamKey StreamKey = Stream.GetStreamKey();
		RecordStream(StreamKey, Stream.GetLayout());
		UploadStreamInPlace(UpdateContext, StreamKey, MakeShared<const FRealtimeMeshStream>(MoveTemp(Stream)), ElementRange);

		UpdateContext.GetState().StreamDirtyTree.Flag(Key, StreamKey);
		if (StreamKey == FRealtimeMeshStreams::Position)
		{
			UpdateContext.GetState().BoundsDirtyTree.Flag(Key);
		}
	}

	void FRealtimeMeshBufferSet::RemoveStream(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshStreamKey& StreamKey)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (Streams.Remove(StreamKey))
		{
			if (Context->WantsStreamOnGPU(StreamKey))
			{
				if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
				{
					ProxyBuilder->AddBufferSetTask(Key, [StreamKey](FRHICommandListBase& RHICmdList, FRealtimeMeshBufferSetProxy& Proxy)
					{
						Proxy.RemoveStream(StreamKey);
					});
				}
			}
		}

		UpdateContext.GetState().StreamDirtyTree.Flag(Key, StreamKey);
	}

	void FRealtimeMeshBufferSet::SetAllStreams(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStreamSet&& InStreams)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		for (const FRealtimeMeshStreamKey& StreamKey : Streams.GetStreamKeys())
		{
			if (!InStreams.Contains(StreamKey))
			{
				RemoveStream(UpdateContext, StreamKey);
			}
		}

		// InStreams is the caller's and nothing shares it, so ForEach copies nothing; each stream is moved on.
		InStreams.ForEach([&](FRealtimeMeshStream& Stream)
		{
			CreateOrUpdateStream(UpdateContext, MoveTemp(Stream));			
		});
	}

	void FRealtimeMeshBufferSet::CreateOrUpdateSection(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshSectionKey& SectionKey,
		const FRealtimeMeshSectionConfig& InConfig, const FRealtimeMeshStreamRange& InStreamRange)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		check(SectionKey.IsPartOf(Key));

		const bool bExisted = Sections.Contains(SectionKey);

		if (!bExisted)
		{
			const auto Section = Context->CreateSection(SectionKey);
			Sections.Add(Section);

			if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
			{
				ProxyBuilder->AddLODTask(Key.LOD(), [SectionKey, BufferSetIndex = Key.Index()](FRHICommandListBase& RHICmdList, FRealtimeMeshLODProxy& LOD)
				{
					LOD.CreateSectionIfNotExists(SectionKey, BufferSetIndex);
				});
			}
		}

		const auto& Section = *Sections.Find(SectionKey);
		Section->Initialize(UpdateContext, InConfig, InStreamRange);
	}

	void FRealtimeMeshBufferSet::RemoveSection(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshSectionKey& SectionKey)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (Sections.Remove(SectionKey))
		{
			if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
			{
				ProxyBuilder->AddLODTask(Key.LOD(), [SectionKey](FRHICommandListBase& RHICmdList, FRealtimeMeshLODProxy& LOD)
				{
					LOD.RemoveSection(SectionKey);
				});
			}
			MarkBoundsDirtyIfNotOverridden(UpdateContext);
			// The section's collision, if it had any, goes too.
			UpdateContext.GetState().bNeedsCollisionUpdate = true;
		}
	}

	bool FRealtimeMeshBufferSet::Serialize(FArchive& Ar)
	{
		int32 NumSections = Sections.Num();
		Ar << NumSections;

		if (Ar.IsLoading())
		{
			Sections.Empty();
			for (int32 Index = 0; Index < NumSections; Index++)
			{
				FRealtimeMeshSectionKey SectionKey;
				if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) < FRealtimeMeshVersion::DataRestructure)
				{
					int32 SectionIndex;
					Ar << SectionIndex;
					SectionKey = FRealtimeMeshSectionKey::Create(Key, SectionIndex);
				}
				else
				{
					FName SectionName;
					Ar << SectionName;
					SectionKey = FRealtimeMeshSectionKey::Create(Key, SectionName);
				}

				auto Section = Context->CreateSection(SectionKey);
				Section->Serialize(Ar);
				Sections.Add(Section);
			}
		}
		else
		{
			for (const auto& Section : Sections)
			{
				FName SectionName = Section->GetKey_AssumesLocked().Name();
				Ar << SectionName;
				Section->Serialize(Ar);
			}
		}

		Ar << Config;
		Ar << Bounds;
		if (Ar.CustomVer(FRealtimeMeshVersion::GUID) < FRealtimeMeshVersion::DataRestructure)
		{
			FRealtimeMeshStreamRange OldRange;
			Ar << OldRange;
		}
		return true;
	}

	void FRealtimeMeshBufferSet::InitializeProxy(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			// Sent even with no sections: Initialize empties them first, and sections created later don't carry the config.
			ProxyBuilder->AddBufferSetTask(Key, [Config = Config](FRHICommandListBase& RHICmdList, FRealtimeMeshBufferSetProxy& Proxy)
			{
				Proxy.UpdateConfig(Config);
			});

			// Only sections; derived classes set up the streams.
			for (const auto& Section : Sections)
			{
				ProxyBuilder->AddLODTask(Key.LOD(), [SectionKey = Section->GetKey(UpdateContext), BufferSetIndex = Key.Index()](FRHICommandListBase& RHICmdList, FRealtimeMeshLODProxy& LOD)
				{
					LOD.CreateSectionIfNotExists(SectionKey, BufferSetIndex);
				});

				Section->InitializeProxy(UpdateContext);
			}
		}
	}

	void FRealtimeMeshBufferSet::FinalizeUpdate(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		// Streams are tracked per buffer set, so any stream edit dirties every section; otherwise
		// only visit sections whose own bounds or stream range are dirty.
		FRealtimeMeshUpdateState& State = UpdateContext.GetState();
		const bool bGroupStreamsDirty = State.StreamDirtyTree.HasDirtyStreams(Key);
		for (const auto& Section : Sections)
		{
			const FRealtimeMeshSectionKey SectionKey = Section->GetKey(UpdateContext);
			if (bGroupStreamsDirty || State.BoundsDirtyTree.IsDirty(SectionKey) || State.StreamRangeDirtyTree.IsDirty(SectionKey))
			{
				Section->FinalizeUpdate(UpdateContext);
			}
		}

		if (UpdateContext.GetState().BoundsDirtyTree.IsDirty(Key) && !Bounds.HasUserSetBounds())
		{
			const TOptional<FBoxSphereBounds3f> NewBounds = AccumulateBounds(Sections,
				[&UpdateContext](const FRealtimeMeshSectionRef& Section) { return Section->GetLocalBounds(UpdateContext); });
			if (NewBounds.IsSet())
			{
				Bounds.SetComputedBounds(*NewBounds);
			}
			else
			{
				Bounds.ClearCachedValue();
			}

			UpdateContext.GetState().BoundsDirtyTree.Flag(Key.LOD());
		}
	}

	void FRealtimeMeshBufferSet::MarkBoundsDirtyIfNotOverridden(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		Bounds.ClearCachedValue();
		if (!Bounds.HasUserSetBounds())
		{
			UpdateContext.GetState().BoundsDirtyTree.Flag(Key);
		}
	}




}
