// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCore.h"
#include "Core/RealtimeMeshDataStream.h"
#include "RealtimeMeshSection.h"
#include "Data/RealtimeMeshShared.h"
#include "Core/RealtimeMeshKeys.h"
#include "Core/RealtimeMeshBufferSetConfig.h"

namespace RealtimeMesh
{
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshBufferSet : public TSharedFromThis<FRealtimeMeshBufferSet>
	{
	protected:
		const FRealtimeMeshContextRef Context;
		const FRealtimeMeshBufferSetKey Key;

		// The streams this buffer set has. Buffer sets that keep a CPU copy (managed meshes) keep their rows here; the
		// others keep each stream's key and layout, with no rows.
		FRealtimeMeshStreamSet Streams;
		TSet<FRealtimeMeshSectionRef, FRealtimeMeshSectionRefKeyFuncs> Sections;
		FRealtimeMeshBufferSetConfig Config;
		FRealtimeMeshBounds Bounds;

	public:
		FRealtimeMeshBufferSet(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshBufferSetKey& InKey);
		virtual ~FRealtimeMeshBufferSet() = default;

		const FRealtimeMeshBufferSetKey& GetKey(const FRealtimeMeshLockContext& LockContext) const { return Key; }
		FRealtimeMeshBufferSetConfig GetConfig(const FRealtimeMeshLockContext& LockContext) const { return Config; }
		FRealtimeMeshStreamRange GetInUseRange(const FRealtimeMeshLockContext& LockContext) const;
		TOptional<FBoxSphereBounds3f> GetLocalBounds(const FRealtimeMeshLockContext& LockContext) const;
		bool HasSections(const FRealtimeMeshLockContext& LockContext) const;
		int32 NumSections(const FRealtimeMeshLockContext& LockContext) const;
		bool HasStreams(const FRealtimeMeshLockContext& LockContext) const;

		TSet<FRealtimeMeshStreamKey> GetStreamKeys(const FRealtimeMeshLockContext& LockContext) const;
		TSet<FRealtimeMeshSectionKey> GetSectionKeys(const FRealtimeMeshLockContext& LockContext) const;

		template <typename SectionType>
		TSharedPtr<SectionType> GetSectionAs(const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshSectionKey& SectionKey) const
		{
			return StaticCastSharedPtr<SectionType>(GetSection(LockContext, SectionKey));
		}

		FRealtimeMeshSectionPtr GetSection(const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshSectionKey& SectionKey) const;

		template<typename SectionType, typename FuncType>
		void ProcessSectionsAs(const FRealtimeMeshLockContext& LockContext, FuncType ProcessFunc) const
		{
			// LockContext means the guard is already held; this only asserts it in debug builds.
			FRealtimeMeshScopeGuardReadCheck LockCheck(Context->GetGuard());
			for (const auto& Section : Sections)
			{
				::Invoke(ProcessFunc, static_cast<const SectionType&>(*Section));
			}
		}

		template<typename FuncType>
		void ProcessSections(const FRealtimeMeshLockContext& LockContext, FuncType ProcessFunc) const
		{
			FRealtimeMeshScopeGuardReadCheck LockCheck(Context->GetGuard());
			for (const auto& Section : Sections)
			{
				::Invoke(ProcessFunc, *Section);
			}
		}

		

		// Replaces the config and removes every section; streams stay.
		void Initialize(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshBufferSetConfig& InConfig);
		virtual void Reset(FRealtimeMeshUpdateContext& UpdateContext);

		void SetOverrideBounds(FRealtimeMeshUpdateContext& UpdateContext, const FBoxSphereBounds3f& InBounds);
		void ClearOverrideBounds(FRealtimeMeshUpdateContext& UpdateContext);


		void UpdateConfig(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshBufferSetConfig& InConfig);

		/** Edits the config in place via EditFunc. */
		void UpdateConfig(FRealtimeMeshUpdateContext& UpdateContext, TFunction<void(FRealtimeMeshBufferSetConfig&)> EditFunc);

		virtual void CreateOrUpdateStream(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStream&& Stream);
		virtual void RemoveStream(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshStreamKey& StreamKey);

		/**
		 * Queues an in-place GPU update of a vertex stream on a CPU-writable buffer set (Dynamic, or bCPUWritable) over
		 * ElementRange, a half-open range of rows (empty = whole stream), skipping the clone/publish/VF reinit. Ineligible cases (index stream,
		 * buffer set not CPU-writable) take the CreateOrUpdateStream path, and the render thread falls back to a
		 * reallocating publish when the stream can't be written in place (new, resized or shared with an older version).
		 */
		void FastUpdateStream(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStream&& Stream, const FInt32Range& ElementRange);

		virtual void SetAllStreams(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStreamSet&& InStreams);

		void CreateOrUpdateSection(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshSectionConfig& InConfig,
										   const FRealtimeMeshStreamRange& InStreamRange);
		void RemoveSection(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshSectionKey& SectionKey);

		virtual bool Serialize(FArchive& Ar);

		virtual void InitializeProxy(FRealtimeMeshUpdateContext& UpdateContext);

		void FinalizeUpdate(FRealtimeMeshUpdateContext& UpdateContext);

		UE_DEPRECATED(5.8, "Unused: nothing reads it.")
		bool ShouldRecreateProxyOnChange(const FRealtimeMeshLockContext& LockContext) const { return Config.DrawType == ERealtimeMeshSectionDrawType::Static && !Config.bComputeWritable; }

		// CPU-writable buffer sets (Dynamic, or bCPUWritable) use Static | KeepCPUAccessible: that makes the buffer a
		// copy target, so a ranged WriteOnly lock goes through staging + GPU copy and preserves untouched bytes in the
		// same FRHIBuffer/SRV. Not BUF_Dynamic: a WriteOnly lock orphans a dynamic buffer and loses the bytes outside
		// the locked range, corrupting partial updates.
		EBufferUsageFlags GetGPUBufferUsageFlags() const
		{
			EBufferUsageFlags Flags = Config.IsCPUWritable()
				? (EBufferUsageFlags::Static | EBufferUsageFlags::KeepCPUAccessible)
				: EBufferUsageFlags::Static;

			// UAV so a compute pass can write the geometry directly.
			if (Config.bComputeWritable)
			{
				Flags |= EBufferUsageFlags::UnorderedAccess;
			}
			return Flags;
		}
	protected:
		const FRealtimeMeshBufferSetKey& GetKey_AssumesLocked() const { return Key; }
		friend struct TRealtimeMeshRefKeyFuncs<FRealtimeMeshBufferSet, FRealtimeMeshBufferSetKey>;
		friend class FRealtimeMeshLOD;
		
		void MarkBoundsDirtyIfNotOverridden(FRealtimeMeshUpdateContext& UpdateContext);

		/** Records that the buffer set has the stream StreamKey, keeping any rows Streams already holds for it. */
		void RecordStream(const FRealtimeMeshStreamKey& StreamKey, const FRealtimeMeshBufferLayout& Layout);

		/** Sends Payload's rows to the render thread as the stream StreamKey; a payload with no rows removes the stream there. */
		void UploadStream(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshStreamKey& StreamKey, const TSharedRef<const FRealtimeMeshStream>& Payload);

		/** UploadStream that writes only ElementRange (empty = all rows) into the stream's GPU buffer when it can. */
		void UploadStreamInPlace(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshStreamKey& StreamKey, const TSharedRef<const FRealtimeMeshStream>& Payload, const FInt32Range& ElementRange);

		/** For buffer sets that keep their rows in Streams: the stream changed there, over ElementRange (empty = all rows). */
		void CommitStreamEdit(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshStreamKey& StreamKey, const FInt32Range& ElementRange);

	};

	using FRealtimeMeshBufferSetRefKeyFuncs = TRealtimeMeshRefKeyFuncs<FRealtimeMeshBufferSet, FRealtimeMeshBufferSetKey>;
}
