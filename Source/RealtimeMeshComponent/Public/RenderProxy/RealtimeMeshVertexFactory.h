// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshGPUBuffer.h"
#include "Core/RealtimeMeshEngineCompat.h"
#include "ShaderParameters.h"
#include "Components.h"
#include "VertexFactory.h"
#include "GPUSkinVertexFactory.h" // FGPUSkinPassThroughFactoryLooseParameters (prev-position / motion vectors)
#include "Core/RealtimeMeshStreamRange.h"


class FMaterial;
class FSceneView;
struct FMeshBatchElement;


namespace RealtimeMesh
{
	class FRealtimeMeshNullColorVertexBuffer : public FVertexBuffer
	{
	public:
		FRealtimeMeshNullColorVertexBuffer() = default;
		virtual ~FRealtimeMeshNullColorVertexBuffer() override = default;
		virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
		virtual void ReleaseRHI() override;

		FShaderResourceViewRHIRef VertexBufferSRV;
	};
	class FRealtimeMeshNullTangentVertexBuffer : public FVertexBuffer
	{
	public:
		FRealtimeMeshNullTangentVertexBuffer() = default;
		virtual ~FRealtimeMeshNullTangentVertexBuffer() override = default;
		virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
		virtual void ReleaseRHI() override;

		FShaderResourceViewRHIRef VertexBufferSRV;
	};
	class FRealtimeMeshNullTexCoordVertexBuffer : public FVertexBuffer
	{
	public:
		FRealtimeMeshNullTexCoordVertexBuffer() = default;
		virtual ~FRealtimeMeshNullTexCoordVertexBuffer() override = default;
		virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
		virtual void ReleaseRHI() override;

		FShaderResourceViewRHIRef VertexBufferSRV;
	};

	/** The global null color vertex buffer, which is set with a stride of 0 on meshes without a color component. */
	extern REALTIMEMESHCOMPONENT_API TGlobalResource<FRealtimeMeshNullColorVertexBuffer, FRenderResource::EInitPhase::Pre> GRealtimeMeshNullColorVertexBuffer;
	extern REALTIMEMESHCOMPONENT_API TGlobalResource<FRealtimeMeshNullTangentVertexBuffer, FRenderResource::EInitPhase::Pre> GRealtimeMeshNullTangentVertexBuffer;
	extern REALTIMEMESHCOMPONENT_API TGlobalResource<FRealtimeMeshNullTexCoordVertexBuffer, FRenderResource::EInitPhase::Pre> GRealtimeMeshNullTexCoordVertexBuffer;

	
	extern REALTIMEMESHCOMPONENT_API TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters> CreateRealtimeMeshVFUniformBuffer(
		const class FRealtimeMeshLocalVertexFactory* VertexFactory, uint32 LODLightmapDataIndex);


	class REALTIMEMESHCOMPONENT_API FRealtimeMeshVertexFactory : public FVertexFactory
	{
	public:
		FRealtimeMeshVertexFactory(ERHIFeatureLevel::Type InFeatureLevel)
			: FVertexFactory(InFeatureLevel)
		{
		}

		virtual EPrimitiveType GetPrimitiveType() const { return PT_TriangleList; }

		/**
		 * The index buffer a batch draws. bMatrixInverted: in, the transform mirrors; out, whether the buffer returned has
		 * reversed winding. bDepthOnly always comes back false: depth-only index buffers are not drawn.
		 */
		virtual FIndexBuffer& GetIndexBuffer(bool& bDepthOnly, bool& bMatrixInverted, struct FRealtimeMeshResourceReferenceList& ActiveResources) const = 0;

		virtual FRealtimeMeshStreamRange GetValidRange() const = 0;
		virtual bool IsValidStreamRange(const FRealtimeMeshStreamRange& StreamRange) const = 0;

		virtual void Initialize(FRHICommandListBase& RHICmdList, const TMap<FRealtimeMeshStreamKey, TSharedPtr<FRealtimeMeshGPUBuffer>>& Buffers) = 0;

		virtual FRHIUniformBuffer* GetUniformBuffer() const = 0;

		virtual bool GatherVertexBufferResources(struct FRealtimeMeshResourceReferenceList& ActiveResources) const = 0;
		
