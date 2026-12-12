// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCore.h"
#include "Data/RealtimeMeshShared.h"
#include "RenderProxy/RealtimeMeshProxy.h"


namespace RealtimeMesh
{
	struct FRealtimeMeshLockContext;
	struct FRealtimeMeshUpdateContext;
	
	/**
	 * Base class for all section types: key, config, stream range and bounds. Subclass for
	 * custom behavior.
	 */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshSection : public TSharedFromThis<FRealtimeMeshSection>
	{
	protected:
		const FRealtimeMeshContextRef Context;

		const FRealtimeMeshSectionKey Key;

	private:
		FRealtimeMeshSectionConfig Config;

		// The portion of the parent buffer set's buffers this section renders.
		FRealtimeMeshStreamRange StreamRange;

		// Local-space bounds.
		FRealtimeMeshBounds Bounds;

	public:
		FRealtimeMeshSection(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshSectionKey& InKey);
		virtual ~FRealtimeMeshSection() = default;

		/** The buffer set this section draws from. */
		FRealtimeMeshBufferSetPtr GetBufferSet(const FRealtimeMeshLockContext& LockContext) const;
		
		template <typename BufferSetType>
		TSharedPtr<BufferSetType> GetBufferSetAs(const FRealtimeMeshLockContext& LockContext) const
		{
			return StaticCastSharedPtr<BufferSetType>(GetBufferSet(LockContext));
		}

		const FRealtimeMeshSectionKey& GetKey(const FRealtimeMeshLockContext& LockContext) const { return Key; }

		FRealtimeMeshSectionConfig GetConfig(const FRealtimeMeshLockContext& LockContext) const;

		/** The range of the parent buffers this section renders. */
		FRealtimeMeshStreamRange GetStreamRange(const FRealtimeMeshLockContext& LockContext) const;

		/** Local-space bounds; unset if not yet computed. */
		TOptional<FBoxSphereBounds3f> GetLocalBounds(const FRealtimeMeshLockContext& LockContext) const;

		bool IsVisible(const FRealtimeMeshLockContext& LockContext) const { return GetConfig(LockContext).bIsVisible; }

		bool IsCastingShadow(const FRealtimeMeshLockContext& LockContext) const { return GetConfig(LockContext).bCastsShadow; }

		// Replaces the config and stream range and clears the bounds.
		void Initialize(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshSectionConfig& InConfig, const FRealtimeMeshStreamRange& InRange);

		virtual void Reset(FRealtimeMeshUpdateContext& UpdateContext);

		/** Local-space bounds that replace (and skip) the calculated bounds. */
		void SetOverrideBounds(FRealtimeMeshUpdateContext& UpdateContext, const FBoxSphereBounds3f& InBounds);

		bool HasOverrideBounds(const FRealtimeMeshLockContext& LockContext) const { return Bounds.HasUserSetBounds(); }

		void ClearOverrideBounds(FRealtimeMeshUpdateContext& UpdateContext);

		void UpdateConfig(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshSectionConfig& InConfig);

		/** Edits the config in place via EditFunc. */
		void UpdateConfig(FRealtimeMeshUpdateContext& UpdateContext, TFunction<void(FRealtimeMeshSectionConfig&)> EditFunc);

		/** Returns false (and does nothing) if the range already matched InRange. */
		virtual bool UpdateStreamRange(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshStreamRange& InRange);

		void SetVisibility(FRealtimeMeshUpdateContext& UpdateContext, bool bIsVisible);

		void SetCastShadow(FRealtimeMeshUpdateContext& UpdateContext, bool bCastShadow);

		virtual bool Serialize(FArchive& Ar);

		/** Queues the proxy commands that set up this section's full render state. */
		void InitializeProxy(FRealtimeMeshUpdateContext& UpdateContext);


		virtual void FinalizeUpdate(FRealtimeMeshUpdateContext& UpdateContext);

		UE_DEPRECATED(5.8, "Unused: nothing reads it.")
		bool ShouldRecreateProxyOnChange(const FRealtimeMeshLockContext& LockContext) const;
	protected:
		const FRealtimeMeshSectionKey& GetKey_AssumesLocked() const { return Key; }
		friend struct TRealtimeMeshRefKeyFuncs<FRealtimeMeshSection, FRealtimeMeshSectionKey>;
		friend class FRealtimeMeshBufferSet;
		
		void MarkBoundsDirtyIfNotOverridden(FRealtimeMeshUpdateContext& UpdateContext);
		void UpdateCalculatedBounds(FRealtimeMeshUpdateContext& UpdateContext, TOptional<FBoxSphereBounds3f>& CalculatedBounds);

	public:
		UE_DEPRECATED(5.8, "Use GetBufferSet.")
		FRealtimeMeshBufferSetPtr GetSectionGroup(const FRealtimeMeshLockContext& LockContext) const { return GetBufferSet(LockContext); }

		template <typename SectionGroupType>
		UE_DEPRECATED(5.8, "Use GetBufferSetAs.")
		TSharedPtr<SectionGroupType> GetSectionGroupAs(const FRealtimeMeshLockContext& LockContext) const
		{
			return GetBufferSetAs<SectionGroupType>(LockContext);
		}
	};


	/** Lets a set of section refs be looked up by section key. */
	using FRealtimeMeshSectionRefKeyFuncs = TRealtimeMeshRefKeyFuncs<FRealtimeMeshSection, FRealtimeMeshSectionKey>;
}
