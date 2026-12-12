// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RenderProxy/RealtimeMeshDebugVertexFactory.h"
#include "Engine/Engine.h"
#include "Misc/App.h"
#include "MeshMaterialShader.h"
#include "ShaderParameterUtils.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "MaterialDomain.h"
#include "MeshDrawShaderBindings.h"
#include "RenderProxy/RealtimeMeshProxyShared.h"
#include "GlobalRenderResources.h"
#include "RenderProxy/RealtimeMeshBufferCreation.h"
#include "RenderProxy/RealtimeMeshGPUScene.h"

namespace RealtimeMesh
{
	namespace
	{
		// Global so that scene proxies gathering on parallel tasks share it without racing to create it.
		TGlobalResource<FRealtimeMeshDebugLineIndexBuffer> GRealtimeMeshDebugLineIndexBuffer;
	}

	TSharedPtr<FRealtimeMeshDebugLineIndexBuffer> FRealtimeMeshDebugLineIndexBuffer::Get()
	{
		return MakeShareable(&GRealtimeMeshDebugLineIndexBuffer, [](FRealtimeMeshDebugLineIndexBuffer*) {});
	}

	void FRealtimeMeshDebugLineIndexBuffer::InitRHI(FRHICommandListBase& RHICmdList)
	{
		// The global instance is initialized with the RHI; nothing draws debug lines in a process that never renders.
		if (!FApp::CanEverRender())
		{
			return;
		}

		const uint32 NumIndices = MaxDebugVertices * 2;

		FRealtimeMeshBufferCreateParams Params;
		Params.DebugName = TEXT("RealtimeMeshDebugLineIndexBuffer");
		Params.Size = NumIndices * sizeof(uint16);
		Params.Stride = sizeof(uint16);
		Params.Usage = BUF_Static | BUF_IndexBuffer;
		Params.InitialState = ERHIAccess::VertexOrIndexBuffer;
		IndexBufferRHI = CreateRealtimeMeshBuffer(RHICmdList, Params);
		
		// Linear indices [0, 1, 2, ...]; the shader derives each line's start/end vertex.
		uint16* IndexData = static_cast<uint16*>(RHICmdList.LockBuffer(IndexBufferRHI, 0, NumIndices * sizeof(uint16), RLM_WriteOnly));
		for (uint32 i = 0; i < NumIndices; ++i)
		{
			IndexData[i] = static_cast<uint16>(i);
		}
		RHICmdList.UnlockBuffer(IndexBufferRHI);
	}

	void FRealtimeMeshDebugLineIndexBuffer::ReleaseRHI()
	{
		IndexBufferRHI.SafeRelease();
		FIndexBuffer::ReleaseRHI();
	}

	FRealtimeMeshDebugVertexFactory::~FRealtimeMeshDebugVertexFactory()
	{
		FRenderResource::ReleaseResource();
	}

	bool FRealtimeMeshDebugVertexFactory::ShouldCompilePermutation(const FVertexFactoryShaderPermutationParameters& Parameters)
	{
		// Only drawn with the engine's vertex color and wireframe debug materials, all surface materials. Not
		// bIsSpecialEngineMaterial: the vertex color ones aren't special engine materials, and no special engine
		// material shows vertex colors.
		return Parameters.MaterialParameters.MaterialDomain == MD_Surface &&
		       Parameters.MaterialParameters.bIsUsedWithStaticLighting == false &&
		       IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	void FRealtimeMeshDebugVertexFactory::ModifyCompilationEnvironment(const FVertexFactoryShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		if (RHISupportsManualVertexFetch(Parameters.Platform))
		{
			OutEnvironment.SetDefineIfUnset(TEXT("MANUAL_VERTEX_FETCH"), TEXT("1"));
		}

		// Must match the scene proxy's bVFRequiresPrimitiveUniformBuffer decision or GPUScene binding breaks.
		OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), VertexFactoryTypeUsesGPUScene(Parameters.VertexFactoryType, Parameters.Platform));