	protected:
		// Binding helpers for RMC's own vertex factories.
		static TSharedPtr<FRealtimeMeshGPUBuffer> FindBuffer(const FRealtimeMeshStreamProxyMap& Buffers, ERealtimeMeshStreamType StreamType, FName BufferName)
		{
			const FRealtimeMeshStreamKey Key(StreamType, BufferName);
			const TSharedPtr<FRealtimeMeshGPUBuffer>* FoundBuffer = Buffers.Find(Key);
			return FoundBuffer ? *FoundBuffer : TSharedPtr<FRealtimeMeshGPUBuffer>();
		}

		static void BindVertexBufferSRV(bool& bIsValid, FRHIShaderResourceView*& OutStreamSRV, const FRealtimeMeshStreamProxyMap& Buffers, FName BufferName,
		                                bool bIsOptional = false)
		{
			const TSharedPtr<FRealtimeMeshGPUBuffer> FoundBuffer = FindBuffer(Buffers, ERealtimeMeshStreamType::Vertex, BufferName);

			if (!FoundBuffer.IsValid())
			{
				bIsValid &= bIsOptional;
				return;
			}

			const TSharedPtr<FRealtimeMeshVertexBuffer> VertexBuffer = StaticCastSharedPtr<FRealtimeMeshVertexBuffer>(FoundBuffer);
			OutStreamSRV = VertexBuffer->ShaderResourceViewRHI;
		}

		static void BindVertexBuffer(bool& bIsValid, FInt32Range& ValidRange, TSet<TWeakPtr<FRealtimeMeshVertexBuffer>>& InUseBuffers, FVertexStreamComponent& OutStreamComponent,
		                             const FRealtimeMeshStreamProxyMap& Buffers,
		                             FName BufferName, EVertexStreamUsage Usage, bool bIsOptional = false, uint8 ElementIndex = 0,
		                             bool bAllowZeroStride = false)
		{
			const TSharedPtr<FRealtimeMeshGPUBuffer> FoundBuffer = FindBuffer(Buffers, ERealtimeMeshStreamType::Vertex, BufferName);

			if (!FoundBuffer.IsValid())
			{
				bIsValid &= bIsOptional;
				if (!bIsOptional)
				{
					ValidRange = FInt32Range(0, 0);
				}
				return;
			}

			const TSharedPtr<FRealtimeMeshVertexBuffer> VertexBuffer = StaticCastSharedPtr<FRealtimeMeshVertexBuffer>(FoundBuffer);

			const uint16 ElementOffset = ElementIndex * VertexBuffer->GetElementStride();

			const bool bIsElementValid = static_cast<uint32>(ElementOffset + VertexBuffer->GetElementStride()) <= VertexBuffer->GetStride();
			bIsValid &= bIsOptional || bIsElementValid;

			if (bIsElementValid)
			{
				InUseBuffers.Add(VertexBuffer);

				const bool bIsZeroStride = bAllowZeroStride && VertexBuffer->Num() == 1;
				const int32 Stride = bIsZeroStride ? 0 : VertexBuffer->GetStride();

				OutStreamComponent = FVertexStreamComponent(VertexBuffer.Get(), ElementOffset, Stride, VertexBuffer->GetVertexType(), Usage);

				// A zero-stride buffer's single element covers any range, so it doesn't limit ValidRange.
				if (!bIsZeroStride)
				{
					ValidRange = FInt32Range::Intersection(ValidRange, FInt32Range(0, VertexBuffer->Num()));
				}
			}
		}
	
