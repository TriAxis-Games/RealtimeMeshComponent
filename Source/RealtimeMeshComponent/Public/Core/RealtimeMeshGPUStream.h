// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCoreFwd.h"
#include "RealtimeMeshStreamInterface.h"
#include "RealtimeMeshDataTypes.h"
#include "RealtimeMeshKeys.h"
#include "RHIFwd.h"
#include "RHIDefinitions.h"

namespace RealtimeMesh
{
	/**
	 * GPU-only stream: format and element count are declared on the CPU, the buffer lives
	 * on the GPU. The buffer may be empty at construction and assigned via SetBuffer before
	 * the stream is sent to the proxy.
	 *
	 * Not resizable, not serializable, no GPU->CPU readback, and cannot join a linkage
	 * (BindStream only accepts FRealtimeMeshStream). Only well-known stream keys are bound
	 * by the default vertex factory.
	 */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshGPUStream final : public IRealtimeMeshStream
	{
	private:
		FRealtimeMeshStreamKey Key;
		FRealtimeMeshBufferLayout Layout;
		// Rows, not per-row elements.
		int32 ElementCount;
		EBufferUsageFlags Usage;
		FBufferRHIRef Buffer;
		// uint16: large layouts (e.g. FVector4d x 8 = 256 bytes) overflow uint8.
		uint16 Stride;

	public:
		FRealtimeMeshGPUStream(
			const FRealtimeMeshStreamKey& InKey,
			const FRealtimeMeshBufferLayout& InLayout,
			int32 InElementCount,
			FBufferRHIRef InBuffer,
			EBufferUsageFlags InUsage)
			: Key(InKey)
			, Layout(InLayout)
			, ElementCount(InElementCount)
			, Usage(InUsage)
			, Buffer(MoveTemp(InBuffer))
		{
			const FRealtimeMeshBufferMemoryLayout MemoryLayout = FRealtimeMeshBufferLayoutUtilities::GetBufferLayoutMemoryLayout(Layout);
			Stride = MemoryLayout.GetStride();
		}

		virtual ~FRealtimeMeshGPUStream() override = default;

		virtual const FRealtimeMeshStreamKey& GetStreamKey() const override { return Key; }
		virtual const FRealtimeMeshBufferLayout& GetLayout() const override { return Layout; }
		virtual int32 GetStride() const override { return Stride; }
		virtual int32 Num() const override { return ElementCount; }
		virtual bool IsCPUBacked() const override { return false; }
		virtual FResourceArrayInterface* GetCPUResourceArray() override { return nullptr; }
		virtual const FResourceArrayInterface* GetCPUResourceArray() const override { return nullptr; }

		EBufferUsageFlags GetUsage() const { return Usage; }
		const FBufferRHIRef& GetBuffer() const { return Buffer; }
		void SetBuffer(FBufferRHIRef InBuffer) { Buffer = MoveTemp(InBuffer); }
	};
}
