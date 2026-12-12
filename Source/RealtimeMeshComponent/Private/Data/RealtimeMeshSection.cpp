// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Data/RealtimeMeshSection.h"
#include "RealtimeMeshLockChecks.h"
#include "Data/RealtimeMeshShared.h"
#include "Data/RealtimeMeshData.h"
#include "Data/RealtimeMeshUpdateBuilder.h"
#include "RenderProxy/RealtimeMeshProxyCommandBatch.h"
#include "RenderProxy/RealtimeMeshSectionProxy.h"


namespace RealtimeMesh
{
	FRealtimeMeshSection::FRealtimeMeshSection(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshSectionKey& InKey)
		: Context(InContext)
		, Key(InKey)
	{
	}

	FRealtimeMeshBufferSetPtr FRealtimeMeshSection::GetBufferSet(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		if (const auto Mesh = Context->GetOwner())
		{
			return Mesh->GetBufferSet(LockContext, Key.BufferSet());
		}
		return nullptr;
	}

	FRealtimeMeshSectionConfig FRealtimeMeshSection::GetConfig(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return Config;
	}

	FRealtimeMeshStreamRange FRealtimeMeshSection::GetStreamRange(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return StreamRange;
	}

	TOptional<FBoxSphereBounds3f> FRealtimeMeshSection::GetLocalBounds(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return Bounds.Get();
	}

	void FRealtimeMeshSection::Initialize(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshSectionConfig& InConfig, const FRealtimeMeshStreamRange& InRange)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		Config = InConfig;
		StreamRange = InRange;
		Bounds.Reset();

		InitializeProxy(UpdateContext);

		UpdateContext.GetState().ConfigDirtyTree.Flag(Key);
		UpdateContext.GetState().BoundsDirtyTree.Flag(Key);
		UpdateContext.GetState().StreamRangeDirtyTree.Flag(Key);
	}

	void FRealtimeMeshSection::Reset(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		Initialize(UpdateContext, FRealtimeMeshSectionConfig(), FRealtimeMeshStreamRange());
	}

	void FRealtimeMeshSection::SetOverrideBounds(FRealtimeMeshUpdateContext& UpdateContext, const FBoxSphereBounds3f& InBounds)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		Bounds.SetUserSetBounds(InBounds);
		UpdateContext.GetState().BoundsDirtyTree.Flag(Key);
	}

	void FRealtimeMeshSection::ClearOverrideBounds(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		Bounds.ClearUserSetBounds();
		UpdateContext.GetState().BoundsDirtyTree.Flag(Key);
	}

	void FRealtimeMeshSection::UpdateConfig(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshSectionConfig& InConfig)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		UpdateConfig(UpdateContext, [InConfig](FRealtimeMeshSectionConfig& ExistingConfig) { ExistingConfig = InConfig; });
	}

	void FRealtimeMeshSection::UpdateConfig(FRealtimeMeshUpdateContext& UpdateContext, TFunction<void(FRealtimeMeshSectionConfig&)> EditFunc)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		EditFunc(Config);

		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			ProxyBuilder->AddSectionTask(Key, [Config = Config](FRHICommandListBase& RHICmdList, FRealtimeMeshSectionProxy& Proxy)
			{
				Proxy.UpdateConfig(Config);
			});
		}

		UpdateContext.GetState().ConfigDirtyTree.Flag(Key);
	}

	bool FRealtimeMeshSection::UpdateStreamRange(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshStreamRange& InRange)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (StreamRange == InRange)
		{
			return false;
		}

		StreamRange = InRange;

		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			ProxyBuilder->AddSectionTask(Key, [StreamRange = StreamRange](FRHICommandListBase& RHICmdList, FRealtimeMeshSectionProxy& Proxy)
			{
				Proxy.UpdateStreamRange(StreamRange);
			});
		}

		UpdateContext.GetState().StreamRangeDirtyTree.Flag(Key);
		MarkBoundsDirtyIfNotOverridden(UpdateContext);
		return true;
	}

	void FRealtimeMeshSection::SetVisibility(FRealtimeMeshUpdateContext& UpdateContext, bool bIsVisible)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		UpdateConfig(UpdateContext, [bIsVisible](FRealtimeMeshSectionConfig& ExistingConfig) { ExistingConfig.bIsVisible = bIsVisible; });
	}

	void FRealtimeMeshSection::SetCastShadow(FRealtimeMeshUpdateContext& UpdateContext, bool bCastShadow)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		UpdateConfig(UpdateContext, [bCastShadow](FRealtimeMeshSectionConfig& ExistingConfig) { ExistingConfig.bCastsShadow = bCastShadow; });
	}

	bool FRealtimeMeshSection::Serialize(FArchive& Ar)
	{
		Ar << Config;
		Ar << StreamRange;
		Ar << Bounds;
		return true;
	}

	void FRealtimeMeshSection::InitializeProxy(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			ProxyBuilder->AddSectionTask(Key, [Config = Config, StreamRange = StreamRange](FRHICommandListBase& RHICmdList, FRealtimeMeshSectionProxy& Proxy)
			{
				Proxy.Reset();
				Proxy.UpdateConfig(Config);
				Proxy.UpdateStreamRange(StreamRange);
			});
		}
	}

	void FRealtimeMeshSection::FinalizeUpdate(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		
	}

	void FRealtimeMeshSection::MarkBoundsDirtyIfNotOverridden(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		Bounds.ClearCachedValue();
		if (!Bounds.HasUserSetBounds())
		{
			UpdateContext.GetState().BoundsDirtyTree.Flag(Key);
		}
	}

	void FRealtimeMeshSection::UpdateCalculatedBounds(FRealtimeMeshUpdateContext& UpdateContext, TOptional<FBoxSphereBounds3f>& CalculatedBounds)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (CalculatedBounds)
		{
			Bounds.SetComputedBounds(*CalculatedBounds);
		}
		else
		{
			Bounds.ClearCachedValue();
		}
	}


	bool FRealtimeMeshSection::ShouldRecreateProxyOnChange(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		if (const auto ParentGroup = GetBufferSet(LockContext))
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			return ParentGroup->ShouldRecreateProxyOnChange(LockContext);
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}

		return false;
	}
}
