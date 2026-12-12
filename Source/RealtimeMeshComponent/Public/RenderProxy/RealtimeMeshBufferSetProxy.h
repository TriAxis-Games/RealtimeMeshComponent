// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshGPUBuffer.h"
#include "RealtimeMeshProxyShared.h"
#include "RealtimeMeshVertexFactory.h"
#include "RealtimeMeshSectionProxy.h"
#include "Core/RealtimeMeshBufferSetConfig.h"

namespace RealtimeMesh
{
	/**
	 * The segments a ray-tracing geometry is built from. They tile the index buffer from its start (the geometry's
	 * index buffer offset is 0) up to the end of the last rendered section, in index order: one enabled segment per
	 * rendered section and a disabled segment for every gap (indices of hidden or shadow-only sections, unused
	 * indices). That keeps the D3D12 RHI's checks, which expect the segments' primitive counts to add up to the
	 * geometry's total and every segment to lie within it, and a raw view offset that is a multiple of 16; Vulkan
	 * builds a disabled segment with no primitives, as D3D12 does. Part of RMC's ray tracing, not an extension point.
	 */
	struct FRealtimeMeshRayTracingSectionLayout
	{
		enum class EResult : uint8
		{
			// Nothing to trace.
			Empty,
			// Two sections overlap, or a section starts between whole triangles: segments can't express that.
			NotContiguous,
			Ok,
		};

		// First index of the first rendered section and last index of the last one.
		int32 MinIndex = 0;
		int32 MaxIndex = 0;
		// (FirstPrimitive, NumPrimitives) per segment, in index order, counted from the start of the index buffer.
		TArray<TPair<int32, int32>> Segments;
		// Per segment: false for a gap.
		TArray<bool> SegmentEnabled;
		// Per given section range: the segment it is, or INDEX_NONE for a range without a whole triangle.
		TArray<int32> SectionSegments;

		/** The geometry's primitive count: the end of the last segment. */
		int32 GetTotalPrimitiveCount() const { return Segments.Num() ? Segments.Last().Key + Segments.Last().Value : 0; }

		/**
		 * Whether a geometry built from this layout keeps both RHIs' rules on 5.5-5.8: the segments start at primitive 0
		 * and follow each other without gaps or overlaps (so their counts add up to the total and none passes it), each
		 * has an enabled flag, every rendered section has its own enabled segment, and every enabled segment has a
		 * section, so the gather hands the renderer one material per segment. OutError says which rule fails.
		 */
		REALTIMEMESHCOMPONENT_API bool Validate(FString* OutError = nullptr) const;

		/**
		 * For each segment, the section (an index into the ranges given to Compute) whose mesh batch it is drawn with:
		 * its own, or for a gap the nearest section before it (after it for a leading gap). The renderer wants one
		 * material per segment; a gap's is never hit. Empty without sections.
		 */
		REALTIMEMESHCOMPONENT_API TArray<int32> GetSegmentMaterialSections() const;

#if RHI_RAYTRACING
		/** Sets the initializer's index buffer offset (0), total primitive count and segments; the buffers are the caller's. */
		REALTIMEMESHCOMPONENT_API void FillGeometryInitializer(FRayTracingGeometryInitializer& OutInitializer) const;

		/**
		 * The rules the RHIs check on a triangle geometry's initializer on 5.5-5.8 (D3D12RayTracing.cpp: the segments'
		 * counts add up to the total, every segment lies within it, a raw view offset is a multiple of 16 bytes;
		 * Vulkan needs the index offsets aligned to the index size), plus what the renderer checks of the instance: one
		 * material per segment. Segments must also be in order and not overlap. OutError says which rule fails.
		 */
		static REALTIMEMESHCOMPONENT_API bool ValidateGeometryInitializer(const FRayTracingGeometryInitializer& Initializer, int32 IndexStride, int32 NumMaterials, FString* OutError = nullptr);
#endif

