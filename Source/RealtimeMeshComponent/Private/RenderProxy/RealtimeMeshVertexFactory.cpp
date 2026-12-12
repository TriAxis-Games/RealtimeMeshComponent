// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RenderProxy/RealtimeMeshVertexFactory.h"
#include "Core/RealtimeMeshEngineCompat.h"
#include "RenderProxy/RealtimeMeshBufferCreation.h"
#include "RenderProxy/RealtimeMeshGPUScene.h"


#include "SceneView.h"
#include "MeshBatch.h"
#include "SpeedTreeWind.h"
#include "Rendering/ColorVertexBuffer.h"
#include "MeshMaterialShader.h"
#include "RealtimeMeshComponentModule.h"
#include "SceneInterface.h"
#include "ProfilingDebugging/LoadTimeTracker.h"
#include "RenderProxy/RealtimeMeshProxyShared.h"
#include "MaterialDomain.h"
#include "MeshDrawShaderBindings.h"

namespace RealtimeMesh
{

	IMPLEMENT_TYPE_LAYOUT(FRealtimeMeshVertexFactoryShaderParameters);

	class FRealtimeMeshSpeedTreeWindNullUniformBuffer : public TUniformBuffer<FSpeedTreeUniformParameters>
	{
		typedef TUniformBuffer<FSpeedTreeUniformParameters> Super;

	public:
		virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
	};

	void FRealtimeMeshSpeedTreeWindNullUniformBuffer::InitRHI(FRHICommandListBase& RHICmdList)
	{
		FSpeedTreeUniformParameters Parameters;
		FMemory::Memzero(Parameters);
		SetContentsNoUpdate(Parameters);

		Super::InitRHI(RHICmdList);
	}

	static TGlobalResource<FRealtimeMeshSpeedTreeWindNullUniformBuffer> GSpeedTreeWindNullUniformBuffer;

	// One-element, zero-stride buffer shared by the FRealtimeMeshNull*VertexBuffer types.
	template <typename VertexType>
	static void InitNullVertexBuffer(FRHICommandListBase& RHICmdList, FBufferRHIRef& VertexBufferRHI, FShaderResourceViewRHIRef& VertexBufferSRV,
		const TCHAR* DebugName, EPixelFormat PixelFormat, const VertexType& InitialValue)
	{
		FRealtimeMeshBufferCreateParams Params;
		Params.DebugName = DebugName;
		Params.Size = sizeof(VertexType);
		Params.Usage = BUF_Static | BUF_VertexBuffer | BUF_ShaderResource;
		Params.InitialState = ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask;
		VertexBufferRHI = CreateRealtimeMeshBuffer(RHICmdList, Params);

		VertexType* Vertices = static_cast<VertexType*>(RHICmdList.LockBuffer(VertexBufferRHI, 0, sizeof(VertexType), RLM_WriteOnly));
		Vertices[0] = InitialValue;
		RHICmdList.UnlockBuffer(VertexBufferRHI);

		VertexBufferSRV = RHICmdList.CreateShaderResourceView(FShaderResourceViewInitializer(VertexBufferRHI, PixelFormat));
	}

	void FRealtimeMeshNullColorVertexBuffer::InitRHI(FRHICommandListBase& RHICmdList)
	{
		InitNullVertexBuffer<FColor>(RHICmdList, VertexBufferRHI, VertexBufferSRV,
			TEXT("FRealtimeMeshNullColorVertexBuffer"), PF_R8G8B8A8, FColor(255, 255, 255, 255));

		FVertexBuffer::InitRHI(RHICmdList);
	}

	void FRealtimeMeshNullColorVertexBuffer::ReleaseRHI()
	{
		VertexBufferSRV.SafeRelease();
		FVertexBuffer::ReleaseRHI();
	}

	void FRealtimeMeshNullTangentVertexBuffer::InitRHI(FRHICommandListBase& RHICmdList)
	{
		InitNullVertexBuffer<TRealtimeMeshTangents<FPackedRGBA16N>>(RHICmdList, VertexBufferRHI, VertexBufferSRV,
			TEXT("FRealtimeMeshNullTangentVertexBuffer"), PF_R16G16B16A16_SINT,
			TRealtimeMeshTangents<FPackedRGBA16N>(FVector3f::ZAxisVector, FVector3f::YAxisVector, FVector3f::XAxisVector));

		FVertexBuffer::InitRHI(RHICmdList);
	}

	void FRealtimeMeshNullTangentVertexBuffer::ReleaseRHI()
	{
		VertexBufferSRV.SafeRelease();
		FVertexBuffer::ReleaseRHI();
	}

	void FRealtimeMeshNullTexCoordVertexBuffer::InitRHI(FRHICommandListBase& RHICmdList)
	{
		InitNullVertexBuffer<FVector2f>(RHICmdList, VertexBufferRHI, VertexBufferSRV,
			TEXT("FRealtimeMeshNullTexCoordVertexBuffer"), PF_G32R32F, FVector2f::ZeroVector);

		FVertexBuffer::InitRHI(RHICmdList);
	}

	void FRealtimeMeshNullTexCoordVertexBuffer::ReleaseRHI()
	{
		VertexBufferSRV.SafeRelease();
		FVertexBuffer::ReleaseRHI();
	}

