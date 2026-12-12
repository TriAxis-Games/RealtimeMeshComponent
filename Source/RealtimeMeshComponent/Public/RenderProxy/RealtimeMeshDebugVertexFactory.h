// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshVertexFactory.h"
#include "Core/RealtimeMeshStreamRange.h"
#include "RenderResource.h"

namespace RealtimeMesh
{
	/**
	 * Shared sequential index buffer [0, 1, 2, ...]; the shader derives each debug line's endpoints from it.
	 * Part of RMC's debug drawing, not an extension point.
	 */
	class FRealtimeMeshDebugLineIndexBuffer : public FIndexBuffer
	{
	public:
		static const uint32 MaxDebugVertices = 32768;
		
		virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
		virtual void ReleaseRHI() override;
		
		// The one shared buffer, a global render resource initialized with the RHI. The pointer doesn't own it.
		REALTIMEMESHCOMPONENT_API static TSharedPtr<FRealtimeMeshDebugLineIndexBuffer> Get();
	};
	/**
	 * Draws normals, tangents and binormals as lines generated in the shader from the mesh's vertex data.
	 * Part of RMC's debug drawing, not an extension point.
	 */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshDebugVertexFactory : public FRealtimeMeshVertexFactory
	{
		DECLARE_VERTEX_FACTORY_TYPE(FRealtimeMeshDebugVertexFactory);

	public:
		FRealtimeMeshDebugVertexFactory(ERHIFeatureLevel::Type InFeatureLevel)
			: FRealtimeMeshVertexFactory(InFeatureLevel)
			, DebugMode(0)
			, LineLength(5.0f)
			, ValidRange(FRealtimeMeshStreamRange::Empty())
		{
		}

		struct FDataType
		{
			FVertexStreamComponent PositionComponent;
			FVertexStreamComponent TangentBasisComponents[2];
			FVertexStreamComponent ColorComponent;
			
			FRHIShaderResourceView* PositionComponentSRV = nullptr;
			FRHIShaderResourceView* TangentsSRV = nullptr;
			FRHIShaderResourceView* ColorComponentsSRV = nullptr;
		};

		virtual ~FRealtimeMeshDebugVertexFactory() override;

		enum EDebugMode
		{
			None = 0,
			Normals = 1 << 0,
			Tangents = 1 << 1, 
			Binormals = 1 << 2,
			VertexColors UE_DEPRECATED(5.8, "The debug lines don't draw vertex colors; r.RealtimeMesh.ShowVertexColors shows them on the mesh.") = 1 << 3
		};

		void SetDebugMode(uint32 InDebugMode) { DebugMode = InDebugMode; }
		void SetLineLength(float InLineLength) { LineLength = InLineLength; }

		static bool ShouldCompilePermutation(const FVertexFactoryShaderPermutationParameters& Parameters);

		static void ModifyCompilationEnvironment(const FVertexFactoryShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);

		static void ValidateCompiledResult(const FVertexFactoryType* Type, EShaderPlatform Platform, const FShaderParameterMap& ParameterMap, TArray<FString>& OutErrors);

		virtual void Initialize(FRHICommandListBase& RHICmdList, const TMap<FRealtimeMeshStreamKey, TSharedPtr<FRealtimeMeshGPUBuffer>>& Buffers) override;

		virtual void InitRHI(FRHICommandListBase& RHICmdList) override;

		static FVertexFactoryShaderParameters* ConstructShaderParameters(EShaderFrequency ShaderFrequency);

		virtual EPrimitiveType GetPrimitiveType() const override { return PT_LineList; }
		
		virtual FRealtimeMeshStreamRange GetValidRange() const override { return ValidRange; }
		virtual bool IsValidStreamRange(const FRealtimeMeshStreamRange& StreamRange) const override { return ValidRange.Contains(StreamRange); }

		virtual FIndexBuffer& GetIndexBuffer(bool& bDepthOnly, bool& bMatrixInverted, struct FRealtimeMeshResourceReferenceList& ActiveResources) const override;
		virtual FRHIUniformBuffer* GetUniformBuffer() const override;

		virtual bool GatherVertexBufferResources(struct FRealtimeMeshResourceReferenceList& ActiveResources) const override;

		uint32 GetDebugMode() const { return DebugMode; }
		float GetLineLength() const { return LineLength; }

		// The uniform buffer bakes in the debug mode and line length, so a cached factory must call this
		// after SetDebugMode or SetLineLength. Render thread only.
		void RefreshUniformBuffer();

	private:
		TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters> CreateDebugVertexFactoryUniformBuffer() const;

	public:
		FDataType Data; // Public for the shader parameters
		
	protected:
		uint32 DebugMode;
		float LineLength;
		FRealtimeMeshStreamRange ValidRange;
		
		TSet<TWeakPtr<FRealtimeMeshVertexBuffer>> InUseVertexBuffers;
		TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters> UniformBuffer;
		
		// Unused: the shared debug index buffer is a global resource.
		TSharedPtr<FRealtimeMeshDebugLineIndexBuffer> DebugIndexBuffer;
	};

	class REALTIMEMESHCOMPONENT_API FRealtimeMeshDebugVertexFactoryShaderParameters : public FVertexFactoryShaderParameters
	{
		DECLARE_TYPE_LAYOUT(FRealtimeMeshDebugVertexFactoryShaderParameters, NonVirtual);

	public:
		void Bind(const FShaderParameterMap& ParameterMap);

		void GetElementShaderBindings(
			const FSceneInterface* Scene,
			const FSceneView* View,
			const FMeshMaterialShader* Shader,
			const EVertexInputStreamType InputStreamType,
			ERHIFeatureLevel::Type FeatureLevel,
			const FVertexFactory* VertexFactory,
			const FMeshBatchElement& BatchElement,
			FMeshDrawSingleShaderBindings& ShaderBindings,
			FVertexInputStreamArray& VertexStreams) const;

	private:
		// No loose parameters; everything goes through the uniform buffer, as in LocalVertexFactory.
	};
}