		static void BindTexCoordsBuffer(bool& bIsValid, FInt32Range& ValidRange, TSet<TWeakPtr<FRealtimeMeshVertexBuffer>>& InUseBuffers, TArray<FVertexStreamComponent, TFixedAllocator<MAX_STATIC_TEXCOORDS / 2>>& OutStreamComponents,
				uint8& OutNumTexCoords, const FRealtimeMeshStreamProxyMap& Buffers, FName BufferName, EVertexStreamUsage Usage, bool bIsOptional = false, bool bAllowZeroStride = false)
		{
			const TSharedPtr<FRealtimeMeshGPUBuffer> FoundBuffer = FindBuffer(Buffers, ERealtimeMeshStreamType::Vertex, BufferName);

			if (!FoundBuffer.IsValid())
			{
				bIsValid &= bIsOptional;
				if (!bIsOptional)
				{
					ValidRange = FInt32Range(0, 0);
				}
				return;
			}

			const TSharedPtr<FRealtimeMeshVertexBuffer> VertexBuffer = StaticCastSharedPtr<FRealtimeMeshVertexBuffer>(FoundBuffer);

			OutNumTexCoords = VertexBuffer->NumElements();

			InUseBuffers.Add(VertexBuffer);
			const bool bIsZeroStride = bAllowZeroStride && VertexBuffer->Num() == 1;

			

			for (int32 Index = 0; Index < VertexBuffer->NumElements();)
			{
				// Bind texcoords in pairs where a double-width vertex format exists.
				const int32 RemainingElements = VertexBuffer->NumElements() - Index;
				const int32 ElementOffset = Index * VertexBuffer->GetElementStride();
				const EVertexElementType VertexType = VertexBuffer->GetVertexType();
				const auto DoubleElementType = FRealtimeMeshElementType(VertexBuffer->GetBufferLayout().GetElementType().GetDatumType(),
					VertexBuffer->GetBufferLayout().GetElementType().GetNumDatums() * 2);
				const EVertexElementType DoubleVertexType = FRealtimeMeshBufferLayoutUtilities::GetElementTypeDetails(DoubleElementType).GetVertexType();
				
				if (RemainingElements >= 2 && DoubleVertexType != VET_None)
				{
					OutStreamComponents.Emplace(VertexBuffer.Get(), ElementOffset, VertexBuffer->GetStride(), DoubleVertexType, Usage);
					Index += 2;
				}
				else
				{
					OutStreamComponents.Emplace(VertexBuffer.Get(), ElementOffset, VertexBuffer->GetStride(), VertexType, Usage);
					Index += 1;
				}
			}
			
			// A zero-stride buffer's single element covers any range, so it doesn't limit ValidRange.
			if (!bIsZeroStride)
			{
				ValidRange = FInt32Range::Intersection(ValidRange, FInt32Range(0, VertexBuffer->Num()));
			}
		}

		static void BindIndexBuffer(bool& bIsValid, FInt32Range& ValidRange, TWeakPtr<FRealtimeMeshIndexBuffer>& OutIndexBuffer, const FRealtimeMeshStreamProxyMap& Buffers,
		                            FName BufferName, bool bIsOptional = false)
		{
			const TSharedPtr<FRealtimeMeshGPUBuffer> FoundBuffer = FindBuffer(Buffers, ERealtimeMeshStreamType::Index, BufferName);

			if (!FoundBuffer.IsValid() || !FoundBuffer->IsResourceInitialized() || !StaticCastSharedPtr<FRealtimeMeshIndexBuffer>(FoundBuffer)->IndexBufferRHI)
			{
				if (!bIsOptional)
				{
					bIsValid = false;
					ValidRange = FInt32Range(0, 0);
				}
				return;
			}

			const TSharedPtr<FRealtimeMeshIndexBuffer> IndexBuffer = StaticCastSharedPtr<FRealtimeMeshIndexBuffer>(FoundBuffer);
			OutIndexBuffer = IndexBuffer;

			ValidRange = FInt32Range::Intersection(ValidRange, FInt32Range(0, IndexBuffer->Num()));
		}
	};