	TGlobalResource<FRealtimeMeshNullColorVertexBuffer, FRenderResource::EInitPhase::Pre> GRealtimeMeshNullColorVertexBuffer;
	TGlobalResource<FRealtimeMeshNullTangentVertexBuffer, FRenderResource::EInitPhase::Pre> GRealtimeMeshNullTangentVertexBuffer;
	TGlobalResource<FRealtimeMeshNullTexCoordVertexBuffer, FRenderResource::EInitPhase::Pre> GRealtimeMeshNullTexCoordVertexBuffer;

	

	TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters> CreateRealtimeMeshVFUniformBuffer(
		const FRealtimeMeshLocalVertexFactory* RealtimeMeshVertexFactory, uint32 LODLightmapDataIndex)
	{
		FLocalVertexFactoryUniformShaderParameters UniformParameters;

		constexpr int32 BaseVertexIndex = 0;
		constexpr int32 PreSkinBaseVertexIndex = 0;

		UniformParameters.LODLightmapDataIndex = LODLightmapDataIndex;
		int32 ColorIndexMask = 0;

		if (RHISupportsManualVertexFetch(GMaxRHIShaderPlatform))
		{
			UniformParameters.VertexFetch_PositionBuffer = RealtimeMeshVertexFactory->GetPositionsSRV();
			UniformParameters.VertexFetch_PreSkinPositionBuffer = RealtimeMeshVertexFactory->GetPreSkinPositionSRV();

			UniformParameters.VertexFetch_PackedTangentsBuffer = RealtimeMeshVertexFactory->GetTangentsSRV();
			UniformParameters.VertexFetch_TexCoordBuffer = RealtimeMeshVertexFactory->GetTextureCoordinatesSRV();

			UniformParameters.VertexFetch_ColorComponentsBuffer = RealtimeMeshVertexFactory->GetColorComponentsSRV();
			ColorIndexMask = (int32)RealtimeMeshVertexFactory->GetColorIndexMask();
		}
		else
		{
			UniformParameters.VertexFetch_PositionBuffer = GNullColorVertexBuffer.VertexBufferSRV;
			UniformParameters.VertexFetch_PreSkinPositionBuffer = GNullColorVertexBuffer.VertexBufferSRV;
			UniformParameters.VertexFetch_PackedTangentsBuffer = GNullColorVertexBuffer.VertexBufferSRV;
			UniformParameters.VertexFetch_TexCoordBuffer = GNullColorVertexBuffer.VertexBufferSRV;
		}

		if (!UniformParameters.VertexFetch_ColorComponentsBuffer)
		{
			UniformParameters.VertexFetch_ColorComponentsBuffer = GNullColorVertexBuffer.VertexBufferSRV;
		}

		const int32 NumTexCoords = RealtimeMeshVertexFactory->GetNumTexcoords();
		const int32 LightMapCoordinateIndex = RealtimeMeshVertexFactory->GetLightMapCoordinateIndex();
		const int32 EffectiveBaseVertexIndex = RHISupportsAbsoluteVertexID(GMaxRHIShaderPlatform) ? 0 : BaseVertexIndex;
		const int32 EffectivePreSkinBaseVertexIndex = RHISupportsAbsoluteVertexID(GMaxRHIShaderPlatform) ? 0 : PreSkinBaseVertexIndex;

		UniformParameters.VertexFetch_Parameters = {ColorIndexMask, NumTexCoords, LightMapCoordinateIndex, EffectiveBaseVertexIndex};
		UniformParameters.PreSkinBaseVertexIndex = EffectivePreSkinBaseVertexIndex;
#if RMC_ENGINE_GPU_SKIN_PASSTHROUGH_IN_UNIFORM_BUFFER
		// 5.8 reads bIsGPUSkinPassThrough from this buffer instead of a loose parameter, so it is per factory rather
		// than per draw. Draws whose loose buffer isn't stamped for the frame still use the current position.
		UniformParameters.bIsGPUSkinPassThrough = RealtimeMeshVertexFactory->HasPrevPosition() ? 1 : 0;
		UniformParameters.InstanceDitherParameters = MakeNullLocalVertexFactoryInstanceDitherParameters();
#endif

		return TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters>::CreateUniformBufferImmediate(UniformParameters, UniformBuffer_MultiFrame);
	}


	FIndexBuffer& FRealtimeMeshLocalVertexFactory::GetIndexBuffer(bool& bDepthOnly, bool& bMatrixInverted, struct FRealtimeMeshResourceReferenceList& ActiveResources) const
	{
		// Called for every mesh batch: no references are taken (see IndexBufferForDraw), and ActiveResources is unused.
		bDepthOnly = false;
		if (bMatrixInverted && ReversedIndexBufferForDraw)
		{
			return *ReversedIndexBufferForDraw;
		}

		check(IndexBufferForDraw);
		bMatrixInverted = false;
		return *IndexBufferForDraw;
	}

	
	bool FRealtimeMeshLocalVertexFactory::IsValidStreamRange(const FRealtimeMeshStreamRange& StreamRange) const
	{
		return ValidRange.Contains(StreamRange);
	}

