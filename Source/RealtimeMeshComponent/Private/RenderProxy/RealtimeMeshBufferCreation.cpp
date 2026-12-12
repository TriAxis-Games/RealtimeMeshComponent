// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RenderProxy/RealtimeMeshBufferCreation.h"
#include "Core/RealtimeMeshEngineCompat.h"
#include "Containers/ResourceArray.h"
#include "RHICommandList.h"

namespace RealtimeMesh
{
	FBufferRHIRef CreateRealtimeMeshBuffer(FRHICommandListBase& RHICmdList, const FRealtimeMeshBufferCreateParams& Params)
	{
		const bool bNull = Params.Size == 0;
		const ERHIAccess InitialState = Params.InitialState != ERHIAccess::Unknown
			? Params.InitialState
			: RHIGetDefaultResourceState(Params.Usage, Params.InitialData != nullptr);

#if RMC_ENGINE_HAS_BUFFER_CREATE_DESC
		if (bNull)
		{
			return RHICmdList.CreateBuffer(FRHIBufferCreateDesc::CreateNull(Params.DebugName));
		}

		FRHIBufferCreateDesc Desc = FRHIBufferCreateDesc::Create(Params.DebugName, Params.Size, Params.Stride, Params.Usage)
			.SetInitialState(InitialState);
		if (Params.InitialData)
		{
			Desc.SetInitActionResourceArray(Params.InitialData);
		}
		return RHICmdList.CreateBuffer(Desc);
#else
		FRHIResourceCreateInfo CreateInfo(Params.DebugName, Params.InitialData);
		CreateInfo.bWithoutNativeResource = bNull;
		return RHICmdList.CreateBuffer(Params.Size, Params.Usage, Params.Stride, InitialState, CreateInfo);
#endif
	}
}