		// SectionRanges are the rendered sections' index ranges in emission order; ranges without a whole triangle
		// are ignored.
		static REALTIMEMESHCOMPONENT_API EResult Compute(TConstArrayView<FRealtimeMeshStreamRange> SectionRanges, FRealtimeMeshRayTracingSectionLayout& OutLayout);
	};

#if RHI_RAYTRACING
	// Ray-tracing BLAS invalidation. Only two things may rebuild it:
	//   1. Structural change: this signature differs from LastRayTracingSignature, so do a full rebuild
	//      (BuildRayTracingGeometryFromPlan). Config/material-only edits leave the signature identical
	//      and the existing geometry is reused.
	//   2. In-place Position contents write: the signature can't see it (same buffer, only the bytes
	//      changed), so the fast path calls RefreshRayTracingGeometryInPlace explicitly. Other streams
	//      don't affect the BLAS, and index buffers never update in place, so index changes hit case 1.
	// Cheap to cache and copy across COW clones (raw pointers, no ref-counting).
	struct FRealtimeMeshRayTracingBuildSignature
	{
		// Identity keys, not ownership. No ABA risk: the cached geometry's initializer holds refs to
		// these buffers, so their addresses can't be reused while the signature is live.
		const FRHIBuffer* PositionBuffer = nullptr;
		const FRHIBuffer* IndexBuffer = nullptr;
		int32 PositionNumVertices = 0;
		int32 MinIndex = 0;
		int32 MaxIndex = 0;
		// Catches a stream reinstalled at the same address (RegisterGPUStream), which pointer identity misses.
		uint32 StreamGeneration = 0;
		bool bRayTracingEnabled = false;
		// (FirstPrimitive, NumPrimitives) per segment, in index order (FRealtimeMeshRayTracingSectionLayout).
		TArray<TPair<int32, int32>> Segments;
		TArray<bool> SegmentEnabled;
		// The segment of each rendered section of the buffer set, in the order the LOD's ray tracing entries list them.
		TArray<int32> SectionSegments;

		bool operator==(const FRealtimeMeshRayTracingBuildSignature& Other) const
		{
			return PositionBuffer == Other.PositionBuffer
				&& IndexBuffer == Other.IndexBuffer
				&& PositionNumVertices == Other.PositionNumVertices
				&& MinIndex == Other.MinIndex
				&& MaxIndex == Other.MaxIndex
				&& StreamGeneration == Other.StreamGeneration
				&& bRayTracingEnabled == Other.bRayTracingEnabled
				&& Segments == Other.Segments
				&& SegmentEnabled == Other.SegmentEnabled
				&& SectionSegments == Other.SectionSegments;
		}
		bool operator!=(const FRealtimeMeshRayTracingBuildSignature& Other) const { return !(*this == Other); }

		/** The segment layout this signature records. */
		FRealtimeMeshRayTracingSectionLayout GetLayout() const
		{
			FRealtimeMeshRayTracingSectionLayout Layout;
			Layout.MinIndex = MinIndex;
			Layout.MaxIndex = MaxIndex;
			Layout.Segments = Segments;
			Layout.SegmentEnabled = SegmentEnabled;
			Layout.SectionSegments = SectionSegments;
			return Layout;
		}

		// Only a signature of an actually built geometry may skip a rebuild.
		bool DescribesBuiltGeometry() const { return PositionBuffer != nullptr && IndexBuffer != nullptr && Segments.Num() > 0; }
	};

	// Per-call working set. Keep it local: it holds TSharedPtrs that would pin buffers. Cache Signature instead.
	// Part of RMC's ray tracing, not an extension point.
	struct FRealtimeMeshRayTracingBuildPlan
	{
		bool bShouldGenerate = false;
		TSharedPtr<FRealtimeMeshVertexBuffer> PositionStream;
		TSharedPtr<FRealtimeMeshIndexBuffer> IndexStream;
		FRealtimeMeshRayTracingBuildSignature Signature;
	};
#endif // RHI_RAYTRACING

	class REALTIMEMESHCOMPONENT_API FRealtimeMeshBufferSetProxy : public TSharedFromThis<FRealtimeMeshBufferSetProxy>
	{
	private:
		const FRealtimeMeshContextRef Context;
		const FRealtimeMeshBufferSetKey Key;
		FRealtimeMeshBufferSetConfig Config;
		TSharedPtr<FRealtimeMeshVertexFactory> VertexFactory;
		FRealtimeMeshStreamProxyMap Streams;
#if RHI_RAYTRACING
		// Shared with clones; a rebuild allocates a new one so older snapshots keep the prior geometry.
		TSharedPtr<FRayTracingGeometry> RayTracingGeometry;
#endif

