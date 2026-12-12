// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "Core/RealtimeMeshDataTypes.h"
#include "Containers/ResourceArray.h"
#include "Core/RealtimeMeshDataStream.h"
#include "Core/RealtimeMeshGPUStream.h"
#include "DataDrivenShaderPlatformInfo.h"

namespace RealtimeMesh
{
	struct FRealtimeMeshUpdateContext;
	class FRealtimeMeshGPUBuffer;
	class FRealtimeMeshVertexBuffer;
	class FRealtimeMeshIndexBuffer;

	/**
	 * One stream on its way to the render thread. Its rows are a payload it shares (with the mesh's CPU copy, when the
	 * mesh keeps one) and releases as soon as it doesn't need them: once the GPU buffer is created from them, or once
	 * an in-place write has read them.
	 */
	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshBufferSetStreamUpdateData
	{
	private:
		// Handed to the RHI as the buffer's initial data. The RHI calls Discard once it has copied the rows.
		struct FInitialData final : FResourceArrayUploadInterface
		{
			FRealtimeMeshBufferSetStreamUpdateData* Owner = nullptr;

			virtual const void* GetResourceData() const override;
			virtual uint32 GetResourceDataSize() const override;
			virtual void Discard() override;
		};

		TSharedPtr<const FRealtimeMeshStream> Payload;
		FRealtimeMeshStreamKey StreamKey;
		FRealtimeMeshBufferLayout Layout;
		int32 NumElements;
		EBufferUsageFlags UsageFlags;
		FBufferRHIRef Buffer;
		FInitialData InitialData;

		// Shared by CreateBufferAsyncIfPossible and FinalizeInitialization; the async gate stays at the call sites.
		FBufferRHIRef CreateStreamBuffer(FRHICommandListBase& RHICmdList);

	public:
		FRealtimeMeshBufferSetStreamUpdateData(FRealtimeMeshStream&& InStream, EBufferUsageFlags InUsageFlags);
		/** Uploads Payload's rows as the stream InStreamKey (which may differ from the payload's own key). */
		FRealtimeMeshBufferSetStreamUpdateData(const FRealtimeMeshStreamKey& InStreamKey, const TSharedRef<const FRealtimeMeshStream>& InPayload, EBufferUsageFlags InUsageFlags);
		/** A copy shares the payload. */
		FRealtimeMeshBufferSetStreamUpdateData(const FRealtimeMeshBufferSetStreamUpdateData& Other);
		FRealtimeMeshBufferSetStreamUpdateData& operator=(const FRealtimeMeshBufferSetStreamUpdateData& Other);
		~FRealtimeMeshBufferSetStreamUpdateData();

		/** The rows; null once released. */
		const FResourceArrayInterface* GetResource() const { return Payload.Get(); }
		FRealtimeMeshBufferLayout GetBufferLayout() const { return Layout; }
		FRealtimeMeshStreamKey GetStreamKey() const { return StreamKey; }
		int32 GetNumElements() const { return NumElements; }
		EBufferUsageFlags GetUsageFlags() const { return UsageFlags; }
		FBufferRHIRef& GetBuffer() { return Buffer; }

		void CreateBufferAsyncIfPossible(FRealtimeMeshUpdateContext& UpdateContext);

		void FinalizeInitialization(FRHICommandListBase& RHICmdList);

		/** Drops the rows. For a caller that has read them (an in-place write). */
		void ReleasePayload();
	};



	using FRealtimeMeshBufferSetStreamUpdateDataRef = TSharedRef<FRealtimeMeshBufferSetStreamUpdateData>;

	using FRealtimeMeshSectionGroupStreamUpdateData UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetStreamUpdateData.") = FRealtimeMeshBufferSetStreamUpdateData;
	using FRealtimeMeshSectionGroupStreamUpdateDataRef UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetStreamUpdateDataRef.") = FRealtimeMeshBufferSetStreamUpdateDataRef;

	class REALTIMEMESHCOMPONENT_API FRealtimeMeshGPUBuffer
	{
	protected:
		FRealtimeMeshBufferLayout BufferLayout;
		FRealtimeMeshElementTypeDetails ElementDetails;
		FRealtimeMeshBufferMemoryLayout MemoryLayout;
		uint32 BufferNum;
		EBufferUsageFlags UsageFlags;

#if WITH_EDITOR
		FString BufferName;
#endif

