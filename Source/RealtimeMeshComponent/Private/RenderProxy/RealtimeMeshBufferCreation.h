// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RHIResources.h"

class FRHICommandListBase;
struct FResourceArrayUploadInterface;

namespace RealtimeMesh
{
	struct FRealtimeMeshBufferCreateParams
	{
		// Must outlive the call; pass a literal.
		const TCHAR* DebugName = TEXT("RealtimeMeshBuffer");
		// 0 makes a null buffer (no native resource).
		uint32 Size = 0;
		uint32 Stride = 0;
		EBufferUsageFlags Usage = EBufferUsageFlags::None;
		// Unknown picks the engine default for Usage.
		ERHIAccess InitialState = ERHIAccess::Unknown;
		// Uploaded at creation when set.
		FResourceArrayUploadInterface* InitialData = nullptr;
	};

	// Creates an RHI buffer the same way on every supported engine (FRHIBufferCreateDesc where the engine has it,
	// FRHIResourceCreateInfo otherwise).
	FBufferRHIRef CreateRealtimeMeshBuffer(FRHICommandListBase& RHICmdList, const FRealtimeMeshBufferCreateParams& Params);
}