		FRealtimeMeshDrawMask DrawMask;
		bool bVertexFactoryDirty;
		// PositionPrev was written since the last UpdateCachedState; the new factory gets a frame stamp.
		bool bPrevPositionWritten = false;
		// Reset since the last UpdateCachedState: the LOD's render lists have to be built again.
		bool bLayoutChanged = false;

		// Bumped on every stream install, reinstall or removal; feeds the ray-tracing build signature.
		uint32 StreamGeneration = 0;
#if RHI_RAYTRACING
		// Inputs the current RayTracingGeometry was built from. Must be copied by Clone (every batch
		// works on a clone, so otherwise the rebuild would never be skipped) and cleared in Reset.
		FRealtimeMeshRayTracingBuildSignature LastRayTracingSignature;
		uint32 NumInPlaceRayTracingRefreshes = 0;
#endif

		// Owning LOD, for the deprecated section forwarders below. Re-wired whenever this buffer set is copied
		// on write, but a buffer set shared unchanged into a newer LOD version still points at the older
		// one and can go stale. The forwarders ensure() and no-op then.
		TWeakPtr<FRealtimeMeshLODProxy> ParentLOD;

	public:
		FRealtimeMeshBufferSetProxy(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshBufferSetKey& InKey);
		virtual ~FRealtimeMeshBufferSetProxy();

		/**
		 * Shallow copy for COW: streams, vertex factory and ray-tracing geometry are shared (the draft
		 * allocates a new vertex factory before reinitializing). ParentLOD is left null for the LOD to re-wire.
		 */
		TSharedRef<FRealtimeMeshBufferSetProxy> Clone() const;

		const FRealtimeMeshBufferSetConfig& GetConfig() const { return Config; }
		ERealtimeMeshSectionDrawType GetDrawType() const { return Config.DrawType; }

		const FRealtimeMeshBufferSetKey& GetKey() const { return Key; }
		TSharedPtr<FRealtimeMeshVertexFactory> GetVertexFactory() const { return VertexFactory; }
		FRealtimeMeshDrawMask GetDrawMask() const { return DrawMask; }

		/** Reset since the last UpdateCachedState. */
		bool HasLayoutChanged() const { return bLayoutChanged; }

		UE_DEPRECATED(5.8, "Sections live on the LOD: use FRealtimeMeshLODProxy::GetSection.")
		FRealtimeMeshSectionProxyConstPtr GetSection(const FRealtimeMeshSectionKey& SectionKey) const;
		TSharedPtr<FRealtimeMeshGPUBuffer> GetStream(const FRealtimeMeshStreamKey& StreamKey) const;
		void GetStreamKeys(TArray<FRealtimeMeshStreamKey>& OutKeys) const { Streams.GetKeys(OutKeys); }

#if RHI_RAYTRACING
		const FRayTracingGeometry* GetRayTracingGeometry() const { return RayTracingGeometry.Get(); }

		/** The layout the ray tracing geometry was built with: its segments and the segment of each rendered section. */
		const FRealtimeMeshRayTracingBuildSignature& GetRayTracingBuildSignature() const { return LastRayTracingSignature; }

		// In-place Position writes that left the current geometry with a BLAS build pending (newly
		// requested, or one already queued that will see the new positions).
		uint32 GetNumInPlaceRayTracingRefreshes() const { return NumInPlaceRayTracingRefreshes; }
#endif

		FRayTracingGeometry* GetRayTracingGeometry();

		void SetParentLOD(const TSharedRef<FRealtimeMeshLODProxy>& InParentLOD) { ParentLOD = InParentLOD; }

		void UpdateConfig(const FRealtimeMeshBufferSetConfig& NewConfig);

		// Forward to the parent LOD, where sections live.
		UE_DEPRECATED(5.8, "Sections live on the LOD: use FRealtimeMeshLODProxy::CreateSectionIfNotExists (from a LOD task).")
		void CreateSectionIfNotExists(const FRealtimeMeshSectionKey& SectionKey);
		UE_DEPRECATED(5.8, "Sections live on the LOD: use FRealtimeMeshLODProxy::RemoveSection (from a LOD task).")
		void RemoveSection(const FRealtimeMeshSectionKey& SectionKey);