	public:
		FRealtimeMeshGPUBuffer(const TCHAR* InBufferName, const FRealtimeMeshBufferLayout& InBufferLayout)
			: BufferLayout(InBufferLayout)
			, ElementDetails(FRealtimeMeshBufferLayoutUtilities::GetElementTypeDetails(InBufferLayout.GetElementType()))
			, MemoryLayout(FRealtimeMeshBufferLayoutUtilities::GetBufferLayoutMemoryLayout(InBufferLayout))
			, BufferNum(0)
			, UsageFlags(BUF_Static | BUF_ShaderResource)
#if WITH_EDITOR
			, BufferName(InBufferName)
#endif
		{
		}

		virtual ~FRealtimeMeshGPUBuffer() = default;

		FORCEINLINE FString GetBufferName() const
		{
#if WITH_EDITOR
			return BufferName;
#else
			return FString();
#endif
		}

		virtual ERealtimeMeshStreamType GetStreamType() const = 0;
		virtual void InitializeResources(FRHICommandListBase& RHICmdList, const FRealtimeMeshBufferSetStreamUpdateDataRef& UpdateData) = 0;

		// Non-null only for compute-writable (BUF_UnorderedAccess) buffers.
		virtual FRHIUnorderedAccessView* GetUAV() const { return nullptr; }
		FORCEINLINE bool IsComputeWritable() const { return EnumHasAnyFlags(UsageFlags, EBufferUsageFlags::UnorderedAccess); }

		FORCEINLINE EBufferUsageFlags GetUsageFlags() const { return UsageFlags; }

		// e.g. to import into an RDG graph. Null until initialized.
		virtual FBufferRHIRef GetRHIBufferRef() const { return nullptr; }

		// Adopt a caller-provided GPU buffer (no CPU upload). Only vertex and index buffers support this.
		virtual void InitializeResourcesFromGPUStream(FRHICommandListBase& RHICmdList, const FRealtimeMeshGPUStream& Stream)
		{
			checkf(false, TEXT("GPU buffer subclass %s does not support direct FRealtimeMeshGPUStream registration"), *GetBufferName());
		}

		UE_DEPRECATED(5.8, "Never called: a GPU buffer is released by its owner's deleter when the last version holding it goes.")
		virtual void ReleaseUnderlyingResource() { }
		virtual bool IsResourceInitialized() const = 0;

		FORCEINLINE const FRealtimeMeshBufferLayout& GetBufferLayout() const { return BufferLayout; }
		FORCEINLINE EPixelFormat GetElementFormat() const { return ElementDetails.GetPixelFormat(); }
		FORCEINLINE int32 GetElementStride() const { return GPixelFormats[GetElementFormat()].BlockBytes; }
		FORCEINLINE uint32 GetStride() const { return MemoryLayout.GetStride(); }
		FORCEINLINE int32 Num() const { return BufferNum; }

		FORCEINLINE int32 NumElements() const { return BufferLayout.GetNumElements(); }


		UE_DEPRECATED(5.8, "Unused: updates aren't batched by this count.")
		static constexpr int32 RHIUpdateBatchSize = 16;

		UE_DEPRECATED(5.8, "Unused: use CanUpdateInPlace, which also checks the layout and range.")
		bool SupportsInPlaceUpdate() const { return EnumHasAnyFlags(UsageFlags, EBufferUsageFlags::KeepCPUAccessible); }

		// Whether [ElementOffset, ElementOffset + NumElements) can be overwritten in place right now.
		virtual bool CanUpdateInPlace(const FRealtimeMeshBufferLayout& InLayout, int32 ElementOffset, int32 NumElements) const { return false; }

		// SrcData points at element 0 of the source stream, not at ElementOffset. On false the caller
		// falls back to a reallocating update.
		virtual bool UpdateInPlace(FRHICommandListBase& RHICmdList, const void* SrcData, int32 ElementOffset, int32 NumElements) { return false; }

	protected:
		// Typed UAV in the element format for compute-writable buffers.
		void CreateComputeUAV(FRHICommandListBase& RHICmdList, const FBufferRHIRef& BufferRHI, FUnorderedAccessViewRHIRef& OutUAV)
		{
			if (!BufferRHI || !EnumHasAnyFlags(UsageFlags, EBufferUsageFlags::UnorderedAccess))
			{
				return;
			}
			OutUAV = RHICmdList.CreateUnorderedAccessView(BufferRHI,
				FRHIViewDesc::CreateBufferUAV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(GetElementFormat()));
		}
	};

