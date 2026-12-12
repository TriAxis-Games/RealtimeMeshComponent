// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RenderProxy/RealtimeMeshGPUBuffer.h"
#include "Data/RealtimeMeshUpdateBuilder.h"
#include "RenderProxy/RealtimeMeshBufferCreation.h"
#include "RealtimeMeshUpdateDiagnostics.h"

namespace RealtimeMesh
{
	FRealtimeMeshBufferSetStreamUpdateData::FRealtimeMeshBufferSetStreamUpdateData(FRealtimeMeshStream&& InStream, EBufferUsageFlags InUsageFlags)
		: Payload(MakeShared<const FRealtimeMeshStream>(MoveTemp(InStream)))
		, StreamKey(Payload->GetStreamKey())
		, Layout(Payload->GetLayout())
		, NumElements(Payload->Num())
		, UsageFlags(InUsageFlags)
	{
		InitialData.Owner = this;
		Diagnostics::NoteUploadPayload(this, Payload.Get(), Payload->GetResourceDataSize());
	}

	FRealtimeMeshBufferSetStreamUpdateData::FRealtimeMeshBufferSetStreamUpdateData(const FRealtimeMeshStreamKey& InStreamKey,
		const TSharedRef<const FRealtimeMeshStream>& InPayload, EBufferUsageFlags InUsageFlags)
		: Payload(InPayload)
		, StreamKey(InStreamKey)
		, Layout(InPayload->GetLayout())
		, NumElements(InPayload->Num())
		, UsageFlags(InUsageFlags)
	{
		InitialData.Owner = this;
		Diagnostics::NoteUploadPayload(this, Payload.Get(), Payload->GetResourceDataSize());
	}

	FRealtimeMeshBufferSetStreamUpdateData::FRealtimeMeshBufferSetStreamUpdateData(const FRealtimeMeshBufferSetStreamUpdateData& Other)
		: Payload(Other.Payload)
		, StreamKey(Other.StreamKey)
		, Layout(Other.Layout)
		, NumElements(Other.NumElements)
		, UsageFlags(Other.UsageFlags)
		, Buffer(Other.Buffer)
	{
		InitialData.Owner = this;
		Diagnostics::NoteUploadPayload(this, Payload.Get(), Payload.IsValid() ? Payload->GetResourceDataSize() : 0);
	}

	FRealtimeMeshBufferSetStreamUpdateData& FRealtimeMeshBufferSetStreamUpdateData::operator=(const FRealtimeMeshBufferSetStreamUpdateData& Other)
	{
		Payload = Other.Payload;
		StreamKey = Other.StreamKey;
		Layout = Other.Layout;
		NumElements = Other.NumElements;
		UsageFlags = Other.UsageFlags;
		Buffer = Other.Buffer;
		Diagnostics::NoteUploadPayload(this, Payload.Get(), Payload.IsValid() ? Payload->GetResourceDataSize() : 0);
		return *this;
	}

	FRealtimeMeshBufferSetStreamUpdateData::~FRealtimeMeshBufferSetStreamUpdateData()
	{
		Diagnostics::NoteUploadPayload(this, nullptr, 0);
	}

	void FRealtimeMeshBufferSetStreamUpdateData::ReleasePayload()
	{
		Payload.Reset();
		Diagnostics::NoteUploadPayload(this, nullptr, 0);
	}

	const void* FRealtimeMeshBufferSetStreamUpdateData::FInitialData::GetResourceData() const
	{
		return Owner->Payload.IsValid() ? Owner->Payload->GetResourceData() : nullptr;
	}

	uint32 FRealtimeMeshBufferSetStreamUpdateData::FInitialData::GetResourceDataSize() const
	{
		return Owner->Payload.IsValid() ? Owner->Payload->GetResourceDataSize() : 0;
	}

	void FRealtimeMeshBufferSetStreamUpdateData::FInitialData::Discard()
	{
		Owner->ReleasePayload();
	}

	// Vertex or index buffer for this stream, or a null buffer when it is empty.
	FBufferRHIRef FRealtimeMeshBufferSetStreamUpdateData::CreateStreamBuffer(FRHICommandListBase& RHICmdList)
	{
		const bool bIsVertexStream = GetStreamKey().IsVertexStream();
		check(bIsVertexStream || GetStreamKey().IsIndexStream());
		check(Payload.IsValid());

		FRealtimeMeshBufferCreateParams Params;
		Params.DebugName = TEXT("RealtimeMeshBuffer-Temp");
		if (Payload->Num() > 0 && Payload->GetStride() > 0)
		{
			Params.Size = Payload->GetResourceDataSize();
			Params.Stride = bIsVertexStream ? Payload->GetStride() : Payload->GetElementStride();
			Params.Usage = UsageFlags | (bIsVertexStream ? BUF_VertexBuffer : BUF_IndexBuffer) | BUF_ShaderResource;
			// Read as vertex/index data and through SRVs.
			Params.InitialState = ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask;
			Params.InitialData = &InitialData;
			Diagnostics::NoteStreamBytesUploaded(Params.Size);
		}
		return CreateRealtimeMeshBuffer(RHICmdList, Params);
	}

	void FRealtimeMeshBufferSetStreamUpdateData::CreateBufferAsyncIfPossible(FRealtimeMeshUpdateContext& UpdateContext)
	{
		// Record creation and upload on the update context's non-immediate command list so the copy
		// happens off the render thread. Requires GRHISupportsMultithreadedResources (not
		// GRHISupportsAsyncTextureCreation, which is texture-only); otherwise FinalizeInitialization
		// creates the buffer on the render thread.
		if (GRHISupportsMultithreadedResources)
		{
			Buffer = CreateStreamBuffer(UpdateContext.GetRHICmdList());
		}
	}

	void FRealtimeMeshBufferSetStreamUpdateData::FinalizeInitialization(FRHICommandListBase& RHICmdList)
	{
		if (!Buffer.IsValid())
		{
			check(Payload.IsValid() && Payload->GetResourceDataSize());
			Buffer = CreateStreamBuffer(RHICmdList);
		}
	}
}