		void CreateOrUpdateStream(FRHICommandListBase& RHICmdList, const FRealtimeMeshBufferSetStreamUpdateDataRef& InStream);

		// Overwrite a row range of an existing stream without reallocating or reinitializing the vertex
		// factory. Requires a CPU-writable stream with matching layout and row count, whose GPU buffer
		// nothing but this buffer set holds. The caller must have confirmed this buffer set is uniquely owned
		// (FRealtimeMeshProxy::FindUniqueBufferSetForInPlace), so the write can't leak into another version.
		bool CanUpdateStreamInPlace(const FRealtimeMeshBufferSetStreamUpdateDataRef& UpdateData, int32 ElementOffset, int32 NumElements) const;
		bool UpdateStreamInPlace(FRHICommandListBase& RHICmdList, const FRealtimeMeshBufferSetStreamUpdateDataRef& UpdateData, int32 ElementOffset, int32 NumElements);

		// Adopt a GPU-built buffer (e.g. from a compute shader) as a stream; no CPU copy. Only the
		// well-known stream keys are consumed by the default vertex factory; custom keys are just stored.
		void RegisterGPUStream(FRHICommandListBase& RHICmdList, const TSharedRef<FRealtimeMeshGPUStream>& InStream);

		void RemoveStream(const FRealtimeMeshStreamKey& StreamKey);

		/**
		 * Fills the batch's buffer set state. bIsLocalToWorldDeterminantNegative: the transform mirrors, so the batch
		 * draws with a reversed-winding index buffer when the vertex factory has one and with reversed culling otherwise.
		 * Resources is unused: the drawn version keeps everything a batch refers to alive. Call it before the section's
		 * InitializeMeshBatch, which reads the index buffer it sets. The scene proxy then sets the pass flags, shadow
		 * casting and screen sizes from the section's draw mask and its LOD.
		 */
		bool InitializeMeshBatch(FMeshBatch& MeshBatch, FRealtimeMeshResourceReferenceList& Resources, bool bIsLocalToWorldDeterminantNegative) const;

		UE_DEPRECATED(5.8, "Depth-only index buffers are not used for rendering: bWantsDepthOnly is ignored. Use the overload without it.")
		bool InitializeMeshBatch(FMeshBatch& MeshBatch, FRealtimeMeshResourceReferenceList& Resources, bool bIsLocalToWorldDeterminantNegative, bool bWantsDepthOnly) const
		{
			return InitializeMeshBatch(MeshBatch, Resources, bIsLocalToWorldDeterminantNegative);
		}

		// Buffer-set-level state only; section state is driven by the LOD via SetDrawMaskFromActiveSections.
		void UpdateCachedState(FRHICommandListBase& RHICmdList);
		void Reset();

		// Called by the LOD's UpdateCachedState with this buffer set's active sections.
		void SetDrawMaskFromActiveSections(FRHICommandListBase& RHICmdList, const TArray<int32>& ActiveSectionIndices, const TArray<TCowPtr<FRealtimeMeshSectionProxy>>& AllSections);

	protected:
#if RHI_RAYTRACING
		// Both the rebuild-skip check and the build use this plan, so the signature can't drift from the build.
		FRealtimeMeshRayTracingBuildPlan ComputeRayTracingBuildPlan(const TArray<int32>& ActiveSectionIndices, const TArray<TCowPtr<FRealtimeMeshSectionProxy>>& AllSections) const;
		// Case 1 of the invalidation contract: builds new geometry, or clears it if the plan generates
		// nothing. Returns true if a geometry was built.
		bool BuildRayTracingGeometryFromPlan(FRHICommandListBase& RHICmdList, const FRealtimeMeshRayTracingBuildPlan& Plan);

		// Case 2 of the invalidation contract: rebuild the same geometry from the current position
		// contents. Leaves LastRayTracingSignature valid.
		void RefreshRayTracingGeometryInPlace(FRHICommandListBase& RHICmdList);
#endif
	};
}
