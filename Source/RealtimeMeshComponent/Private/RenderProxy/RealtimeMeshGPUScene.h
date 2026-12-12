// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "Core/RealtimeMeshEngineCompat.h"
#include "RenderUtils.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "VertexFactory.h"

namespace RealtimeMesh
{
	// Whether a shader compiled for Platform reads primitive data from GPUScene.
	inline bool UseGPUSceneForShaderPlatform(EShaderPlatform Platform)
	{
#if RMC_ENGINE_GPU_SCENE_ALWAYS_ON
		return true;
#elif RMC_ENGINE_USE_GPU_SCENE_BY_SHADER_PLATFORM
		return UseGPUScene(Platform);
#else
		return UseGPUScene(Platform, GetMaxSupportedFeatureLevel(Platform));
#endif
	}

	// UseGPUScene(GMaxRHIShaderPlatform, FeatureLevel) on every engine: the mobile feature level answers for the
	// mobile shader platform, any other for GMaxRHIShaderPlatform.
	inline bool UseGPUSceneForFeatureLevel(ERHIFeatureLevel::Type FeatureLevel)
	{
#if RMC_ENGINE_GPU_SCENE_ALWAYS_ON
		return true;
#elif RMC_ENGINE_USE_GPU_SCENE_BY_SHADER_PLATFORM
		return UseGPUScene(FeatureLevel == ERHIFeatureLevel::ES3_1 ? GShaderPlatformForFeatureLevel[FeatureLevel] : GMaxRHIShaderPlatform);
#else
		return UseGPUScene(GMaxRHIShaderPlatform, FeatureLevel);
#endif
	}

	// The vertex factory flag that declares GPU Scene support on every feature level, mobile included.
#if RMC_ENGINE_GPU_SCENE_ALWAYS_ON
	inline constexpr EVertexFactoryFlags VertexFactorySupportsGPUSceneFlag = EVertexFactoryFlags::SupportsGPUScene;
#else
	inline constexpr EVertexFactoryFlags VertexFactorySupportsGPUSceneFlag = EVertexFactoryFlags::SupportsPrimitiveIdStream;
#endif

	// Whether shaders of a vertex factory type compiled for Platform read primitive data from GPUScene.
	inline bool VertexFactoryTypeUsesGPUScene(const FVertexFactoryType* Type, EShaderPlatform Platform)
	{
#if RMC_ENGINE_GPU_SCENE_ALWAYS_ON
		return Type->SupportsGPUScene(GetMaxSupportedFeatureLevel(Platform));
#else
		return Type->SupportsPrimitiveIdStream() && UseGPUSceneForShaderPlatform(Platform);
#endif
	}

	// The same for a vertex factory type drawn at FeatureLevel on this machine.
	inline bool VertexFactoryTypeUsesGPUScene(const FVertexFactoryType* Type, ERHIFeatureLevel::Type FeatureLevel)
	{
#if RMC_ENGINE_GPU_SCENE_ALWAYS_ON
		return Type->SupportsGPUScene(FeatureLevel);
#else
		return Type->SupportsPrimitiveIdStream() && UseGPUSceneForFeatureLevel(FeatureLevel);
#endif
	}
}

// Adds the primitive id stream element to a vertex declaration, at the same attribute index on every feature level.
// A macro: AddPrimitiveIdStreamElement is a protected member of FVertexFactory.
#if RMC_ENGINE_GPU_SCENE_ALWAYS_ON
#define RMC_ADD_PRIMITIVE_ID_STREAM_ELEMENT(InputStreamType, Elements, AttributeIndex) AddPrimitiveIdStreamElement(InputStreamType, Elements, AttributeIndex)
#else
#define RMC_ADD_PRIMITIVE_ID_STREAM_ELEMENT(InputStreamType, Elements, AttributeIndex) AddPrimitiveIdStreamElement(InputStreamType, Elements, AttributeIndex, AttributeIndex)
#endif