	class REALTIMEMESHCOMPONENT_API FRealtimeMeshVertexBuffer : public FRealtimeMeshGPUBuffer, public FVertexBufferWithSRV
	{
	public:
		FRealtimeMeshVertexBuffer(const FRealtimeMeshBufferLayout& InBufferLayout) : FRealtimeMeshGPUBuffer(TEXT("RealtimeMesh-VertexBuffer"), InBufferLayout)
		{
		}

		virtual FString GetFriendlyName() const override { return GetBufferName(); }

		virtual ERealtimeMeshStreamType GetStreamType() const override { return ERealtimeMeshStreamType::Vertex; }

		virtual void InitializeResources(FRHICommandListBase& RHICmdList, const FRealtimeMeshBufferSetStreamUpdateDataRef& UpdateData) override
		{
			InitResource(RHICmdList);
			InitializeResourcesCommon(RHICmdList, UpdateData->GetBufferLayout(), UpdateData->GetNumElements(), UpdateData->GetUsageFlags(),
				UpdateData->GetStreamKey(), UpdateData->GetBuffer());
		}

		virtual void InitializeResourcesFromGPUStream(FRHICommandListBase& RHICmdList, const FRealtimeMeshGPUStream& Stream) override
		{
			InitResource(RHICmdList);
			InitializeResourcesCommon(RHICmdList, Stream.GetLayout(), Stream.Num(), Stream.GetUsage(),
				Stream.GetStreamKey(), Stream.GetBuffer());
		}

		virtual FRHIUnorderedAccessView* GetUAV() const override { return UnorderedAccessViewRHI; }
		virtual FBufferRHIRef GetRHIBufferRef() const override { return VertexBufferRHI; }

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		virtual void ReleaseUnderlyingResource() override { ReleaseResource(); }
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		virtual bool IsResourceInitialized() const override { return IsInitialized(); }

		virtual bool CanUpdateInPlace(const FRealtimeMeshBufferLayout& InLayout, int32 ElementOffset, int32 NumElements) const override
		{
			if (!EnumHasAnyFlags(UsageFlags, EBufferUsageFlags::KeepCPUAccessible) || !IsInitialized() || !VertexBufferRHI.IsValid())
			{
				return false;
			}
			if (BufferLayout != InLayout)
			{
				return false;
			}
			const uint32 Stride = GetStride();
			// int64 avoids a signed/unsigned compare (MSVC C4018) and int32 overflow of the sum.
			if (Stride == 0 || ElementOffset < 0 || NumElements <= 0 ||
				static_cast<int64>(ElementOffset) + NumElements > static_cast<int64>(BufferNum))
			{
				return false;
			}
			return (static_cast<uint64>(ElementOffset) + NumElements) * Stride <= VertexBufferRHI->GetSize();
		}

		virtual bool UpdateInPlace(FRHICommandListBase& RHICmdList, const void* SrcData, int32 ElementOffset, int32 NumElements) override
		{
			if (!SrcData || !CanUpdateInPlace(BufferLayout, ElementOffset, NumElements))
			{
				return false;
			}
			const uint32 Stride = GetStride();
			const uint32 ByteOffset = static_cast<uint32>(ElementOffset) * Stride;
			const uint32 ByteSize = static_cast<uint32>(NumElements) * Stride;
			if (void* Dst = RHICmdList.LockBuffer(VertexBufferRHI, ByteOffset, ByteSize, RLM_WriteOnly))
			{
				FMemory::Memcpy(Dst, static_cast<const uint8*>(SrcData) + ByteOffset, ByteSize);
				RHICmdList.UnlockBuffer(VertexBufferRHI);
				return true;
			}
			return false;
		}

		FORCEINLINE EVertexElementType GetVertexType() const { return ElementDetails.GetVertexType(); }

