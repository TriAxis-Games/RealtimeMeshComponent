// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RenderProxy/RealtimeMeshSectionProxy.h"
#include "RenderProxy/RealtimeMeshBufferSetProxy.h"
#include "RenderProxy/RealtimeMeshVertexFactory.h"
#include "RenderProxy/RealtimeMeshBufferCreation.h"
#include "Core/RealtimeMeshEngineCompat.h"
#include "Containers/ResourceArray.h"

namespace RealtimeMesh
{
	FRealtimeMeshSectionProxy::FRealtimeMeshSectionProxy(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshSectionKey InKey)
		: Context(InContext)
		, Key(InKey)
		, BufferSetIndex(INDEX_NONE)
		, bRangeChanged(false)
		, IndirectArgsOffset(0)
	{
	}

	FRealtimeMeshSectionProxy::~FRealtimeMeshSectionProxy()
	{
		check(IsInRenderingThread());
	}

	TSharedRef<FRealtimeMeshSectionProxy> FRealtimeMeshSectionProxy::Clone() const
	{
		// Same deleter as the factory: the last reference can drop on the game thread.
		return MakeShareable(new FRealtimeMeshSectionProxy(*this), FRealtimeMeshRenderThreadDeleter<FRealtimeMeshSectionProxy>());
	}

	FBufferRHIRef FRealtimeMeshSectionProxy::CreateIndirectArgsBuffer(FRHICommandListBase& RHICmdList, TConstArrayView<uint32> InitialArgs, const TCHAR* DebugName)
	{
		check(InitialArgs.Num() > 0);

		TResourceArray<uint32> Data;
		Data.Append(InitialArgs.GetData(), InitialArgs.Num());

		FRealtimeMeshBufferCreateParams Params;
		Params.DebugName = DebugName;
		Params.Size = Data.GetResourceDataSize();
		Params.Stride = sizeof(uint32);
		Params.Usage = IndirectArgsBufferUsage;
		Params.InitialState = ERHIAccess::IndirectArgs;
		Params.InitialData = &Data;
		return CreateRealtimeMeshBuffer(RHICmdList, Params);
	}

	void FRealtimeMeshSectionProxy::UpdateConfig(const FRealtimeMeshSectionConfig& NewConfig)
	{
		Config = NewConfig;
	}

	void FRealtimeMeshSectionProxy::UpdateStreamRange(const FRealtimeMeshStreamRange& NewStreamRange)
	{
		if (StreamRange != NewStreamRange)
		{
			StreamRange = NewStreamRange;
			bRangeChanged = true;
		}
	}

	bool FRealtimeMeshSectionProxy::InitializeMeshBatch(FMeshBatch& MeshBatch, FRHIUniformBuffer* PrimitiveUniformBuffer) const
	{
		FMeshBatchElement& BatchElement = MeshBatch.Elements[0];

		BatchElement.PrimitiveUniformBuffer = PrimitiveUniformBuffer;

		// Indirect draw: NumPrimitives==0 makes the engine read the index count from IndirectArgsBuffer.
		// StreamRange still bounds the draw to the allocated capacity.
		const bool bIndirect = IndirectArgsBuffer.IsValid();
		BatchElement.IndirectArgsBuffer = bIndirect ? IndirectArgsBuffer.GetReference() : nullptr;
		BatchElement.IndirectArgsOffset = bIndirect ? IndirectArgsOffset : 0;

		BatchElement.FirstIndex = StreamRange.GetMinIndex();
		BatchElement.NumPrimitives = bIndirect ? 0 : StreamRange.NumPrimitives(REALTIME_MESH_NUM_INDICES_PER_PRIMITIVE);

		BatchElement.MinVertexIndex = StreamRange.GetMinVertex();
		BatchElement.MaxVertexIndex = StreamRange.GetMaxVertex();
		BatchElement.MinScreenSize = 0;
		BatchElement.MaxScreenSize = 1;

		BatchElement.InstancedLODIndex = 0;
		BatchElement.InstancedLODRange = 0;
		BatchElement.bUserDataIsColorVertexBuffer = false;
#if RMC_ENGINE_MESH_BATCH_HAS_SPLINE_PROXY
		BatchElement.bIsSplineProxy = false;
#endif
		BatchElement.bIsInstanceRuns = false;
		BatchElement.bForceInstanceCulling = false;
		BatchElement.bPreserveInstanceOrder = false;
		BatchElement.bFetchInstanceCountFromScene = false;
		
#if UE_ENABLE_DEBUG_DRAWING
		BatchElement.VisualizeElementIndex = INDEX_NONE;
#endif

		check(BatchElement.NumPrimitives <= (static_cast<const FRealtimeMeshIndexBuffer*>(BatchElement.IndexBuffer)->Num() - BatchElement.FirstIndex) / 3);

		return true;
	}

	void FRealtimeMeshSectionProxy::UpdateCachedState(FRealtimeMeshBufferSetProxy& ParentGroup)
	{
		UpdateCachedState(AsConst(ParentGroup));
	}

	void FRealtimeMeshSectionProxy::UpdateCachedState(const FRealtimeMeshBufferSetProxy& ParentGroup)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshSectionProxy::UpdateCachedState);

		bRangeChanged = false;
		bLayoutChanged = false;

		bool bHasValidMeshData = StreamRange.NumPrimitives(REALTIME_MESH_NUM_INDICES_PER_PRIMITIVE) > 0 &&
			StreamRange.NumVertices() >= REALTIME_MESH_NUM_INDICES_PER_PRIMITIVE;

		if (bHasValidMeshData)
		{
			// The bound vertex factory must also be able to serve the range.
			bHasValidMeshData = ParentGroup.GetVertexFactory().IsValid() && ParentGroup.GetVertexFactory()->IsValidStreamRange(StreamRange);
		}

		DrawMask = FRealtimeMeshDrawMask();

		if (bHasValidMeshData)
		{
			if (Config.bIsVisible)
			{
				if (Config.bIsMainPassRenderable)
				{
					DrawMask.SetFlag(ERealtimeMeshDrawMask::DrawMainPass);
				}

				if (Config.bCastsShadow)
				{
					DrawMask.SetFlag(ERealtimeMeshDrawMask::DrawShadowPass);
				}
			}
		}
	}

	void FRealtimeMeshSectionProxy::Reset()
	{
		bLayoutChanged = true;
		Config = FRealtimeMeshSectionConfig();
		StreamRange = FRealtimeMeshStreamRange();
		DrawMask = FRealtimeMeshDrawMask();
	}
}
