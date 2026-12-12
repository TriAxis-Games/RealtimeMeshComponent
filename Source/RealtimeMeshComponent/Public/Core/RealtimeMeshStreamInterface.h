// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCoreFwd.h"
#include "RealtimeMeshDataTypes.h"
#include "RealtimeMeshKeys.h"

class FResourceArrayInterface;

namespace RealtimeMesh
{
	/**
	 * Abstract base for stream-like resources:
	 *   - FRealtimeMeshStream: CPU-backed, resizable, serializable, can join a linkage.
	 *   - FRealtimeMeshGPUStream: GPU-only buffer; none of the above.
	 *
	 * The default vertex factory only consumes the well-known keys (Position, Tangents,
	 * TexCoords, Color, indices); custom keys are uploaded but not bound.
	 */
	class REALTIMEMESHCOMPONENT_API IRealtimeMeshStream
	{
	public:
		virtual ~IRealtimeMeshStream() = default;

		virtual const FRealtimeMeshStreamKey& GetStreamKey() const = 0;
		virtual const FRealtimeMeshBufferLayout& GetLayout() const = 0;
		virtual int32 GetStride() const = 0;
		virtual int32 Num() const = 0;

		// Check before downcasting to FRealtimeMeshStream for CPU byte access, resize or serialization.
		virtual bool IsCPUBacked() const = 0;

		// CPU streams return themselves for RHI upload; GPU streams return nullptr.
		virtual FResourceArrayInterface* GetCPUResourceArray() = 0;
		virtual const FResourceArrayInterface* GetCPUResourceArray() const = 0;
	};
}