	/**
	 * Default RMC vertex factory, closely modeled on FLocalVertexFactory.
	 */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshLocalVertexFactory : public FRealtimeMeshVertexFactory
	{
		DECLARE_VERTEX_FACTORY_TYPE(FRealtimeMeshLocalVertexFactory);

	public:
		FRealtimeMeshLocalVertexFactory(ERHIFeatureLevel::Type InFeatureLevel)
			: FRealtimeMeshVertexFactory(InFeatureLevel)
			  , IndexBuffer(nullptr)
			  , ReversedIndexBuffer(nullptr)
			  , ValidRange(FRealtimeMeshStreamRange::Empty())
			  , ColorStreamIndex(INDEX_NONE)
		{
		}

		struct FDataType : public FStaticMeshDataType
		{
			FVertexStreamComponent PreSkinPositionComponent;
			FRHIShaderResourceView* PreSkinPositionComponentSRV = nullptr;
#if WITH_EDITORONLY_DATA
			const class UStaticMesh* StaticMesh = nullptr;
			bool bIsCoarseProxy = false;
#endif
		};

		static bool ShouldCompilePermutation(const FVertexFactoryShaderPermutationParameters& Parameters);

		static void ModifyCompilationEnvironment(const FVertexFactoryShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);

		static void ValidateCompiledResult(const FVertexFactoryType* Type, EShaderPlatform Platform, const FShaderParameterMap& ParameterMap, TArray<FString>& OutErrors);

		static void GetPSOPrecacheVertexFetchElements(EVertexInputStreamType VertexInputStreamType, FVertexDeclarationElementList& Elements);
		
		static void GetVertexElements(ERHIFeatureLevel::Type FeatureLevel, EVertexInputStreamType InputStreamType, bool bSupportsManualVertexFetch, FDataType& Data, FVertexDeclarationElementList& Elements);


		virtual EPrimitiveType GetPrimitiveType() const override { return PT_TriangleList; }

		virtual FIndexBuffer& GetIndexBuffer(bool& bDepthOnly, bool& bMatrixInverted, struct FRealtimeMeshResourceReferenceList& ActiveResources) const override;

		virtual FRealtimeMeshStreamRange GetValidRange() const override { return ValidRange; }
		virtual bool IsValidStreamRange(const FRealtimeMeshStreamRange& StreamRange) const override;

		virtual void Initialize(FRHICommandListBase& RHICmdList, const TMap<FRealtimeMeshStreamKey, TSharedPtr<FRealtimeMeshGPUBuffer>>& Buffers) override;

		virtual bool GatherVertexBufferResources(struct FRealtimeMeshResourceReferenceList& ActiveResources) const override;

		virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
		
		virtual void ReleaseRHI() override;


		UE_DEPRECATED(5.8, "Unused: the color override stream is bound through GetColorOverrideStream.")
		void SetColorOverrideStream(FRHICommandList& RHICmdList, const FVertexBuffer* ColorVertexBuffer) const;

		void GetColorOverrideStream(const FVertexBuffer* ColorVertexBuffer, FVertexInputStreamArray& VertexStreams) const;

		FORCEINLINE FRHIShaderResourceView* GetPositionsSRV() const
		{
			return Data.PositionComponentSRV;
		}

		FORCEINLINE FRHIShaderResourceView* GetPreSkinPositionSRV() const
		{
			return Data.PreSkinPositionComponentSRV ? Data.PreSkinPositionComponentSRV : GNullColorVertexBuffer.VertexBufferSRV.GetReference();
		}

		FORCEINLINE FRHIShaderResourceView* GetTangentsSRV() const
		{
			return Data.TangentsSRV;
		}

		FORCEINLINE FRHIShaderResourceView* GetTextureCoordinatesSRV() const
		{
			return Data.TextureCoordinatesSRV;
		}

		FORCEINLINE FRHIShaderResourceView* GetColorComponentsSRV() const
		{
			return Data.ColorComponentsSRV;
		}

		FORCEINLINE uint32 GetColorIndexMask() const
		{
			return Data.ColorIndexMask;
		}

		FORCEINLINE int GetLightMapCoordinateIndex() const
		{
			return Data.LightMapCoordinateIndex;
		}

		FORCEINLINE int GetNumTexcoords() const
		{
			return Data.NumTexCoords;
		}

		virtual FRHIUniformBuffer* GetUniformBuffer() const override
		{
			return UniformBuffer.GetReference();
		}

		// Motion vectors: with a PositionPrev stream (written by compute or CPU) this factory feeds the
		// engine's GPU-skin-passthrough prev-position path so the velocity pass sees the deformation.
		bool HasPrevPosition() const { return bHasPrevPosition; }
#if RMC_ENGINE_HAS_DEFORMATION_MOTION_VECTORS
		const TUniformBufferRef<FGPUSkinPassThroughFactoryLooseParameters>& GetPrevPositionLooseUniformBuffer() const { return PrevPositionLooseUniformBuffer; }
#endif
		FRHIShaderResourceView* GetCurrentPositionSRVForVelocity() const { return CurrentPositionSRV.GetReference(); }
		FRHIShaderResourceView* GetPrevPositionSRVForVelocity() const { return PrevPositionSRV.GetReference(); }

		// Call after writing positions so the velocity pass uses prev positions this frame. Frames
		// without a call get no velocity, since the stamped FrameNumber won't match View.FrameCounter.
		void UpdatePrevPositionFrame(FRHICommandListBase& RHICmdList, uint32 FrameCounter);

	protected:
		const FDataType& GetData() const { return Data; }


		static void GetVertexElements(
			ERHIFeatureLevel::Type FeatureLevel, 
			EVertexInputStreamType InputStreamType, 
			bool bSupportsManualVertexFetch,
			FDataType& Data, 
			FVertexDeclarationElementList& Elements,
			FVertexStreamList& InOutStreams,
			int32& OutColorStreamIndex);
		
		FDataType Data;
		TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters> UniformBuffer;

		TSet<TWeakPtr<FRealtimeMeshVertexBuffer>> InUseVertexBuffers;

		TWeakPtr<FRealtimeMeshIndexBuffer> IndexBuffer;
		// Never set: depth-only index buffers are not used for rendering.
		TWeakPtr<FRealtimeMeshIndexBuffer> DepthOnlyIndexBuffer;
		TWeakPtr<FRealtimeMeshIndexBuffer> ReversedIndexBuffer;
		// Never set: depth-only index buffers are not used for rendering.
		TWeakPtr<FRealtimeMeshIndexBuffer> ReversedDepthOnlyIndexBuffer;

		// The same buffers, for GetIndexBuffer. Whoever draws with this factory holds them: a factory is only ever
		// used with the buffers it was initialized with, by buffer sets that hold those buffers.
		FRealtimeMeshIndexBuffer* IndexBufferForDraw = nullptr;
		// Never set: depth-only index buffers are not used for rendering.
		FRealtimeMeshIndexBuffer* DepthOnlyIndexBufferForDraw = nullptr;
		FRealtimeMeshIndexBuffer* ReversedIndexBufferForDraw = nullptr;
		// Never set: depth-only index buffers are not used for rendering.
		FRealtimeMeshIndexBuffer* ReversedDepthOnlyIndexBufferForDraw = nullptr;

		FRealtimeMeshStreamRange ValidRange;

		int32 ColorStreamIndex;

		// The loose uniform buffer always exists (null SRVs, FrameNumber=-1 without PositionPrev) so the
		// SUPPORT_GPUSKIN_PASSTHROUGH shader path always has a valid binding.
		bool bHasPrevPosition = false;
		FShaderResourceViewRHIRef CurrentPositionSRV;
		FShaderResourceViewRHIRef PrevPositionSRV;
#if RMC_ENGINE_HAS_DEFORMATION_MOTION_VECTORS
		TUniformBufferRef<FGPUSkinPassThroughFactoryLooseParameters> PrevPositionLooseUniformBuffer;
#endif
	};