		OutEnvironment.SetDefine(TEXT("REALTIME_MESH_DEBUG_VERTEX_FACTORY"), 1);
		OutEnvironment.SetDefine(TEXT("SHOW_NORMALS"), 1);
		OutEnvironment.SetDefine(TEXT("SHOW_TANGENTS"), 1);
		OutEnvironment.SetDefine(TEXT("SHOW_BINORMALS"), 1);
		OutEnvironment.SetDefine(TEXT("DEBUG_LINE_LENGTH"), 10.0f);

		FRealtimeMeshVertexFactory::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}

	void FRealtimeMeshDebugVertexFactory::ValidateCompiledResult(const FVertexFactoryType* Type, EShaderPlatform Platform, const FShaderParameterMap& ParameterMap, TArray<FString>& OutErrors)
	{
		if (VertexFactoryTypeUsesGPUScene(Type, Platform)
			&& !IsMobilePlatform(Platform) // On mobile VS may use PrimitiveUB while GPUScene is enabled
			&& ParameterMap.ContainsParameterAllocation(FPrimitiveUniformShaderParameters::FTypeInfo::GetStructMetadata()->GetShaderVariableName()))
		{
			OutErrors.AddUnique(*FString::Printf(TEXT("Shader attempted to bind the Primitive uniform buffer even though Vertex Factory %s computes a PrimitiveId per-instance. This will break auto-instancing. Shaders should use GetPrimitiveData(Parameters).Member instead of Primitive.Member."), Type->GetName()));
		}
	}

	void FRealtimeMeshDebugVertexFactory::Initialize(FRHICommandListBase& RHICmdList, const TMap<FRealtimeMeshStreamKey, TSharedPtr<FRealtimeMeshGPUBuffer>>& Buffers)
	{
		InUseVertexBuffers.Empty();
		bool bIsValid = true;

		FInt32Range ValidVertexRange(0, TNumericLimits<int32>::Max());

		// Position is required; tangents/color fall back to null buffers when absent.
		BindVertexBuffer(bIsValid, ValidVertexRange, InUseVertexBuffers, Data.PositionComponent, Buffers,
		                 FRealtimeMeshStreams::PositionStreamName, EVertexStreamUsage::Default);
		BindVertexBufferSRV(bIsValid, Data.PositionComponentSRV, Buffers, FRealtimeMeshStreams::PositionStreamName);

		const TSharedPtr<FRealtimeMeshGPUBuffer> TangentBuffer = Buffers.FindRef(FRealtimeMeshStreams::Tangents);
		if (TangentBuffer && TangentBuffer->Num() > 0)
		{
			BindVertexBuffer(bIsValid, ValidVertexRange, InUseVertexBuffers, Data.TangentBasisComponents[0], Buffers,
							 FRealtimeMeshStreams::TangentsStreamName, EVertexStreamUsage::ManualFetch, false, 0);
			BindVertexBuffer(bIsValid, ValidVertexRange, InUseVertexBuffers, Data.TangentBasisComponents[1], Buffers,
							 FRealtimeMeshStreams::TangentsStreamName, EVertexStreamUsage::ManualFetch, false, 1);
			BindVertexBufferSRV(bIsValid, Data.TangentsSRV, Buffers, FRealtimeMeshStreams::TangentsStreamName);
		}
		else
		{			
			Data.TangentBasisComponents[0] = FVertexStreamComponent(&GRealtimeMeshNullTangentVertexBuffer, 0, 0, VET_Short4, EVertexStreamUsage::ManualFetch);
			Data.TangentBasisComponents[1] = FVertexStreamComponent(&GRealtimeMeshNullTangentVertexBuffer, sizeof(FPackedRGBA16N), 0, VET_Short4, EVertexStreamUsage::ManualFetch);
			Data.TangentsSRV = GRealtimeMeshNullTangentVertexBuffer.VertexBufferSRV;
		}

		const TSharedPtr<FRealtimeMeshGPUBuffer> ColorBuffer = Buffers.FindRef(FRealtimeMeshStreams::Color);
		if (ColorBuffer && ColorBuffer->Num() > 0)
		{
			BindVertexBuffer(bIsValid, ValidVertexRange, InUseVertexBuffers, Data.ColorComponent, Buffers,
							 FRealtimeMeshStreams::ColorStreamName, EVertexStreamUsage::ManualFetch, true, 0, true);
			BindVertexBufferSRV(bIsValid, Data.ColorComponentsSRV, Buffers, FRealtimeMeshStreams::ColorStreamName);
		}
		else
		{
			Data.ColorComponent = FVertexStreamComponent(&GRealtimeMeshNullColorVertexBuffer, 0, 0, VET_Color, EVertexStreamUsage::ManualFetch);
			Data.ColorComponentsSRV = GRealtimeMeshNullColorVertexBuffer.VertexBufferSRV;			
		}

		if (bIsValid && ValidVertexRange.GetLowerBoundValue() < ValidVertexRange.GetUpperBoundValue())
		{
			ValidRange = FRealtimeMeshStreamRange(ValidVertexRange, ValidVertexRange);
		}
		else
		{
			ValidRange = FRealtimeMeshStreamRange::Empty();
		}

		UniformBuffer = CreateDebugVertexFactoryUniformBuffer();

		InitResource(RHICmdList);
	}

	void FRealtimeMeshDebugVertexFactory::InitRHI(FRHICommandListBase& RHICmdList)
	{
		FVertexDeclarationElementList Elements;

		if (Data.PositionComponent.VertexBuffer)
		{
			Elements.Add(AccessStreamComponent(Data.PositionComponent, 0));
		}

		if (Data.TangentBasisComponents[0].VertexBuffer)
		{
			Elements.Add(AccessStreamComponent(Data.TangentBasisComponents[0], 1));
		}

		if (Data.TangentBasisComponents[1].VertexBuffer)
		{
			Elements.Add(AccessStreamComponent(Data.TangentBasisComponents[1], 2));
		}

		if (Data.ColorComponent.VertexBuffer)
		{
			Elements.Add(AccessStreamComponent(Data.ColorComponent, 3));
		}

		// Primitive ID stream must match the scene proxy's bVFRequiresPrimitiveUniformBuffer setting.
		if (VertexFactoryTypeUsesGPUScene(GetType(), GetFeatureLevel()))
		{
			RMC_ADD_PRIMITIVE_ID_STREAM_ELEMENT(EVertexInputStreamType::Default, Elements, 13);
		}

		check(Elements.Num() > 0);
		InitDeclaration(Elements);

		FVertexFactory::InitRHI(RHICmdList);
	}

	FVertexFactoryShaderParameters* FRealtimeMeshDebugVertexFactory::ConstructShaderParameters(EShaderFrequency ShaderFrequency)
	{
		return ShaderFrequency == SF_Vertex ? new FRealtimeMeshDebugVertexFactoryShaderParameters() : nullptr;
	}

	bool FRealtimeMeshDebugVertexFactory::GatherVertexBufferResources(struct FRealtimeMeshResourceReferenceList& ActiveResources) const
	{
		bool bHasValidResources = false;
		
		for (const auto& VertexBuffer : InUseVertexBuffers)
		{
			if (auto Buffer = VertexBuffer.Pin())
			{
				ActiveResources.AddResource(Buffer);
				bHasValidResources = true;
			}
		}
		
		return bHasValidResources;
	}

	FIndexBuffer& FRealtimeMeshDebugVertexFactory::GetIndexBuffer(bool& bDepthOnly, bool& bMatrixInverted, struct FRealtimeMeshResourceReferenceList& ActiveResources) const
	{
		bDepthOnly = false;
		bMatrixInverted = false;

		check(GRealtimeMeshDebugLineIndexBuffer.IsInitialized());

		return GRealtimeMeshDebugLineIndexBuffer;
	}

	TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters> FRealtimeMeshDebugVertexFactory::CreateDebugVertexFactoryUniformBuffer() const
	{
		FLocalVertexFactoryUniformShaderParameters UniformParameters;

		// VertexFetch_Parameters: x = vertex offset, y = mode bitmask (1=normals, 2=tangents, 4=binormals),
		// z = line length (float bits as uint), w = number of active channels.
		const uint32 DebugModeBitmask = DebugMode & (Normals | Tangents | Binormals);
		const uint32 NumActiveChannels = FMath::CountBits(DebugModeBitmask);
		
		UniformParameters.VertexFetch_Parameters = FIntVector4(
			0,
			DebugModeBitmask,
			FMath::AsUInt(LineLength),
			NumActiveChannels
		);
		
		UniformParameters.VertexFetch_PositionBuffer = Data.PositionComponentSRV ? Data.PositionComponentSRV : GNullColorVertexBuffer.VertexBufferSRV.GetReference();
		UniformParameters.VertexFetch_PreSkinPositionBuffer = Data.PositionComponentSRV ? Data.PositionComponentSRV : GNullColorVertexBuffer.VertexBufferSRV.GetReference();
		UniformParameters.VertexFetch_PackedTangentsBuffer = Data.TangentsSRV ? Data.TangentsSRV : GNullColorVertexBuffer.VertexBufferSRV.GetReference();
		UniformParameters.VertexFetch_TexCoordBuffer = GNullColorVertexBuffer.VertexBufferSRV.GetReference();
		UniformParameters.VertexFetch_ColorComponentsBuffer = Data.ColorComponentsSRV ? Data.ColorComponentsSRV : GNullColorVertexBuffer.VertexBufferSRV.GetReference();

		UniformParameters.LODLightmapDataIndex = 0;
		UniformParameters.PreSkinBaseVertexIndex = 0;
		
		return TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters>::CreateUniformBufferImmediate(UniformParameters, UniformBuffer_MultiFrame);
	}

	FRHIUniformBuffer* FRealtimeMeshDebugVertexFactory::GetUniformBuffer() const
	{
		return UniformBuffer.GetReference();
	}

	void FRealtimeMeshDebugVertexFactory::RefreshUniformBuffer()
	{
		UniformBuffer = CreateDebugVertexFactoryUniformBuffer();
	}

	void FRealtimeMeshDebugVertexFactoryShaderParameters::Bind(const FShaderParameterMap& ParameterMap)
	{
		// Nothing to bind; everything is in the uniform buffer.
	}

	void FRealtimeMeshDebugVertexFactoryShaderParameters::GetElementShaderBindings(
		const FSceneInterface* Scene,
		const FSceneView* View,
		const FMeshMaterialShader* Shader,
		const EVertexInputStreamType InputStreamType,
		ERHIFeatureLevel::Type FeatureLevel,
		const FVertexFactory* VertexFactory,
		const FMeshBatchElement& BatchElement,
		FMeshDrawSingleShaderBindings& ShaderBindings,
		FVertexInputStreamArray& VertexStreams) const
	{
		const FRealtimeMeshDebugVertexFactory* DebugVF = static_cast<const FRealtimeMeshDebugVertexFactory*>(VertexFactory);
		
		FRHIUniformBuffer* VertexFactoryUniformBuffer = DebugVF->GetUniformBuffer();
		if (VertexFactoryUniformBuffer)
		{
			ShaderBindings.Add(Shader->GetUniformBufferParameter<FLocalVertexFactoryUniformShaderParameters>(), VertexFactoryUniformBuffer);
		}
	}
}

using namespace RealtimeMesh;

IMPLEMENT_TYPE_LAYOUT(FRealtimeMeshDebugVertexFactoryShaderParameters);

IMPLEMENT_VERTEX_FACTORY_PARAMETER_TYPE(FRealtimeMeshDebugVertexFactory, SF_Vertex, FRealtimeMeshDebugVertexFactoryShaderParameters);

IMPLEMENT_VERTEX_FACTORY_TYPE(FRealtimeMeshDebugVertexFactory, "/Plugin/RealtimeMeshComponent/RealtimeMeshDebugVertexFactory.ush",
	EVertexFactoryFlags::UsedWithMaterials
	| EVertexFactoryFlags::SupportsDynamicLighting
	| EVertexFactoryFlags::SupportsPositionOnly
	| VertexFactorySupportsGPUSceneFlag
	| EVertexFactoryFlags::SupportsManualVertexFetch
);