	void FRealtimeMeshLocalVertexFactory::Initialize(FRHICommandListBase& RHICmdList, const TMap<FRealtimeMeshStreamKey, TSharedPtr<FRealtimeMeshGPUBuffer>>& Buffers)
	{
		FDataType DataType;

		InUseVertexBuffers.Empty();
		bool bIsValid = true;

		FInt32Range ValidVertexRange(0, TNumericLimits<int32>::Max());
		FInt32Range ValidIndexRange(0, TNumericLimits<int32>::Max());

		BindVertexBuffer(bIsValid, ValidVertexRange, InUseVertexBuffers, DataType.PositionComponent, Buffers,
		                 FRealtimeMeshStreams::PositionStreamName, EVertexStreamUsage::Default);
		BindVertexBufferSRV(bIsValid, DataType.PositionComponentSRV, Buffers, FRealtimeMeshStreams::PositionStreamName);

		// With a PositionPrev stream, capture it and the current position SRV for the velocity pass.
		bHasPrevPosition = false;
		CurrentPositionSRV = nullptr;
		PrevPositionSRV = nullptr;
		{
			const TSharedPtr<FRealtimeMeshGPUBuffer> PrevPosBuffer = Buffers.FindRef(FRealtimeMeshStreams::PositionPrev);
			const TSharedPtr<FRealtimeMeshGPUBuffer> PosBuffer = Buffers.FindRef(FRealtimeMeshStreams::Position);
			// The velocity shader reads both buffers per vertex, so they must match in size and format.
			if (PrevPosBuffer && PrevPosBuffer->Num() > 0 && PosBuffer && PrevPosBuffer->Num() == PosBuffer->Num()
				&& PrevPosBuffer->GetBufferLayout() == PosBuffer->GetBufferLayout())
			{
				const FRealtimeMeshVertexBuffer* PrevVB = static_cast<const FRealtimeMeshVertexBuffer*>(PrevPosBuffer.Get());
				const FRealtimeMeshVertexBuffer* PosVB = static_cast<const FRealtimeMeshVertexBuffer*>(PosBuffer.Get());
				if (PrevVB && PrevVB->ShaderResourceViewRHI.IsValid() && PosVB)
				{
					PrevPositionSRV = PrevVB->ShaderResourceViewRHI;
					CurrentPositionSRV = PosVB->ShaderResourceViewRHI;
					bHasPrevPosition = true;
				}
			}
		}

		const TSharedPtr<FRealtimeMeshGPUBuffer> TangentBuffer = Buffers.FindRef(FRealtimeMeshStreams::Tangents);
		if (TangentBuffer && TangentBuffer->Num() > 0)
		{
			BindVertexBuffer(bIsValid, ValidVertexRange, InUseVertexBuffers, DataType.TangentBasisComponents[0], Buffers,
							 FRealtimeMeshStreams::TangentsStreamName, EVertexStreamUsage::ManualFetch, false, 0);
			BindVertexBuffer(bIsValid, ValidVertexRange, InUseVertexBuffers, DataType.TangentBasisComponents[1], Buffers,
							 FRealtimeMeshStreams::TangentsStreamName, EVertexStreamUsage::ManualFetch, false, 1);
			BindVertexBufferSRV(bIsValid, DataType.TangentsSRV, Buffers, FRealtimeMeshStreams::TangentsStreamName);
		}
		else
		{			
			DataType.TangentBasisComponents[0] = FVertexStreamComponent(&GRealtimeMeshNullTangentVertexBuffer, 0, 0, VET_Short4, EVertexStreamUsage::ManualFetch);
			DataType.TangentBasisComponents[1] = FVertexStreamComponent(&GRealtimeMeshNullTangentVertexBuffer, sizeof(FPackedRGBA16N), 0, VET_Short4, EVertexStreamUsage::ManualFetch);
			DataType.TangentsSRV = GRealtimeMeshNullTangentVertexBuffer.VertexBufferSRV;
		}

		const TSharedPtr<FRealtimeMeshGPUBuffer> ColorBuffer = Buffers.FindRef(FRealtimeMeshStreams::Color);
		if (ColorBuffer && ColorBuffer->Num() > 0)
		{
			BindVertexBuffer(bIsValid, ValidVertexRange, InUseVertexBuffers, DataType.ColorComponent, Buffers,
							 FRealtimeMeshStreams::ColorStreamName, EVertexStreamUsage::ManualFetch, true, 0, true);
			BindVertexBufferSRV(bIsValid, DataType.ColorComponentsSRV, Buffers, FRealtimeMeshStreams::ColorStreamName);
		}
		else
		{
			DataType.ColorComponent = FVertexStreamComponent(&GRealtimeMeshNullColorVertexBuffer, 0, 0, VET_Color, EVertexStreamUsage::ManualFetch);
			DataType.ColorComponentsSRV = GRealtimeMeshNullColorVertexBuffer.VertexBufferSRV;			
		}

		DataType.NumTexCoords = 0;
		DataType.TextureCoordinates.Empty();		
		const TSharedPtr<FRealtimeMeshGPUBuffer> TexCoordBuffer = Buffers.FindRef(FRealtimeMeshStreams::TexCoords);
		if (TexCoordBuffer && TexCoordBuffer->Num() > 0)
		{
			BindTexCoordsBuffer(bIsValid, ValidVertexRange, InUseVertexBuffers, DataType.TextureCoordinates, DataType.NumTexCoords, Buffers,
							 FRealtimeMeshStreams::TexCoordsStreamName, EVertexStreamUsage::ManualFetch);
			BindVertexBufferSRV(bIsValid, DataType.TextureCoordinatesSRV, Buffers, FRealtimeMeshStreams::TexCoordsStreamName);
		}
		else
		{
			DataType.NumTexCoords = 1;
			DataType.TextureCoordinates.Add(FVertexStreamComponent(&GRealtimeMeshNullTexCoordVertexBuffer, 0, 0, VET_Float2, EVertexStreamUsage::ManualFetch));
			DataType.TextureCoordinatesSRV = GRealtimeMeshNullTexCoordVertexBuffer.VertexBufferSRV;	
		}

		BindIndexBuffer(bIsValid, ValidIndexRange, IndexBuffer, Buffers, FRealtimeMeshStreams::TrianglesStreamName);
		bIsValid &= IndexBuffer != nullptr;
		IndexBufferForDraw = IndexBuffer.Pin().Get();
		ReversedIndexBufferForDraw = ReversedIndexBuffer.Pin().Get();

		ReleaseResource();

		if (bIsValid)
		{
			Data = DataType;
			ValidRange = FRealtimeMeshStreamRange(ValidVertexRange, ValidIndexRange);
			
			InitResource(RHICmdList);
		}
		else
		{
			Data = FDataType();
			ValidRange = FRealtimeMeshStreamRange(0, 0, 0, 0);
			InUseVertexBuffers.Empty();
		}
	}