	/** Shader parameter class used by FRealtimeMeshVertexFactory only - no derived classes. */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshVertexFactoryShaderParameters : public FVertexFactoryShaderParameters
	{
		DECLARE_TYPE_LAYOUT(FRealtimeMeshVertexFactoryShaderParameters, NonVirtual);

	public:
		void Bind(const FShaderParameterMap& ParameterMap);

		void GetElementShaderBindings(const FSceneInterface* Scene, const FSceneView* View, const FMeshMaterialShader* Shader,
		                              const EVertexInputStreamType InputStreamType, ERHIFeatureLevel::Type FeatureLevel, const FVertexFactory* VertexFactory,
		                              const FMeshBatchElement& BatchElement, FMeshDrawSingleShaderBindings& ShaderBindings, FVertexInputStreamArray& VertexStreams) const;

		// SpeedTree LOD parameter
		LAYOUT_FIELD(FShaderParameter, LODParameter);

		// True if LODParameter is bound, which takes the slow path in GetElementShaderBindings.
		LAYOUT_FIELD(bool, bAnySpeedTreeParamIsBound);

		// "bIsGPUSkinPassThrough" loose param gating the prev-position (motion vector) path. Unbound on 5.8+, where it is in the uniform buffer.
		LAYOUT_FIELD(FShaderParameter, GPUSkinPassThroughParameter);
	};

	// For a factory whose PositionPrev was just written from the CPU. The next view family to render
	// (FRealtimeMeshSceneViewExtension) applies the stamp with its FrameCounter, so motion vectors show
	// the change for exactly that frame. Render thread only.
	REALTIMEMESHCOMPONENT_API void QueuePrevPositionFrameStamp(const TSharedPtr<FRealtimeMeshVertexFactory>& VertexFactory);
	REALTIMEMESHCOMPONENT_API void ApplyQueuedPrevPositionFrameStamps(FRHICommandListBase& RHICmdList, uint32 FrameCounter);
}
