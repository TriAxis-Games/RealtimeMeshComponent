// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCore.h"
#include "RealtimeMeshProxyShared.h"
#include "Core/RealtimeMeshKeys.h"
#include "Core/RealtimeMeshSectionConfig.h"
#include "Core/RealtimeMeshStreamRange.h"

namespace RealtimeMesh
{
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshSectionProxy : public TSharedFromThis<FRealtimeMeshSectionProxy>
	{
	private:
		const FRealtimeMeshContextRef Context;
		const FRealtimeMeshSectionKey Key;
		FRealtimeMeshSectionConfig Config;
		FRealtimeMeshStreamRange StreamRange;
		FRealtimeMeshDrawMask DrawMask;

		// Buffer set (within the same LOD) this section draws from; can be rebound at any time.
		int32 BufferSetIndex;

		// Only for the deprecated IsRangeDirty.
		bool bRangeChanged;

		// Rebound or reset since the last UpdateCachedState: the LOD's render lists have to be built again.
		bool bLayoutChanged = false;

		// Optional GPU-driven indirect draw (FRHIDrawIndexedIndirectParameters at a byte offset); null
		// means a normal CPU-counted draw. StreamRange must cover the full buffer capacity so the
		// GPU-decided draw stays in bounds.
		FBufferRHIRef IndirectArgsBuffer;
		uint32 IndirectArgsOffset;

	public:
		FRealtimeMeshSectionProxy(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshSectionKey InKey);
		virtual ~FRealtimeMeshSectionProxy();

		/** Independent copy for a published snapshot (sections are plain values, so a shallow copy). */
		TSharedRef<FRealtimeMeshSectionProxy> Clone() const;

		const FRealtimeMeshSectionKey& GetKey() const { return Key; }
		const FRealtimeMeshSectionConfig& GetConfig() const { return Config; }
		const FRealtimeMeshStreamRange& GetStreamRange() const { return StreamRange; }
		int32 GetMaterialSlot() const { return Config.MaterialSlot; }
		FRealtimeMeshDrawMask GetDrawMask() const { return DrawMask; }

		UE_DEPRECATED(5.8, "Unused: nothing reads it. Compare GetStreamRange with the range you last used instead.")
		bool IsRangeDirty() const { return bRangeChanged; }

		int32 GetBufferSetIndex() const { return BufferSetIndex; }
		FRealtimeMeshBufferSetKey GetBufferSetKey() const
		{
			return FRealtimeMeshBufferSetKey::Create(Key.LOD(), BufferSetIndex);
		}
		void SetBufferSetIndex(int32 InBufferSetIndex) { bLayoutChanged |= BufferSetIndex != InBufferSetIndex; BufferSetIndex = InBufferSetIndex; }
		void SetBufferSet(const FRealtimeMeshBufferSetKey& InBufferSet) { SetBufferSetIndex(InBufferSet.Index()); }

		/** Rebound or reset since the last UpdateCachedState. */
		bool HasLayoutChanged() const { return bLayoutChanged; }

		void UpdateConfig(const FRealtimeMeshSectionConfig& NewConfig);
		void UpdateStreamRange(const FRealtimeMeshStreamRange& NewStreamRange);

		// InArgsBuffer needs BUF_DrawIndirect and an FRHIDrawIndexedIndirectParameters at InOffset.
		// Pass nullptr (or call ClearIndirectArgs) to return to a CPU-counted draw.
		void SetIndirectArgs(const FBufferRHIRef& InArgsBuffer, uint32 InOffset = 0) { IndirectArgsBuffer = InArgsBuffer; IndirectArgsOffset = InOffset; }
		void ClearIndirectArgs() { IndirectArgsBuffer = nullptr; IndirectArgsOffset = 0; }
		bool HasIndirectArgs() const { return IndirectArgsBuffer.IsValid(); }
		const FBufferRHIRef& GetIndirectArgsBuffer() const { return IndirectArgsBuffer; }

		// Usage of CreateIndirectArgsBuffer's buffers, as FRDGBufferDesc::CreateIndirectDesc gives it: DrawIndirect alone
		// has no Vulkan alignment category and asserts.
		static constexpr EBufferUsageFlags IndirectArgsBufferUsage = EBufferUsageFlags::Static | EBufferUsageFlags::DrawIndirect
			| EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource | EBufferUsageFlags::VertexBuffer;

		/**
		 * Creates a buffer for SetIndirectArgs holding InitialArgs (FRHIDrawIndexedIndirectParameters entries as
		 * uint32s; not empty). Compute shaders can also write it through a UAV. Render thread.
		 */
		static FBufferRHIRef CreateIndirectArgsBuffer(FRHICommandListBase& RHICmdList, TConstArrayView<uint32> InitialArgs,
			const TCHAR* DebugName = TEXT("RealtimeMeshIndirectArgs"));

		/** Fills the batch element's range. Call it after the buffer set's InitializeMeshBatch, which sets the index buffer. */
		bool InitializeMeshBatch(FMeshBatch& MeshBatch, FRHIUniformBuffer* PrimitiveUniformBuffer) const;


		void UpdateCachedState(FRealtimeMeshBufferSetProxy& ParentGroup);
		void UpdateCachedState(const FRealtimeMeshBufferSetProxy& ParentGroup);
		void Reset();
	};
}