	bool FRealtimeMeshLocalVertexFactory::GatherVertexBufferResources(FRealtimeMeshResourceReferenceList& ActiveResources) const
	{
		TArray<TSharedPtr<FRealtimeMeshVertexBuffer>> TempBuffers;
		for (const auto& Buffer : InUseVertexBuffers)
		{
			auto PinnedBuffer = Buffer.Pin();
			if (!PinnedBuffer)
			{
				return false;
			}
			TempBuffers.Add(PinnedBuffer);
		}
		for (const auto& Buffer : TempBuffers)
		{
			ActiveResources.AddResource(Buffer);
		}
		return true;		
	}


	void FRealtimeMeshVertexFactoryShaderParameters::Bind(const FShaderParameterMap& ParameterMap)
	{
		LODParameter.Bind(ParameterMap, TEXT("SpeedTreeLODInfo"));
		bAnySpeedTreeParamIsBound = LODParameter.IsBound() || ParameterMap.ContainsParameterAllocation(TEXT("SpeedTreeData"));
#if !RMC_ENGINE_GPU_SKIN_PASSTHROUGH_IN_UNIFORM_BUFFER
		GPUSkinPassThroughParameter.Bind(ParameterMap, TEXT("bIsGPUSkinPassThrough"));
#endif
	}

	void FRealtimeMeshVertexFactoryShaderParameters::GetElementShaderBindings(
		const FSceneInterface* Scene,
		const FSceneView* View,
		const FMeshMaterialShader* Shader,
		const EVertexInputStreamType InputStreamType,
		ERHIFeatureLevel::Type FeatureLevel,
		const FVertexFactory* VertexFactory,
		const FMeshBatchElement& BatchElement,
		FMeshDrawSingleShaderBindings& ShaderBindings,
		FVertexInputStreamArray& VertexStreams
	) const
	{
		// VertexFactoryUserData optionally overrides the vertex factory uniform buffer.
		const FRHIUniformBuffer* VertexFactoryUniformBuffer = static_cast<FRHIUniformBuffer*>(BatchElement.VertexFactoryUserData);

		const FRealtimeMeshLocalVertexFactory* LocalVertexFactory = static_cast<const FRealtimeMeshLocalVertexFactory*>(VertexFactory);

		if (LocalVertexFactory->SupportsManualVertexFetch(FeatureLevel) || UseGPUSceneForFeatureLevel(FeatureLevel))
		{
			if (!VertexFactoryUniformBuffer)
			{
				VertexFactoryUniformBuffer = LocalVertexFactory->GetUniformBuffer();
			}

			ShaderBindings.Add(Shader->GetUniformBufferParameter<FLocalVertexFactoryUniformShaderParameters>(), VertexFactoryUniformBuffer);
		}

		// Motion vectors: always bind the persistent loose uniform buffer. UpdatePrevPositionFrame stamps it
		// with this frame's FrameCounter so the shader's frame check passes, without allocating a per-draw
		// buffer or baking a stale frame into cached static draws. Unstamped buffers keep FrameNumber ~0u.
#if !RMC_ENGINE_GPU_SKIN_PASSTHROUGH_IN_UNIFORM_BUFFER
		// Set per factory, like the uniform buffer flag from 5.8: cached static draws are bound without a View.
		ShaderBindings.Add(GPUSkinPassThroughParameter, LocalVertexFactory->HasPrevPosition() ? 1u : 0u);
#endif
#if RMC_ENGINE_HAS_DEFORMATION_MOTION_VECTORS
		if (LocalVertexFactory->GetPrevPositionLooseUniformBuffer().IsValid())
		{
			ShaderBindings.Add(Shader->GetUniformBufferParameter<FGPUSkinPassThroughFactoryLooseParameters>(),
				LocalVertexFactory->GetPrevPositionLooseUniformBuffer());
		}
#endif

		// UserData carries an override color vertex buffer (engine convention).
		if (BatchElement.bUserDataIsColorVertexBuffer)
		{
			const FColorVertexBuffer* OverrideColorVertexBuffer = (FColorVertexBuffer*)BatchElement.UserData;
			check(OverrideColorVertexBuffer);

			if (!LocalVertexFactory->SupportsManualVertexFetch(FeatureLevel))
			{
				LocalVertexFactory->GetColorOverrideStream(OverrideColorVertexBuffer, VertexStreams);
			}
		}

		if (bAnySpeedTreeParamIsBound)
		{
			QUICK_SCOPE_CYCLE_COUNTER(STAT_FLocalVertexFactoryShaderParameters_SetMesh_SpeedTree);
			const FRHIUniformBuffer* SpeedTreeUniformBuffer = Scene ? Scene->GetSpeedTreeUniformBuffer(VertexFactory) : nullptr;
			if (SpeedTreeUniformBuffer == nullptr)
			{
				SpeedTreeUniformBuffer = GSpeedTreeWindNullUniformBuffer.GetUniformBufferRHI();
			}
			check(SpeedTreeUniformBuffer != nullptr);

			ShaderBindings.Add(Shader->GetUniformBufferParameter<FSpeedTreeUniformParameters>(), SpeedTreeUniformBuffer);

			if (LODParameter.IsBound())
			{
				const FVector3f LODData(BatchElement.MinScreenSize, BatchElement.MaxScreenSize, BatchElement.MaxScreenSize - BatchElement.MinScreenSize);
				ShaderBindings.Add(LODParameter, LODData);
			}
		}
	}