	private:
		void InitializeResourcesCommon(FRHICommandListBase& RHICmdList, const FRealtimeMeshBufferLayout& InLayout, int32 InNum,
			EBufferUsageFlags InUsage, const FRealtimeMeshStreamKey& InKey, const FBufferRHIRef& InBuffer)
		{
			check(BufferLayout == InLayout);
			BufferNum = InNum;
			UsageFlags = InUsage;

#if WITH_EDITOR
			BufferName = InKey.GetName().ToString();
#endif

			check(BufferLayout.IsValid());
			check(GetStride() > 0);

			VertexBufferRHI = InBuffer;

			if (VertexBufferRHI && RHISupportsManualVertexFetch(GMaxRHIShaderPlatform))
			{
				ShaderResourceViewRHI = RHICmdList.CreateShaderResourceView(FShaderResourceViewInitializer(VertexBufferRHI, GetElementFormat()));
			}

			CreateComputeUAV(RHICmdList, VertexBufferRHI, UnorderedAccessViewRHI);
		}

	public:
		virtual void InitRHI(FRHICommandListBase& RHICmdList) override
		{
		}

		virtual void ReleaseRHI() override
		{
			FVertexBufferWithSRV::ReleaseRHI();
			BufferLayout = FRealtimeMeshBufferLayout::Invalid;
			BufferNum = 0;
			UsageFlags = BUF_None;
		}
	};

	class REALTIMEMESHCOMPONENT_API FRealtimeMeshIndexBuffer : public FRealtimeMeshGPUBuffer, public FIndexBuffer
	{
	private:
		// FIndexBuffer has no UAV member of its own; compute-writable index buffers keep theirs here.
		FUnorderedAccessViewRHIRef UnorderedAccessViewRHI;

	public:
		FRealtimeMeshIndexBuffer(const FRealtimeMeshBufferLayout& InBufferLayout) : FRealtimeMeshGPUBuffer(TEXT("RealtimeMesh-IndexBuffer"), InBufferLayout)
		{
		}

		virtual FString GetFriendlyName() const override { return GetBufferName(); }

		virtual ERealtimeMeshStreamType GetStreamType() const override { return ERealtimeMeshStreamType::Index; }

		virtual void InitializeResources(FRHICommandListBase& RHICmdList, const FRealtimeMeshBufferSetStreamUpdateDataRef& UpdateData) override
		{
			InitResource(RHICmdList);
			InitializeResourcesCommon(RHICmdList, UpdateData->GetBufferLayout(), UpdateData->GetNumElements(), UpdateData->GetUsageFlags(),
				UpdateData->GetStreamKey(), UpdateData->GetBuffer());
		}

		virtual void InitializeResourcesFromGPUStream(FRHICommandListBase& RHICmdList, const FRealtimeMeshGPUStream& Stream) override
		{
			InitResource(RHICmdList);
			InitializeResourcesCommon(RHICmdList, Stream.GetLayout(), Stream.Num(), Stream.GetUsage(),
				Stream.GetStreamKey(), Stream.GetBuffer());
		}

		virtual FRHIUnorderedAccessView* GetUAV() const override { return UnorderedAccessViewRHI; }
		virtual FBufferRHIRef GetRHIBufferRef() const override { return IndexBufferRHI; }

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		virtual void ReleaseUnderlyingResource() override { ReleaseResource(); }
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		virtual bool IsResourceInitialized() const override { return IsInitialized(); }

		virtual void InitRHI(FRHICommandListBase& RHICmdList) override
		{
		}

		virtual void ReleaseRHI() override
		{
			UnorderedAccessViewRHI.SafeRelease();
			FIndexBuffer::ReleaseRHI();
			BufferLayout = FRealtimeMeshBufferLayout::Invalid;
			BufferNum = 0;
			UsageFlags = BUF_None;
		}

	private:
		void InitializeResourcesCommon(FRHICommandListBase& RHICmdList, const FRealtimeMeshBufferLayout& InLayout, int32 InNum,
			EBufferUsageFlags InUsage, const FRealtimeMeshStreamKey& InKey, const FBufferRHIRef& InBuffer)
		{
			check(BufferLayout == InLayout);
			BufferNum = InNum;
			UsageFlags = InUsage;

#if WITH_EDITOR
			BufferName = InKey.GetName().ToString();
#endif

			check(BufferLayout.IsValid());
			check(GetStride() > 0);

			// Count indices, not elements (an element may hold 3 indices).
			BufferNum *= BufferLayout.GetNumElements();
			IndexBufferRHI = InBuffer;

			CreateComputeUAV(RHICmdList, IndexBufferRHI, UnorderedAccessViewRHI);
		}
	};
}