	bool FRealtimeMeshLocalVertexFactory::ShouldCompilePermutation(const FVertexFactoryShaderPermutationParameters& Parameters)
	{
		// UI materials only need this in the editor.
		if (Parameters.MaterialParameters.MaterialDomain == MD_UI)
		{
			return !!WITH_EDITOR;
		}

		return true;
	}

	void FRealtimeMeshLocalVertexFactory::ModifyCompilationEnvironment(const FVertexFactoryShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefineIfUnset(TEXT("VF_SUPPORTS_SPEEDTREE_WIND"), TEXT("1"));

		if (RHISupportsManualVertexFetch(Parameters.Platform))
		{
			OutEnvironment.SetDefineIfUnset(TEXT("MANUAL_VERTEX_FETCH"), TEXT("1"));
		}
		
		OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), VertexFactoryTypeUsesGPUScene(Parameters.VertexFactoryType, Parameters.Platform));
		OutEnvironment.SetDefine(TEXT("RAY_TRACING_DYNAMIC_MESH_IN_LOCAL_SPACE"), TEXT("1"));

		// Prev-position motion vectors; inert at runtime unless bIsGPUSkinPassThrough is set. Not on 5.5: there the
		// pass-through reads its buffers from the LocalVF loose parameters, which RMC doesn't bind, so a draw with
		// the flag set reads a null descriptor (a crash on Vulkan). 5.5 has no deformation motion vectors anyway.
#if RMC_ENGINE_HAS_DEFORMATION_MOTION_VECTORS
		OutEnvironment.SetDefine(TEXT("SUPPORT_GPUSKIN_PASSTHROUGH"), 1);
#endif
	}

	void FRealtimeMeshLocalVertexFactory::ValidateCompiledResult(const FVertexFactoryType* Type, EShaderPlatform Platform, const FShaderParameterMap& ParameterMap,
	                                                             TArray<FString>& OutErrors)
	{
		if (VertexFactoryTypeUsesGPUScene(Type, Platform)
			&& !IsMobilePlatform(Platform) // On mobile VS may use PrimitiveUB while GPUScene is enabled
			&& ParameterMap.ContainsParameterAllocation(FPrimitiveUniformShaderParameters::FTypeInfo::GetStructMetadata()->GetShaderVariableName()))
		{
			OutErrors.AddUnique(*FString::Printf(
				TEXT(
					"Shader attempted to bind the Primitive uniform buffer even though Vertex Factory %s computes a PrimitiveId per-instance.  This will break auto-instancing.  Shaders should use GetPrimitiveData(Parameters).Member instead of Primitive.Member."),
				Type->GetName()));
		}
	}

	void FRealtimeMeshLocalVertexFactory::GetPSOPrecacheVertexFetchElements(EVertexInputStreamType VertexInputStreamType, FVertexDeclarationElementList& Elements)
	{		
		Elements.Add(FVertexElement(0, 0, VET_Float3, 0, 12, false));

		switch (VertexInputStreamType)
		{
		case EVertexInputStreamType::Default:
			{
				Elements.Add(FVertexElement(1, 0, VET_UInt, 13, 0, true));
				break;
			}
		case EVertexInputStreamType::PositionOnly:
			{
				Elements.Add(FVertexElement(1, 0, VET_UInt, 1, 0, true));
				break;
			}
		case EVertexInputStreamType::PositionAndNormalOnly:
			{
				Elements.Add(FVertexElement(1, 4, VET_PackedNormal, 2, 0, false));
				Elements.Add(FVertexElement(2, 0, VET_UInt, 1, 0, true));
				break;
			}
		default:
			checkNoEntry();
		}
	}

	namespace
	{
		// Render thread only. Keyed by address, so queuing a factory again is a lookup; the weak pointer tells a live
		// factory from a new one at a reused address (adding replaces it).
		TMap<const FRealtimeMeshVertexFactory*, TWeakPtr<FRealtimeMeshVertexFactory>>& PendingPrevPositionStamps()
		{
			static TMap<const FRealtimeMeshVertexFactory*, TWeakPtr<FRealtimeMeshVertexFactory>> Pending;
			return Pending;
		}

		// Only a world's view extension drains the queue, so while nothing renders, dead factories are dropped once it
		// outgrows this.
		constexpr int32 MinPendingStampsBeforePrune = 1024;
		int32 GPendingStampsPruneThreshold = MinPendingStampsBeforePrune;
	}

	void QueuePrevPositionFrameStamp(const TSharedPtr<FRealtimeMeshVertexFactory>& VertexFactory)
	{
		check(IsInRenderingThread());
		if (VertexFactory.IsValid())
		{
			auto& Pending = PendingPrevPositionStamps();
			Pending.Add(VertexFactory.Get(), VertexFactory);
			if (Pending.Num() > GPendingStampsPruneThreshold)
			{
				for (auto It = Pending.CreateIterator(); It; ++It)
				{
					if (!It->Value.IsValid())
					{
						It.RemoveCurrent();
					}
				}
				GPendingStampsPruneThreshold = FMath::Max(MinPendingStampsBeforePrune, Pending.Num() * 2);
			}
		}
	}

	void ApplyQueuedPrevPositionFrameStamps(FRHICommandListBase& RHICmdList, uint32 FrameCounter)
	{
		check(IsInRenderingThread());
		const TMap<const FRealtimeMeshVertexFactory*, TWeakPtr<FRealtimeMeshVertexFactory>> Pending = MoveTemp(PendingPrevPositionStamps());
		PendingPrevPositionStamps().Reset();
		GPendingStampsPruneThreshold = MinPendingStampsBeforePrune;
		for (const auto& Entry : Pending)
		{
			if (const TSharedPtr<FRealtimeMeshVertexFactory> VertexFactory = Entry.Value.Pin(); VertexFactory.IsValid() && VertexFactory->IsInitialized())
			{
				// Buffer set proxies queue only the factories FRealtimeMeshContext::CreateVertexFactory makes, which are Local ones.
				static_cast<FRealtimeMeshLocalVertexFactory&>(*VertexFactory).UpdatePrevPositionFrame(RHICmdList, FrameCounter);
			}
		}
	}

	void FRealtimeMeshLocalVertexFactory::GetVertexElements(ERHIFeatureLevel::Type FeatureLevel, EVertexInputStreamType InputStreamType, bool bSupportsManualVertexFetch,
		FDataType& Data, FVertexDeclarationElementList& Elements)
	{
		FVertexStreamList VertexStreams;
		int32 ColorStreamIndex;
		GetVertexElements(FeatureLevel, InputStreamType, bSupportsManualVertexFetch, Data, Elements, VertexStreams, ColorStreamIndex);

		// ES3.1 would need a different attribute ID.
		check(FeatureLevel > ERHIFeatureLevel::ES3_1);
		Elements.Add(FVertexElement(VertexStreams.Num(), 0, VET_UInt, 13, 0, true));
	}

	void FRealtimeMeshLocalVertexFactory::InitRHI(FRHICommandListBase& RHICmdList)
	{
		SCOPED_LOADTIMER(FLocalVertexFactory_InitRHI);

		check(HasValidFeatureLevel());

		// Use the max platform/feature level in case the feature level switches at runtime.
		const bool bCanUseGPUScene = UseGPUSceneForFeatureLevel(GMaxRHIFeatureLevel);

		// Separate position buffer: also build the position-only declarations.
		if (Data.PositionComponent.VertexBuffer != Data.TangentBasisComponents[0].VertexBuffer)
		{
			auto AddDeclaration = [this](EVertexInputStreamType InputStreamType, bool bAddNormal)
			{
				FVertexDeclarationElementList StreamElements;
				StreamElements.Add(AccessStreamComponent(Data.PositionComponent, 0, InputStreamType));

				bAddNormal = bAddNormal && Data.TangentBasisComponents[1].VertexBuffer != NULL;
				if (bAddNormal)
				{
					StreamElements.Add(AccessStreamComponent(Data.TangentBasisComponents[1], 2, InputStreamType));
				}
				RMC_ADD_PRIMITIVE_ID_STREAM_ELEMENT(InputStreamType, StreamElements, 1);
				InitDeclaration(StreamElements, InputStreamType);
			};

			AddDeclaration(EVertexInputStreamType::PositionOnly, false);
			AddDeclaration(EVertexInputStreamType::PositionAndNormalOnly, true);
		}

		FVertexDeclarationElementList Elements;
		
		const bool bUseManualVertexFetch = SupportsManualVertexFetch(GetFeatureLevel());
			
		GetVertexElements(GetFeatureLevel(), EVertexInputStreamType::Default, bUseManualVertexFetch, Data, Elements, Streams, ColorStreamIndex);
		
		RMC_ADD_PRIMITIVE_ID_STREAM_ELEMENT(EVertexInputStreamType::Default, Elements, 13);
		check(Streams.Num() > 0);

		InitDeclaration(Elements);
		check(IsValidRef(GetDeclaration()));

		if (RHISupportsManualVertexFetch(GMaxRHIShaderPlatform) || bCanUseGPUScene)
		{
			SCOPED_LOADTIMER(FLocalVertexFactory_InitRHI_CreateLocalVFUniformBuffer);
			UniformBuffer = CreateRealtimeMeshVFUniformBuffer(this, Data.LODLightmapDataIndex);
		}

		// Always created so SUPPORT_GPUSKIN_PASSTHROUGH has a valid binding; FrameNumber ~0u disables
		// velocity until UpdatePrevPositionFrame stamps a frame.
#if RMC_ENGINE_HAS_DEFORMATION_MOTION_VECTORS
		{
			FGPUSkinPassThroughFactoryLooseParameters LooseParams;
			LooseParams.FrameNumber = ~0u;
			LooseParams.PositionBuffer = CurrentPositionSRV.IsValid() ? CurrentPositionSRV.GetReference() : GNullVertexBuffer.VertexBufferSRV.GetReference();
			LooseParams.PreviousPositionBuffer = PrevPositionSRV.IsValid() ? PrevPositionSRV.GetReference() : GNullVertexBuffer.VertexBufferSRV.GetReference();
			LooseParams.PreSkinnedTangentBuffer = GNullVertexBuffer.VertexBufferSRV.GetReference();
			PrevPositionLooseUniformBuffer = TUniformBufferRef<FGPUSkinPassThroughFactoryLooseParameters>::CreateUniformBufferImmediate(LooseParams, UniformBuffer_MultiFrame);
		}
#endif

		check(IsValidRef(GetDeclaration()));
	}

	void FRealtimeMeshLocalVertexFactory::UpdatePrevPositionFrame(FRHICommandListBase& RHICmdList, uint32 FrameCounter)
	{
#if RMC_ENGINE_HAS_DEFORMATION_MOTION_VECTORS
		if (!bHasPrevPosition || !PrevPositionLooseUniformBuffer.IsValid())
		{
			return;
		}
		FGPUSkinPassThroughFactoryLooseParameters LooseParams;
		LooseParams.FrameNumber = FrameCounter;
		LooseParams.PositionBuffer = CurrentPositionSRV.IsValid() ? CurrentPositionSRV.GetReference() : GNullVertexBuffer.VertexBufferSRV.GetReference();
		LooseParams.PreviousPositionBuffer = PrevPositionSRV.IsValid() ? PrevPositionSRV.GetReference() : GNullVertexBuffer.VertexBufferSRV.GetReference();
		LooseParams.PreSkinnedTangentBuffer = GNullVertexBuffer.VertexBufferSRV.GetReference();
		RHICmdList.UpdateUniformBuffer(PrevPositionLooseUniformBuffer.GetReference(), &LooseParams);
#endif
	}

	void FRealtimeMeshLocalVertexFactory::GetVertexElements(ERHIFeatureLevel::Type VFFeatureLevel, EVertexInputStreamType InputStreamType, bool bSupportsManualVertexFetch,
	                                                        FDataType& VFData, FVertexDeclarationElementList& Elements,
	                                                        FVertexStreamList& InOutStreams,
	                                                        int32& OutColorStreamIndex)
	{
		check(InputStreamType == EVertexInputStreamType::Default);

		if (VFData.PositionComponent.VertexBuffer != nullptr)
		{
			Elements.Add(AccessStreamComponent(VFData.PositionComponent, 0, InOutStreams));
		}

#if !WITH_EDITOR
	// In the editor, manual-vertex-fetch factories can still be used by ES3.1 preview rendering, so
	// always add the elements there or PSO creation fails (engine issue UE-165187).
	if (!bSupportsManualVertexFetch)
#endif // WITH_EDITOR
		{
			// Only the tangent and normal are used by the stream; the bitangent is derived in the shader.
			uint8 TangentBasisAttributes[2] = {1, 2};
			for (int32 AxisIndex = 0; AxisIndex < 2; AxisIndex++)
			{
				if (VFData.TangentBasisComponents[AxisIndex].VertexBuffer != nullptr)
				{
					Elements.Add(AccessStreamComponent(VFData.TangentBasisComponents[AxisIndex], TangentBasisAttributes[AxisIndex], InOutStreams));
				}
			}

			if (VFData.ColorComponentsSRV == nullptr)
			{
				VFData.ColorComponentsSRV = GNullColorVertexBuffer.VertexBufferSRV;
				VFData.ColorIndexMask = 0;
			}		

			if (VFData.ColorComponent.VertexBuffer)
			{
				Elements.Add(AccessStreamComponent(VFData.ColorComponent, 3, InOutStreams));
			}
			else
			{
				// Zero-stride null color, so no separate no-color permutation is needed.
				FVertexStreamComponent NullColorComponent(&GNullColorVertexBuffer, 0, 0, VET_Color, EVertexStreamUsage::ManualFetch);		
				Elements.Add(AccessStreamComponent(NullColorComponent, 3, InOutStreams));
			}
			OutColorStreamIndex = Elements.Last().StreamIndex;

			if (VFData.TextureCoordinates.Num())
			{
				const int32 BaseTexCoordAttribute = 4;
				for (int32 CoordinateIndex = 0; CoordinateIndex < VFData.TextureCoordinates.Num(); ++CoordinateIndex)
				{
					Elements.Add(AccessStreamComponent(VFData.TextureCoordinates[CoordinateIndex], BaseTexCoordAttribute + CoordinateIndex, InOutStreams));
				}

				for (int32 CoordinateIndex = VFData.TextureCoordinates.Num(); CoordinateIndex < MAX_STATIC_TEXCOORDS / 2; ++CoordinateIndex)
				{
					Elements.Add(AccessStreamComponent(VFData.TextureCoordinates[VFData.TextureCoordinates.Num() - 1], BaseTexCoordAttribute + CoordinateIndex, InOutStreams));
				}
			}

			// PreSkinPosition slot for GPU skin passthrough, or a dummy buffer.
			FVertexStreamComponent NullComponent(&GNullVertexBuffer, 0, 0, VET_Float4);
			Elements.Add(AccessStreamComponent(VFData.PreSkinPositionComponent.VertexBuffer ? VFData.PreSkinPositionComponent : NullComponent, 14, InOutStreams));

			if (VFData.LightMapCoordinateComponent.VertexBuffer)
			{
				Elements.Add(AccessStreamComponent(VFData.LightMapCoordinateComponent, 15, InOutStreams));
			}
			else if (VFData.TextureCoordinates.Num())
			{
				Elements.Add(AccessStreamComponent(VFData.TextureCoordinates[0], 15, InOutStreams));
			}
		}
	}

	void FRealtimeMeshLocalVertexFactory::ReleaseRHI()
	{
		UniformBuffer.SafeRelease();
#if RMC_ENGINE_HAS_DEFORMATION_MOTION_VECTORS
		PrevPositionLooseUniformBuffer.SafeRelease();
#endif
		CurrentPositionSRV.SafeRelease();
		PrevPositionSRV.SafeRelease();
		bHasPrevPosition = false;
		FVertexFactory::ReleaseRHI();
	}

	void FRealtimeMeshLocalVertexFactory::SetColorOverrideStream(FRHICommandList& RHICmdList, const FVertexBuffer* ColorVertexBuffer) const
	{
		checkf(ColorVertexBuffer->IsInitialized(), TEXT("Color Vertex buffer was not initialized! Name %s"), *ColorVertexBuffer->GetFriendlyName());
		checkf(IsInitialized() && EnumHasAnyFlags(EVertexStreamUsage::Overridden, Data.ColorComponent.VertexStreamUsage) && ColorStreamIndex > 0,
		       TEXT("Per-mesh colors with bad stream setup! Name %s"), *ColorVertexBuffer->GetFriendlyName());
		RHICmdList.SetStreamSource(ColorStreamIndex, ColorVertexBuffer->VertexBufferRHI, 0);
	}

	void FRealtimeMeshLocalVertexFactory::GetColorOverrideStream(const FVertexBuffer* ColorVertexBuffer, FVertexInputStreamArray& VertexStreams) const
	{
		checkf(ColorVertexBuffer->IsInitialized(), TEXT("Color Vertex buffer was not initialized! Name %s"), *ColorVertexBuffer->GetFriendlyName());
		checkf(IsInitialized() && EnumHasAnyFlags(EVertexStreamUsage::Overridden, Data.ColorComponent.VertexStreamUsage) && ColorStreamIndex > 0,
			   TEXT("Per-mesh colors with bad stream setup! Name %s"), *ColorVertexBuffer->GetFriendlyName());

		VertexStreams.Add(FVertexInputStream(ColorStreamIndex, 0, ColorVertexBuffer->VertexBufferRHI));
	}
}

using namespace RealtimeMesh;

IMPLEMENT_VERTEX_FACTORY_PARAMETER_TYPE(FRealtimeMeshLocalVertexFactory, SF_Vertex, FRealtimeMeshVertexFactoryShaderParameters);
#if RHI_RAYTRACING
IMPLEMENT_VERTEX_FACTORY_PARAMETER_TYPE(FRealtimeMeshLocalVertexFactory, SF_RayHitGroup, FRealtimeMeshVertexFactoryShaderParameters);

IMPLEMENT_VERTEX_FACTORY_PARAMETER_TYPE(FRealtimeMeshLocalVertexFactory, SF_Compute, FRealtimeMeshVertexFactoryShaderParameters);
#endif // RHI_RAYTRACING

IMPLEMENT_VERTEX_FACTORY_TYPE(FRealtimeMeshLocalVertexFactory, "/Engine/Private/LocalVertexFactory.ush",
                              EVertexFactoryFlags::UsedWithMaterials
                              | EVertexFactoryFlags::SupportsDynamicLighting
                              | EVertexFactoryFlags::SupportsPrecisePrevWorldPos
                              | EVertexFactoryFlags::SupportsPositionOnly
                              | EVertexFactoryFlags::SupportsCachingMeshDrawCommands
                              | VertexFactorySupportsGPUSceneFlag
							  | EVertexFactoryFlags::SupportsRayTracing
                              | EVertexFactoryFlags::SupportsRayTracingDynamicGeometry
                              | EVertexFactoryFlags::SupportsManualVertexFetch
							  | EVertexFactoryFlags::SupportsPSOPrecaching
							  | EVertexFactoryFlags::SupportsLumenMeshCards
);