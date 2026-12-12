// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshStreamRange.h"
#include "RealtimeMeshDataTypes.h"
#include "RealtimeMeshDataConversion.h"
#include "RealtimeMeshStreamInterface.h"
#include "Containers/StridedView.h"
#include "Templates/MakeUnsigned.h"

#include <atomic>


struct FRealtimeMeshStreamKey;

// Counts what mesh updates cost (stream copies, scene proxy recreations, publishes) for profiling and tests.
#ifndef RMC_UPDATE_DIAGNOSTICS
#define RMC_UPDATE_DIAGNOSTICS !UE_BUILD_SHIPPING
#endif

namespace RealtimeMesh
{
	class FRealtimeMeshGPUBuffer;

#if RMC_UPDATE_DIAGNOSTICS
	namespace Diagnostics
	{
		// Adds a whole-stream copy to the update counters when it happens on the game thread.
		REALTIMEMESHCOMPONENT_API void NoteStreamCopy(int64 NumBytes);
	}
#endif

	// The depth-only streams are kept as data: a stream with one of their keys is stored and serialized like any other,
	// and nothing draws it.
	#define RMC_DEPTH_ONLY_DEPRECATION_MESSAGE "Depth-only triangles are not used for rendering: a stream with this key is only stored and serialized."

	struct FRealtimeMeshStreams
	{
		inline static const FName PositionStreamName = FName(TEXT("Position"));
		// Last frame's positions (same layout as Position). When present the proxy emits motion vectors,
		// so deforming meshes are correct under TAA/TSR.
		inline static const FName PositionPrevStreamName = FName(TEXT("PositionPrev"));
		inline static const FName TangentsStreamName = FName(TEXT("Tangents"));
		inline static const FName TexCoordsStreamName = FName(TEXT("TexCoords"));
		inline static const FName ColorStreamName = FName(TEXT("Color"));

		inline static const FName TrianglesStreamName = FName(TEXT("Triangles"));
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		inline static const FName DepthOnlyTrianglesStreamName = FName(TEXT("DepthOnlyTriangles"));
		inline static const FName ReversedTrianglesStreamName = FName(TEXT("ReversedTriangles"));
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		inline static const FName ReversedDepthOnlyTrianglesStreamName = FName(TEXT("ReversedDepthOnlyTriangles"));

		inline static const FName PolyGroupStreamName = FName(TEXT("PolyGroups"));
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		inline static const FName DepthOnlyPolyGroupStreamName = FName(TEXT("DepthOnlyPolyGroups"));
		
		inline static const FName PolyGroupSegmentsStreamName = FName(TEXT("PolyGroupSegments"));
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		inline static const FName DepthOnlyPolyGroupSegmentsStreamName = FName(TEXT("DepthOnlyPolyGroupSegments"));
		
		inline static const FRealtimeMeshStreamKey Position = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Vertex, PositionStreamName);
		inline static const FRealtimeMeshStreamKey PositionPrev = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Vertex, PositionPrevStreamName);
		inline static const FRealtimeMeshStreamKey Tangents = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Vertex, TangentsStreamName);
		inline static const FRealtimeMeshStreamKey TexCoords = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Vertex, TexCoordsStreamName);
		inline static const FRealtimeMeshStreamKey Color = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Vertex, ColorStreamName);

		inline static const FRealtimeMeshStreamKey Triangles = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Index, TrianglesStreamName);
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		inline static const FRealtimeMeshStreamKey DepthOnlyTriangles = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Index, DepthOnlyTrianglesStreamName);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		inline static const FRealtimeMeshStreamKey ReversedTriangles = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Index, ReversedTrianglesStreamName);
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		inline static const FRealtimeMeshStreamKey ReversedDepthOnlyTriangles = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Index, ReversedDepthOnlyTrianglesStreamName);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		
		inline static const FRealtimeMeshStreamKey PolyGroups = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Index, PolyGroupStreamName);
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		inline static const FRealtimeMeshStreamKey DepthOnlyPolyGroups = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Index, DepthOnlyPolyGroupStreamName);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		
		inline static const FRealtimeMeshStreamKey PolyGroupSegments = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Index, PolyGroupSegmentsStreamName);
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		inline static const FRealtimeMeshStreamKey DepthOnlyPolyGroupSegments = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Index, DepthOnlyPolyGroupSegmentsStreamName);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	};
	
	struct FRealtimeMeshStream;

	// Converts one row, using the cheaper single-element path when NumElements is 1.
	FORCEINLINE void ConvertElementRow(const FRealtimeMeshElementConverters& Converter, const void* Source, void* Destination, int32 NumElements)
	{
		if (NumElements > 1)
		{
			Converter.ConvertContiguousArray(Source, Destination, NumElements);
		}
		else
		{
			Converter.ConvertSingleElement(Source, Destination);
		}
	}

	// Converts one row value. The value's bytes have no alignment guarantee and converters read and
	// write through typed references, so the conversion runs on aligned copies.
	inline void ConvertRowValue(const FRealtimeMeshElementConverterHandle& Converter, const void* Source, int32 SourceBytes, void* Destination, int32 DestinationBytes, int32 NumElements)
	{
		constexpr int32 MaxRowBytes = 256;
		check(SourceBytes <= MaxRowBytes && DestinationBytes <= MaxRowBytes);
		alignas(32) uint8 SourceRow[MaxRowBytes];
		alignas(32) uint8 DestinationRow[MaxRowBytes];
		FMemory::Memcpy(SourceRow, Source, SourceBytes);
		if (NumElements > 1)
		{
			Converter.ConvertContiguousArray(SourceRow, DestinationRow, NumElements);
		}
		else
		{
			Converter.ConvertSingleElement(SourceRow, DestinationRow);
		}
		FMemory::Memcpy(Destination, DestinationRow, DestinationBytes);
	}

	struct FRealtimeMeshStreamDefaultRowValue
	{
	private:
		const FRealtimeMeshBufferLayout Layout;
		const TArray<uint8, TInlineAllocator<64>> Data;

	public:
		FRealtimeMeshStreamDefaultRowValue() : Layout(FRealtimeMeshBufferLayout::Invalid) { }
		FRealtimeMeshStreamDefaultRowValue(const FRealtimeMeshBufferLayout& InLayout, const TArray<uint8, TInlineAllocator<64>>& InData)
			: Layout(InLayout)
			, Data(InData)
		{
		}
		FRealtimeMeshStreamDefaultRowValue(const FRealtimeMeshBufferLayout& InLayout, TArray<uint8, TInlineAllocator<64>>&& InData)
			: Layout(InLayout)
			, Data(MoveTemp(InData))
		{
		}

		template<typename ValueType>
		static FRealtimeMeshStreamDefaultRowValue Create(const ValueType& Value, const FRealtimeMeshBufferLayout& FinalLayout = FRealtimeMeshBufferLayout::Invalid)
		{
			const auto SourceLayout = GetRealtimeMeshBufferLayout<ValueType>();

			// Sized from the CPU row stride: GPU element details don't exist for every type (e.g. doubles).
			if (FinalLayout == FRealtimeMeshBufferLayout::Invalid || FinalLayout == SourceLayout)
			{
				const uint8* SourceData = reinterpret_cast<const uint8*>(&Value);
				TArray<uint8, TInlineAllocator<64>> DataCopy(SourceData, GetRowStride(SourceLayout));
				return FRealtimeMeshStreamDefaultRowValue(SourceLayout, MoveTemp(DataCopy));
			}
			
			const FRealtimeMeshElementType FromType = SourceLayout.GetElementType();
			const FRealtimeMeshElementType ToType = FinalLayout.GetElementType();
			const bool bSameNumElements = FinalLayout.GetNumElements() == SourceLayout.GetNumElements();

			const FRealtimeMeshElementConverterHandle Converter = FRealtimeMeshTypeConversionUtilities::FindTypeConverter(FromType, ToType);
			check(Converter.IsValid() && bSameNumElements);
						
			TArray<uint8, TInlineAllocator<64>> ConvertedData;
			ConvertedData.SetNumUninitialized(GetRowStride(FinalLayout));
			ConvertRowValue(Converter, &Value, sizeof(ValueType), ConvertedData.GetData(), ConvertedData.Num(), SourceLayout.GetNumElements());

			return FRealtimeMeshStreamDefaultRowValue(FinalLayout, MoveTemp(ConvertedData));
		}

		bool HasData() const { return Layout.IsValid() && Data.Num() > 0; }
		const FRealtimeMeshBufferLayout& GetLayout() const { return Layout; }
		const TArray<uint8, TInlineAllocator<64>>& GetData() const { return Data; }
		const uint8* GetDataPtr() const { return Data.GetData(); }

	private:
		static int32 GetRowStride(const FRealtimeMeshBufferLayout& InLayout)
		{
			return FRealtimeMeshBufferLayoutUtilities::GetElementStride(InLayout.GetElementType()) * InLayout.GetNumElements();
		}
	};

	// What one row of a well-known stream holds.
	enum class ERealtimeMeshStreamRowDomain : uint8
	{
		// One vertex.
		Vertex,
		// One triangle.
		Triangle,
		// Triangle indices: three per row (a triangle), or one per row (three rows make a triangle).
		TriangleIndices,
	};

	/**
	 * Which layouts are valid for a well-known stream (FRealtimeMeshStreams), and how it is stored.
	 * A layout is valid when its element count is in range and its element type is native (stored
	 * as given) or converts to the canonical type (stored as that). The builders, the Simple
	 * contract and the GPU upload all follow this table.
	 */
	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshStreamSchema
	{
		const FRealtimeMeshStreamKey Key;
		const FRealtimeMeshElementType CanonicalType;
		// Types the stream is stored in as given; the GPU can bind them directly.
		const TArray<FRealtimeMeshElementType, TInlineAllocator<4>> NativeTypes;
		const int32 MinElements;
		const int32 MaxElements;
		const ERealtimeMeshStreamRowDomain Domain;
		const bool bBoundOnGPU;
		// Value of the rows a builder adds, in its own layout. No data means zero-filled rows.
		const FRealtimeMeshStreamDefaultRowValue DefaultRow;

		FRealtimeMeshStreamSchema(const FRealtimeMeshStreamKey& InKey, const FRealtimeMeshElementType& InCanonicalType,
			std::initializer_list<FRealtimeMeshElementType> InNativeTypes, int32 InMinElements, int32 InMaxElements,
			ERealtimeMeshStreamRowDomain InDomain, bool bInBoundOnGPU, const FRealtimeMeshStreamDefaultRowValue& InDefaultRow = FRealtimeMeshStreamDefaultRowValue());

		bool IsNativeType(const FRealtimeMeshElementType& ElementType) const;
		bool AcceptsElementType(const FRealtimeMeshElementType& ElementType) const;
		bool AcceptsElementCount(int32 NumElements) const;
		bool AcceptsLayout(const FRealtimeMeshBufferLayout& Layout) const;

		// The layout a valid layout is stored in: unchanged when its type is native, otherwise the
		// canonical type with the same element count.
		FRealtimeMeshBufferLayout GetStorageLayout(const FRealtimeMeshBufferLayout& Layout) const;

		// The default row converted to Layout.
		FRealtimeMeshStreamDefaultRowValue GetDefaultRowValue(const FRealtimeMeshBufferLayout& Layout) const;

		// Whether the GPU can draw from a stream of this key stored in ElementType. Always true for
		// a stream the GPU doesn't bind.
		bool IsDrawable(const FRealtimeMeshElementType& ElementType) const;

		// Logs a warning, once per key and element type, when IsDrawable is false for Layout.
		void WarnIfNotDrawable(const FRealtimeMeshBufferLayout& Layout) const;

		// Null for a key that isn't in the table.
		static const FRealtimeMeshStreamSchema* Find(const FRealtimeMeshStreamKey& Key);
		static const FRealtimeMeshStreamSchema& FindChecked(const FRealtimeMeshStreamKey& Key);
		static TConstArrayView<FRealtimeMeshStreamSchema> GetAll();

		// Lays a triangle index stream with one index per row out as three per row; the bytes don't
		// change. Returns false, leaving the stream alone, when it isn't whole triangles in either shape.
		static bool NormalizeTriangleIndices(FRealtimeMeshStream& Stream);
	};


	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshStreamLinkage
	{
	public:
		struct FStreamLinkageInfo
		{
			FRealtimeMeshStream* const Stream;
			const FRealtimeMeshStreamDefaultRowValue DefaultRowValue;

			FStreamLinkageInfo(FRealtimeMeshStream* InStream, const FRealtimeMeshStreamDefaultRowValue& InDefaultRowValue)
				: Stream(InStream)
				, DefaultRowValue(InDefaultRowValue)
			{
				check(Stream);
			}
		};
	private:		
		TArray<FStreamLinkageInfo> LinkedStreams;

		void HandleStreamRemoved(FRealtimeMeshStream* Stream);
		// Converts the stream's default row value to its new layout.
		void HandleLayoutChanged(FRealtimeMeshStream* Stream);
		// Resizes an unattached stream to the other linked streams' rows and capacity, filling new
		// rows with DefaultValue. Extra rows are dropped with a warning.
		void ConformStream(FRealtimeMeshStream* Stream, const FRealtimeMeshStreamDefaultRowValue& DefaultValue);
		const FRealtimeMeshStreamDefaultRowValue* FindDefaultRowValue(const FRealtimeMeshStream* Stream) const;

#if DO_CHECK
		void CheckStreams();
#else
		FORCEINLINE void CheckStreams() {}
#endif

		friend struct FRealtimeMeshStream;
	public:
		FRealtimeMeshStreamLinkage() = default;
		FRealtimeMeshStreamLinkage(FRealtimeMeshStreamLinkage&&) = delete;
		FRealtimeMeshStreamLinkage(const FRealtimeMeshStreamLinkage&) = delete;
		FRealtimeMeshStreamLinkage& operator=(FRealtimeMeshStreamLinkage&&) = delete;
		FRealtimeMeshStreamLinkage& operator=(const FRealtimeMeshStreamLinkage&) = delete;
		~FRealtimeMeshStreamLinkage();

		int32 NumStreams() const { return LinkedStreams.Num(); }

		bool ContainsStream(const FRealtimeMeshStream* Stream) const;
		bool ContainsStream(const FRealtimeMeshStream& Stream) const;
		
		// The stream takes the linkage's row count: missing rows get DefaultValue, and a longer stream
		// is truncated (with a warning).
		void BindStream(FRealtimeMeshStream* Stream, const FRealtimeMeshStreamDefaultRowValue& DefaultValue);
		void BindStream(FRealtimeMeshStream& Stream, const FRealtimeMeshStreamDefaultRowValue& DefaultValue);

		void RemoveStream(const FRealtimeMeshStream* Stream);
		void RemoveStream(const FRealtimeMeshStream& Stream);

		void ForEachStream(const TFunctionRef<void(FRealtimeMeshStream&, const FRealtimeMeshStreamDefaultRowValue&)>& Func)
		{
			for (auto It = LinkedStreams.CreateConstIterator(); It; ++It)
			{
				check(It->Stream);
				Func(*It->Stream, It->DefaultRowValue);
			}
		}

		// Batch row API: resizes every linked stream in one pass. Resizing one member directly
		// (AddUninitialized, Reserve, Empty, RemoveAt, ...) resizes the others the same way.

		// Returns the first new row index. New rows are uninitialized; the caller must write them.
		int32 AddRowsUninitialized(int32 NumRows);

		// Fills new rows with each stream's default row value (set at BindStream), not necessarily zero.
		int32 AddRowsDefaulted(int32 NumRows);

		UE_DEPRECATED(5.8, "Renamed to AddRowsDefaulted: new rows take each stream's default row, not zero.")
		int32 AddRowsZeroed(int32 NumRows) { return AddRowsDefaulted(NumRows); }

		// Grows (with defaults) or shrinks to NewNum rows. Returns the previous row count.
		int32 SetNumRows(int32 NewNum);

		void RemoveRows(int32 StartIdx, int32 Count, bool bAllowShrinking = true);

		// Reserves capacity only; does not change the row count.
		void ReserveRows(int32 NumRows);

		// Returns 0 when no streams are bound.
		int32 GetNumRows() const;

	private:
		// Every resize of a linked stream goes through these, so all members keep one row count and
		// one capacity, and rows a member gains hold its default.

		// Resizes every member's allocation to exactly NewCapacityRows.
		void ResizeAllStreamAllocations(int32 NewCapacityRows);
		// Sets every member's row count. When bFillNewRows, rows a member gains hold its default,
		// except in Unfilled, which the caller writes.
		void SetAllStreamsNum(int32 NewNum, bool bFillNewRows, const FRealtimeMeshStream* Unfilled = nullptr);
		// Adds NumRows to every member, growing capacity by SlackSource's slack policy. Returns the first new row.
		int32 GrowRows(int32 NumRows, const FRealtimeMeshStream& SlackSource, bool bFillNewRows, const FRealtimeMeshStream* Unfilled);
		// The other members take Source's capacity and row count.
		void MatchStream(const FRealtimeMeshStream& Source);
	};
	
	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshStream final : public FResourceArrayInterface, public IRealtimeMeshStream
	{
		using AllocatorType = TSizedHeapAllocator<32>;
		using SizeType = AllocatorType::SizeType;

	private:
		using ElementAllocatorType = AllocatorType::ForAnyElementType;
		using USizeType = TMakeUnsigned<SizeType>::Type;

		FRealtimeMeshBufferLayout Layout;

		ElementAllocatorType Allocator;
		SizeType ArrayNum;
		SizeType ArrayMax;
		FRealtimeMeshStreamLinkage* Linkage;
		
		FRealtimeMeshStreamKey StreamKey;

		// ElementStride * NumElements. uint16: large layouts (e.g. FVector4d x 8 = 256 bytes) overflow uint8.
		uint16 Stride;
		uint8 ElementStride;
		uint8 Alignment;

		FORCEINLINE void CacheStrides()
		{
			ElementStride = FRealtimeMeshBufferLayoutUtilities::GetElementStride(Layout.GetElementType());
			Alignment = FRealtimeMeshBufferLayoutUtilities::GetElementAlignment(Layout.GetElementType());
			Stride = static_cast<uint16>(ElementStride) * Layout.GetNumElements();
		}
	public:
		FRealtimeMeshStream()
			: Layout(FRealtimeMeshBufferLayout::Invalid)
			, ArrayNum(0)
			, ArrayMax(Allocator.GetInitialCapacity())
			, Linkage(nullptr)
			, StreamKey(ERealtimeMeshStreamType::Unknown, NAME_None)
		{
			CacheStrides();
		}
		
		FRealtimeMeshStream(const FRealtimeMeshStreamKey& InStreamKey, const FRealtimeMeshBufferLayout& InLayout)
			: Layout(InLayout)
			, ArrayNum(0)
			, ArrayMax(Allocator.GetInitialCapacity())
			, Linkage(nullptr)
			, StreamKey(InStreamKey)
		{
			CacheStrides();
		}

		explicit FRealtimeMeshStream(const FRealtimeMeshStream& Other) noexcept
			: Layout(Other.Layout)
			, ArrayNum(0)
			, ArrayMax(Allocator.GetInitialCapacity())
			, Linkage(nullptr)
			, StreamKey(Other.StreamKey)
		{
			CacheStrides();
			
			ResizeAllocation(Other.Num());
			ArrayNum = Other.Num();
			FMemory::Memcpy(Allocator.GetAllocation(), Other.Allocator.GetAllocation(), Other.Num() * GetStride());
#if RMC_UPDATE_DIAGNOSTICS
			Diagnostics::NoteStreamCopy(static_cast<int64>(Other.Num()) * GetStride());
#endif
		}
		
		// A moved-from stream is left empty, unlinked, and with no key or layout (as if default constructed).
		explicit FRealtimeMeshStream(FRealtimeMeshStream&& Other) noexcept
			: Layout(Other.Layout)
			, ArrayNum(Other.ArrayNum)
			, ArrayMax(Other.ArrayMax)
			, Linkage(nullptr)
			, StreamKey(Other.StreamKey)
		{
			CacheStrides();
			
			Other.UnLink();
			Allocator.MoveToEmpty(Other.Allocator);
			Other.ResetToDefault();
		}

		virtual ~FRealtimeMeshStream() override
		{
			UnLink();
		}

		static FRealtimeMeshStream Create(const FRealtimeMeshStreamKey& InStreamKey, const FRealtimeMeshBufferLayout& Layout)
		{
			return FRealtimeMeshStream(InStreamKey, Layout);
		}
		
		template<typename StreamType>
		static FRealtimeMeshStream Create(const FRealtimeMeshStreamKey& InStreamKey)
		{
			return FRealtimeMeshStream(InStreamKey, GetRealtimeMeshBufferLayout<StreamType>());
		}

		// Assigning onto a linked stream keeps it linked: the copied data then takes the linkage's row
		// count, like BindStream.
		FRealtimeMeshStream& operator=(const FRealtimeMeshStream& Other)
		{
			if (this == &Other)
			{
				return *this;
			}

			FRealtimeMeshStreamLinkage* const KeptLinkage = DetachForAssign();
			const int32 OldStride = Stride;

			StreamKey = Other.StreamKey;
			Layout = Other.Layout;
			CacheStrides();

			// On a stride change ResizeAllocation could early-out (same row count) and keep an
			// allocation sized for the old stride, so force a reallocation.
			ArrayNum = 0;
			if (Stride != OldStride)
			{
				Allocator.ResizeAllocation(0, Other.Num(), Stride, Alignment);
				ArrayMax = Other.Num();
			}
			else
			{
				ResizeAllocation(Other.Num(), false);
			}
			ArrayNum = Other.Num();

			FMemory::Memcpy(Allocator.GetAllocation(), Other.Allocator.GetAllocation(), Other.Num() * GetStride());
#if RMC_UPDATE_DIAGNOSTICS
			Diagnostics::NoteStreamCopy(static_cast<int64>(Other.Num()) * GetStride());
#endif

			ReattachAfterAssign(KeptLinkage);
			return *this;
		}

		// Keeps this stream's linkage like copy assignment; Other is left as after a move construct.
		FRealtimeMeshStream& operator=(FRealtimeMeshStream&& Other) noexcept
		{
			if (this == &Other)
			{
				return *this;
			}

			FRealtimeMeshStreamLinkage* const KeptLinkage = DetachForAssign();
			Other.UnLink();
			
			StreamKey = Other.StreamKey;
			Layout = Other.Layout;
			CacheStrides();
			
			Allocator.MoveToEmpty(Other.Allocator);
			ArrayNum = Other.ArrayNum;
			ArrayMax = Other.ArrayMax;
			Other.ResetToDefault();

			ReattachAfterAssign(KeptLinkage);
			return *this;
		}

	private:
		void ResetToDefault()
		{
			check(Linkage == nullptr);
			Allocator.ResizeAllocation(0, 0, Stride, Alignment);
			Layout = FRealtimeMeshBufferLayout::Invalid;
			StreamKey = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Unknown, NAME_None);
			CacheStrides();
			ArrayNum = 0;
			ArrayMax = Allocator.GetInitialCapacity();
		}

		// Clears Linkage without leaving the linkage, so the assignment's resizes leave the other members alone.
		FRealtimeMeshStreamLinkage* DetachForAssign()
		{
			FRealtimeMeshStreamLinkage* Kept = Linkage;
			Linkage = nullptr;
			return Kept;
		}

		void ReattachAfterAssign(FRealtimeMeshStreamLinkage* KeptLinkage);

	public:
		FName GetName() const { return StreamKey.GetName(); }

		ERealtimeMeshStreamType GetStreamType() const { return StreamKey.GetStreamType(); }

		const FRealtimeMeshStreamKey& GetStreamKey() const { return StreamKey; }

		const FRealtimeMeshBufferLayout& GetLayout() const { return Layout; }

		const FRealtimeMeshElementType& GetElementType() const { return Layout.GetElementType(); }


		void SetStreamKey(const FRealtimeMeshStreamKey& InStreamKey) { StreamKey = InStreamKey; }

		// Bytes per row (ElementStride * NumElements).
		int32 GetStride() const { return Stride; }

		// Bytes of a single element within a row.
		int32 GetElementStride() const { return ElementStride; }

		int32 GetNumElements() const { return Layout.GetNumElements(); }

		bool IsOfType(const FRealtimeMeshBufferLayout& NewLayout) const
		{
			return GetLayout() == NewLayout;
		}
		
		template<typename NewDataType>
		bool IsOfType() const
		{
			return IsOfType(GetRealtimeMeshBufferLayout<NewDataType>());
		}

		bool CanConvertTo(const FRealtimeMeshBufferLayout& NewLayout) const
		{
			const FRealtimeMeshElementType FromType = GetLayout().GetElementType();
			const FRealtimeMeshElementType ToType = NewLayout.GetElementType();
			const bool bSameNumElements = GetLayout().GetNumElements() == NewLayout.GetNumElements();

			return bSameNumElements && (FromType == ToType || FRealtimeMeshTypeConversionUtilities::CanConvert(FromType, ToType));
		}
		
		template<typename NewDataType>
		bool CanConvertTo() const
		{
			return CanConvertTo(GetRealtimeMeshBufferLayout<NewDataType>());
		}

		bool ConvertTo(const FRealtimeMeshBufferLayout& NewLayout)
		{
			if (Layout == NewLayout)
			{
				return true;
			}

			const FRealtimeMeshElementType FromType = GetLayout().GetElementType();
			const FRealtimeMeshElementType ToType = NewLayout.GetElementType();
			const bool bSameNumElements = GetLayout().GetNumElements() == NewLayout.GetNumElements();

			if (Num() == 0)
			{
				// Drop slack sized for the old stride so ArrayMax doesn't overstate capacity.
				ResizeAllocation(0);
				Layout = NewLayout;
				CacheStrides();
				NotifyLayoutChanged();
				return true;
			}

			if (FRealtimeMeshTypeConversionUtilities::CanConvert(FromType, ToType) && bSameNumElements)
			{
				const SizeType NumRows = ArrayNum;

				ElementAllocatorType OldData;
				OldData.MoveToEmpty(Allocator);

				// Update strides before allocating: the old stride would overflow when widening.
				Layout = NewLayout;
				CacheStrides();

				Allocator.ResizeAllocation(0, NumRows, Stride, Alignment);
				ArrayMax = NumRows;
				MatchLinkedStreams();

				const SIZE_T ElementCount = NumRows * GetNumElements();
				FRealtimeMeshTypeConversionUtilities::ProcessTypeConverter(FromType, ToType,
					[&](const FRealtimeMeshElementConverters& Converter)
					{
						Converter.ConvertContiguousArray(OldData.GetAllocation(), Allocator.GetAllocation(), ElementCount);
					});
				NotifyLayoutChanged();
				return true;
			}

			return false;
		}
		
		template<typename NewDataType>
		bool ConvertTo()
		{
			return ConvertTo(GetRealtimeMeshBufferLayout<NewDataType>());
		}
		
		void CopyToArray(TArray<uint8>& OutData) const
		{
			OutData.SetNumUninitialized(GetStride() * Num());
			FMemory::Memcpy(OutData.GetData(), GetData(), OutData.Num());
		}

		template <typename DataType>
		TArrayView<DataType> GetArrayView()
		{
			check(sizeof(DataType) == GetStride());
			check(GetRealtimeMeshBufferLayout<DataType>() == GetLayout());

			return MakeArrayView(reinterpret_cast<DataType*>(GetData()), Num());
		}

		template <typename DataType>
		TConstArrayView<const DataType> GetArrayView() const
		{
			check(sizeof(DataType) == GetStride());
			check(GetRealtimeMeshBufferLayout<DataType>() == GetLayout());

			return MakeArrayView(reinterpret_cast<const DataType*>(GetData()), Num());
		}


		template <typename DataType>
		TStridedView<DataType> GetElementArrayView(int32 ElementIndex)
		{
			check(sizeof(DataType) == GetElementStride());
			check(GetRealtimeMeshDataElementType<DataType>() == GetLayout().GetElementType());
			ElementCheck(ElementIndex);

			// No RangeCheck(0), so an empty stream yields an empty view.
			DataType* Base = reinterpret_cast<DataType*>(GetData() + GetElementStride() * ElementIndex);
			return MakeStridedView(GetStride(), Base, Num());
		}

		template <typename DataType>
		TStridedView<const DataType> GetElementArrayView(int32 ElementIndex) const
		{
			check(sizeof(DataType) == GetElementStride());
			check(GetRealtimeMeshDataElementType<DataType>() == GetLayout().GetElementType());
			ElementCheck(ElementIndex);

			const DataType* Base = reinterpret_cast<const DataType*>(GetData() + GetElementStride() * ElementIndex);
			return MakeStridedView(GetStride(), Base, Num());
		}

		template <typename DataType>
		TArrayView<DataType> GetElementArrayView()
		{
			check(sizeof(DataType) == GetElementStride());
			check(GetRealtimeMeshDataElementType<DataType>() == GetLayout().GetElementType());

			return MakeArrayView(reinterpret_cast<DataType*>(GetData()), Num() * GetNumElements());
		}
		
		template <typename DataType>
		TConstArrayView<const DataType> GetElementArrayView() const
		{
			check(sizeof(DataType) == GetElementStride());
			check(GetRealtimeMeshDataElementType<DataType>() == GetLayout().GetElementType());

			return MakeArrayView(reinterpret_cast<const DataType*>(GetData()), Num() * GetNumElements());
		}

		virtual const void* GetResourceData() const override { return Allocator.GetAllocation(); }
		virtual uint32 GetResourceDataSize() const override { return Num() * GetStride(); }
		virtual void Discard() override	{ }
		virtual bool IsStatic() const override { return false; }
		virtual bool GetAllowCPUAccess() const override { return false; }
		virtual void SetAllowCPUAccess(bool bInNeedsCPUAccess) override { }

		// Num/GetStride/GetLayout/GetStreamKey override IRealtimeMeshStream implicitly.
		virtual bool IsCPUBacked() const override { return true; }
		virtual FResourceArrayInterface* GetCPUResourceArray() override { return this; }
		virtual const FResourceArrayInterface* GetCPUResourceArray() const override { return this; }

		const uint8* GetData() const { return reinterpret_cast<const uint8*>(Allocator.GetAllocation()); }
		uint8* GetData() { return reinterpret_cast<uint8*>(Allocator.GetAllocation()); }


		const uint8* GetDataRawAtVertex(int32 VertexIndex) const
		{
			RangeCheck(VertexIndex);
			return GetData() + (GetStride() * VertexIndex);
		}

		uint8* GetDataRawAtVertex(int32 VertexIndex)
		{
			RangeCheck(VertexIndex);
			return GetData() + (GetStride() * VertexIndex);
		}

		const uint8* GetDataRawAtVertex(int32 VertexIndex, int32 ElementIndex) const
		{
			RangeCheck(VertexIndex);
			ElementCheck(ElementIndex);
			return GetData() + (GetStride() * VertexIndex + GetElementStride() * ElementIndex);
		}

		uint8* GetDataRawAtVertex(int32 VertexIndex, int32 ElementIndex)
		{
			RangeCheck(VertexIndex);
			ElementCheck(ElementIndex);
			return GetData() + (GetStride() * VertexIndex + GetElementStride() * ElementIndex);
		}

		template <typename ElementType>
		const ElementType* GetData() const { return reinterpret_cast<const ElementType*>(Allocator.GetAllocation()); }

		template <typename ElementType>
		ElementType* GetData() { return reinterpret_cast<ElementType*>(Allocator.GetAllocation()); }


		template <typename ElementType>
		const ElementType* GetDataAtVertex(int32 VertexIndex) const
		{
			return reinterpret_cast<const ElementType*>(GetDataRawAtVertex(VertexIndex));
		}

		template <typename ElementType>
		ElementType* GetDataAtVertex(int32 VertexIndex)
		{
			return reinterpret_cast<ElementType*>(GetDataRawAtVertex(VertexIndex));
		}

		template <typename ElementType>
		const ElementType* GetDataAtVertex(int32 VertexIndex, int32 ElementIndex) const
		{
			return reinterpret_cast<const ElementType*>(GetDataRawAtVertex(VertexIndex, ElementIndex));
		}

		template <typename ElementType>
		ElementType* GetDataAtVertex(int32 VertexIndex, int32 ElementIndex)
		{
			return reinterpret_cast<ElementType*>(GetDataRawAtVertex(VertexIndex, ElementIndex));
		}


		SizeType Num() const { return ArrayNum; }

		FORCEINLINE SIZE_T GetAllocatedSize() const { return Allocator.GetAllocatedSize(ArrayMax, GetStride()); }
		FORCEINLINE SizeType GetSlack() const
		{
			return ArrayMax - ArrayNum;
		}

		FORCEINLINE bool IsValidIndex(int32 Index) const { return Index >= 0 && Index < ArrayNum; }
		FORCEINLINE bool IsEmpty() const { return ArrayNum == 0; }
		FORCEINLINE SizeType Max() const { return ArrayMax; }

		FORCEINLINE SizeType AddUninitialized()
		{
			CheckInvariants();

			if (Linkage)
			{
				return Linkage->GrowRows(1, *this, true, this);
			}

			const USizeType OldNum = static_cast<USizeType>(ArrayNum);
			const USizeType NewNum = OldNum + static_cast<USizeType>(1);
			if (NewNum > static_cast<USizeType>(ArrayMax))
			{
				ResizeAllocationGrow(NewNum);
			}
			ArrayNum = static_cast<SizeType>(NewNum);
			return OldNum;
		}

		FORCEINLINE SizeType AddUninitialized(SizeType Count)
		{
			CheckInvariants();
			checkSlow(Count >= 0);

			if (Linkage)
			{
				return Linkage->GrowRows(Count, *this, true, this);
			}

			const USizeType OldNum = static_cast<USizeType>(ArrayNum);
			const USizeType NewNum = OldNum + static_cast<USizeType>(Count);

			// Also guards against negative Count when checkSlow is compiled out.
			if (static_cast<USizeType>(Count) > static_cast<USizeType>(ArrayMax) - OldNum)
			{
				ResizeAllocationGrow(NewNum);
			}
			ArrayNum = static_cast<SizeType>(NewNum);
			return OldNum;
		}

		FORCEINLINE SizeType AddZeroed(SizeType Count = 1)
		{
			CheckInvariants();

			const SizeType Index = AddUninitialized(Count);
			FMemory::Memzero(reinterpret_cast<uint8*>(Allocator.GetAllocation()) + Index * GetStride(), Count * GetStride());
			return Index;
		}

		FORCEINLINE void Shrink()
		{
			CheckInvariants();

			if (ArrayNum != ArrayMax)
			{
				ResizeAllocation(ArrayNum);
			}
		}

		FORCEINLINE void Empty(SizeType ExpectedUseSize = 0, SizeType MaxSlack = 0)
		{
			CheckInvariants();

			CheckNotNegative(ExpectedUseSize, TEXT("ExpectedUseSize"));
			CheckNotNegative(MaxSlack, TEXT("MaxSlack"));

			if (Linkage)
			{
				Linkage->SetAllStreamsNum(0, false);
			}
			else
			{
				ArrayNum = 0;
			}

			if (ExpectedUseSize > ArrayMax || ArrayMax > (ExpectedUseSize + MaxSlack))
			{
				ResizeAllocation(ExpectedUseSize);
			}
		}

		FORCEINLINE void Reserve(SizeType Number)
		{
			CheckInvariants();

			CheckNotNegative(Number, TEXT("Number"));

			if (Number > ArrayMax)
			{
				ResizeAllocation(Number);
			}
		}

		FORCEINLINE void SetNumUninitialized(SizeType NewNum, bool bAllowShrinking = true)
		{
			CheckInvariants();

			CheckNotNegative(NewNum, TEXT("NewNum"));

			if (NewNum > ArrayNum)
			{
				AddUninitialized(NewNum - ArrayNum);
			}
			else if (NewNum < ArrayNum)
			{
				RemoveAt(NewNum, ArrayNum - NewNum, bAllowShrinking);
			}
		}

		FORCEINLINE void SetNumZeroed(int32 NewNum, bool bAllowShrinking = true)
		{
			CheckInvariants();

			CheckNotNegative(NewNum, TEXT("NewNum"));

			if (NewNum > ArrayNum)
			{
				AddZeroed(NewNum - ArrayNum);
			}
			else if (NewNum < ArrayNum)
			{
				RemoveAt(NewNum, ArrayNum - NewNum, bAllowShrinking);
			}
		}

		FORCEINLINE void RemoveAt(SizeType Index, SizeType Count = 1, bool bAllowShrinking = true)
		{
			if (Count)
			{
				CheckInvariants();
				CheckNotNegative(Count, TEXT("Count"));
				CheckNotNegative(Index, TEXT("Index"));
				checkSlow(Index + Count <= ArrayNum);

				// Linked removal shifts every member's rows the same way.
				if (Linkage)
				{
					Linkage->RemoveRows(Index, Count, bAllowShrinking);
					return;
				}

				if (const SizeType NumToMove = ArrayNum - Index - Count)
				{
					FMemory::Memmove
					(
						reinterpret_cast<uint8*>(Allocator.GetAllocation()) + (Index) * GetStride(),
						reinterpret_cast<uint8*>(Allocator.GetAllocation()) + (Index + Count) * GetStride(),
						NumToMove * GetStride()
					);
				}

				if (bAllowShrinking)
				{
					ResizeAllocationShrink(ArrayNum - Count);
				}

				ArrayNum -= Count;
			}
		}

		void ZeroRange(int32 StartIndex, int32 Num)
		{
			CheckNotNegative(StartIndex, TEXT("StartIndex"));
			CheckNotNegative(Num, TEXT("Num"));
			checkSlow(StartIndex + Num <= ArrayNum);

			FMemory::Memzero(reinterpret_cast<uint8*>(Allocator.GetAllocation()) + StartIndex * GetStride(), Num * GetStride());
		}

		void FillRange(int32 StartIndex, int32 Num, const FRealtimeMeshStreamDefaultRowValue& Value)
		{
			if (!Value.HasData())
			{
				ZeroRange(StartIndex, Num);
				return;
			}
			
			check(Value.HasData());
			check(Value.GetLayout() == GetLayout());
			CheckNotNegative(StartIndex, TEXT("StartIndex"));
			CheckNotNegative(Num, TEXT("Num"));
			checkSlow(StartIndex + Num <= ArrayNum);
			if (Num <= 0)
			{
				return;
			}

			const uint8* SrcRow = Value.GetDataPtr();
			const int32 RowStride = GetStride();

			uint8* const Base = GetDataRawAtVertex(StartIndex);
			FMemory::Memcpy(Base, SrcRow, RowStride);
			ReplicateFirstRow(StartIndex, Num, Base, RowStride);
		}
		

		template<typename DataType>
		void FillRange(int32 StartIndex, int32 Num, const DataType& Value)
		{
			CheckNotNegative(StartIndex, TEXT("StartIndex"));
			CheckNotNegative(Num, TEXT("Num"));
			checkSlow(StartIndex + Num <= ArrayNum);
			if (Num <= 0)
			{
				return;
			}

			const auto SourceLayout = GetRealtimeMeshBufferLayout<DataType>();
			
			if (SourceLayout == GetLayout())
			{
				DataType* DataPtr = GetDataAtVertex<DataType>(StartIndex);
				for (int32 Index = 0; Index < Num; ++Index)
				{
					DataPtr[Index] = Value;
				}
				return;
			}

			const FRealtimeMeshElementType FromType = SourceLayout.GetElementType();
			const FRealtimeMeshElementType ToType = GetLayout().GetElementType();
			const bool bSameNumElements = GetLayout().GetNumElements() == SourceLayout.GetNumElements();

			check(FRealtimeMeshTypeConversionUtilities::CanConvert(FromType, ToType) && bSameNumElements);
						
			FRealtimeMeshTypeConversionUtilities::ProcessTypeConverter(FromType, ToType,
				[&](const FRealtimeMeshElementConverters& Converter)
				{
					// Convert only the first row; the rest are replicated below.
					ConvertElementRow(Converter, &Value, GetDataRawAtVertex(StartIndex), GetLayout().GetNumElements());
				});

			if (Num > 1)
			{
				const int32 RowStride = GetStride();
				uint8* const Base = GetDataRawAtVertex(StartIndex);
				ReplicateFirstRow(StartIndex, Num, Base, RowStride);
			}
		}
		


		template <typename VertexType>
		void Add(const VertexType& InVertex)
		{
			check(Layout == GetRealtimeMeshBufferLayout<VertexType>());
			const SizeType Index = AddUninitialized();
			*GetDataAtVertex<VertexType>(Index) = InVertex;
		}

		void Append(const FRealtimeMeshStream& Source)
		{
			check(this != &Source);

			Append(Source.GetLayout(), Source.GetData(), Source.Num());
		}

		void Append(FRealtimeMeshStream&& Source)
		{
			CheckInvariants();
			check(this != &Source);

			if (Source.Num() == 0)
			{
				return;
			}

			// Empty with matching layout: steal the source's allocation, keeping this stream's key and linkage.
			if (Num() == 0 && Source.GetLayout() == GetLayout())
			{
				// Unlink the source first or its linkage siblings would desync from its emptied row count.
				Source.UnLink();

				ArrayNum = Source.ArrayNum;
				ArrayMax = Source.ArrayMax;
				Allocator.MoveToEmpty(Source.Allocator);

				Source.ArrayNum = 0;
				Source.ArrayMax = Source.Allocator.GetInitialCapacity();

				MatchLinkedStreams();
			}
			else
			{
				Append(Source.GetLayout(), Source.GetData(), Source.Num());
				Source.Empty(0, 0);
			}
		}

		template <typename SourceType>
		void Append(TArrayView<SourceType> NewElements)
		{
			Append(GetRealtimeMeshBufferLayout<SourceType>(), reinterpret_cast<const uint8*>(NewElements.GetData()), NewElements.Num());
		}

		template <typename VertexType, typename InAllocatorType = FDefaultAllocator>
		void Append(const TArray<VertexType, InAllocatorType>& NewElements)
		{
			Append(GetRealtimeMeshBufferLayout<VertexType>(), reinterpret_cast<const uint8*>(NewElements.GetData()), NewElements.Num());
		}

		template <typename VertexType>
		void Append(std::initializer_list<VertexType> NewElements)
		{
			Append(GetRealtimeMeshBufferLayout<VertexType>(), reinterpret_cast<const uint8*>(NewElements.begin()), NewElements.size());
		}

		template <typename VertexType>
		void Append(int32 Count, const VertexType* NewElements)
		{
			Append(GetRealtimeMeshBufferLayout<VertexType>(), reinterpret_cast<const uint8*>(NewElements), Count);
		}

		template <typename VertexType, typename GeneratorFunc>
		void AppendGenerated(int32 Count, GeneratorFunc Generator)
		{
			const SizeType Index = AddUninitialized(Count);
			SetGenerated<VertexType, GeneratorFunc>(Index, Count, Forward<GeneratorFunc>(Generator));
		}

		template <typename VertexType>
		void SetRange(int32 StartIndex, TArrayView<VertexType> NewElements)
		{
			SetRange(StartIndex, GetRealtimeMeshBufferLayout<VertexType>(), reinterpret_cast<const uint8*>(NewElements.GetData()), NewElements.Num());
		}

		template <typename VertexType, typename InAllocatorType = FDefaultAllocator>
		void SetRange(int32 StartIndex, const TArray<VertexType, InAllocatorType>& NewElements)
		{
			SetRange(StartIndex, GetRealtimeMeshBufferLayout<VertexType>(), reinterpret_cast<const uint8*>(NewElements.GetData()), NewElements.Num());
		}

		template <typename VertexType>
		void SetRange(int32 StartIndex, std::initializer_list<VertexType> NewElements)
		{
			SetRange(StartIndex, GetRealtimeMeshBufferLayout<VertexType>(), reinterpret_cast<const uint8*>(NewElements.begin()), NewElements.size());
		}

		template <typename VertexType>
		void SetRange(int32 StartIndex, int32 Count, VertexType* NewElements)
		{
			SetRange(StartIndex, GetRealtimeMeshBufferLayout<VertexType>(), reinterpret_cast<const uint8*>(NewElements), Count);
		}

		void SetRange(uint32 DestinationIndex, const FRealtimeMeshBufferLayout& SourceLayout, const uint8* const SourceData, uint32 SourceCount)
		{
			if (SourceCount == 0)
			{
				return;
			}
			RangeCheck(DestinationIndex + SourceCount - 1);
			CopyStreamDataIntoStream(Layout, GetDataRawAtVertex(DestinationIndex), 0, SourceLayout, SourceData, SourceCount);
		}
		
		template <typename VertexType, typename GeneratorFunc>
		void SetGenerated(int32 StartIndex, int32 Count, GeneratorFunc Generator)
		{
			if (Count == 0)
			{
				return;
			}
			
			RangeCheck(StartIndex + Count - 1);

			const auto SourceLayout = GetRealtimeMeshBufferLayout<VertexType>();
			
			if (SourceLayout == GetLayout())
			{
				VertexType* DataPtr = GetDataAtVertex<VertexType>(StartIndex);
				for (int32 Index = 0; Index < Count; ++Index)
				{
					DataPtr[Index] = Generator(Index);
				}
				return;
			}

			const FRealtimeMeshElementType FromType = SourceLayout.GetElementType();
			const FRealtimeMeshElementType ToType = GetLayout().GetElementType();
			const bool bSameNumElements = GetLayout().GetNumElements() == SourceLayout.GetNumElements();

			const FRealtimeMeshElementConverterHandle Converter = FRealtimeMeshTypeConversionUtilities::FindTypeConverter(FromType, ToType);
			check(Converter.IsValid() && bSameNumElements);

			if (GetLayout().GetNumElements() > 1)
			{
				const int32 NumElements = GetLayout().GetNumElements();

				for (int32 Index = 0; Index < Count; ++Index)
				{
					VertexType NewElement = Generator(Index);
					Converter.ConvertContiguousArray(&NewElement, GetDataRawAtVertex(StartIndex + Index), NumElements);
				}
			}
			else
			{
				for (int32 Index = 0; Index < Count; ++Index)
				{
					VertexType NewElement = Generator(Index);
					Converter.ConvertSingleElement(&NewElement, GetDataRawAtVertex(StartIndex + Index));
				}
			}
		}

		
		template <typename ElementType, typename GeneratorFunc>
		void SetGeneratedElement(int32 ElementIndex, int32 StartIndex, int32 Count, GeneratorFunc Generator)
		{
			check(GetRealtimeMeshDataElementType<ElementType>() == GetLayout().GetElementType());
			ElementCheck(ElementIndex);
			if (Count <= 0)
			{
				return;
			}
			RangeCheck(StartIndex + Count - 1);
			
			ElementType* DataPtr = GetDataAtVertex<ElementType>(StartIndex, ElementIndex);

			for (int32 Index = 0; Index < Count; ++Index)
			{				
				*DataPtr = Generator(Index);
				DataPtr += GetNumElements();
			}
		}
		
		template <typename VertexType>
		void CopyRange(int32 StartIndex, TArrayView<VertexType> OutputElements) const
		{
			CopyRange(StartIndex, GetRealtimeMeshBufferLayout<VertexType>(), reinterpret_cast<uint8*>(OutputElements.GetData()), OutputElements.Num());
		}
		
		template <typename VertexType>
		void CopyRange(int32 StartIndex, int32 Count, TArray<VertexType>& OutputElements) const
		{
			const SizeType DestinationIndex = OutputElements.AddUninitialized(Count);
			CopyRange(StartIndex, GetRealtimeMeshBufferLayout<VertexType>(), reinterpret_cast<uint8*>(OutputElements.GetData() + DestinationIndex), Count);
		}
		
		template <typename VertexType>
		void CopyTo(TArray<VertexType>& OutElements) const
		{
			const SizeType DestinationIndex = OutElements.AddUninitialized(ArrayNum);
			CopyRange(0, GetRealtimeMeshBufferLayout<VertexType>(), reinterpret_cast<uint8*>(OutElements.GetData() + DestinationIndex), ArrayNum);
		}


		

		

		void CountBytes(FArchive& Ar) const
		{
			Ar.CountBytes(ArrayNum * GetStride(), ArrayMax * GetStride());
		}

		friend REALTIMEMESHCOMPONENT_API FArchive& operator<<(FArchive& Ar, FRealtimeMeshStream& Stream);

		bool IsLinked() const { return Linkage != nullptr; }
		void UnLink()
		{
			if (Linkage)
			{
				Linkage->HandleStreamRemoved(this);
				Linkage = nullptr;
			}
		}

	private:
		FORCEINLINE void CheckInvariants() const
		{
			checkSlow((ArrayNum >= 0) & (ArrayMax >= ArrayNum)); // & for one branch
		}

		FORCEINLINE void RangeCheck(SizeType Index) const
		{
			CheckInvariants();

			if constexpr (AllocatorType::RequireRangeCheck)
			{
				checkf((Index >= 0) & (Index < ArrayNum), TEXT("Array index out of bounds: %lld from an array of size %lld"), static_cast<int64>(Index),
					   static_cast<int64>(ArrayNum)); // & for one branch
			}
		}

		FORCEINLINE void ElementCheck(SizeType ElementIndex) const
		{
			checkf((ElementIndex >= 0) & (ElementIndex < GetNumElements()), TEXT("Element index out of bounds: %lld from an element list of size %lld"),
				   static_cast<int64>(ElementIndex), static_cast<int64>(GetNumElements())); // & for one branch
		}

		// After this stream's rows or capacity were set directly, the other linked streams follow.
		void MatchLinkedStreams()
		{
			if (Linkage)
			{
				Linkage->MatchStream(*this);
			}
		}

		void NotifyLayoutChanged()
		{
			if (Linkage)
			{
				Linkage->HandleLayoutChanged(this);
			}
		}

		// A linked stream resizes every member of its linkage.
		void ResizeAllocation(USizeType NewNum, bool bKeepElements = true)
		{
			if (NewNum != ArrayMax)
			{
				if (Linkage)
				{
					check(bKeepElements);
					Linkage->ResizeAllStreamAllocations(NewNum);
				}
				else
				{
					Allocator.ResizeAllocation(bKeepElements? ArrayNum : 0, NewNum, Stride, Alignment);
					ArrayMax = NewNum;
				}
			}
		}

		void ResizeAllocationGrow(USizeType NewMinNum)
		{
			ResizeAllocation(Allocator.CalculateSlackGrow(NewMinNum, ArrayMax, Stride, Alignment));
		}

		void ResizeAllocationShrink(USizeType NewNum)
		{
			ResizeAllocation(Allocator.CalculateSlackShrink(NewNum, ArrayMax, Stride, Alignment));
		}


		FORCEINLINE static void CheckNotNegative(SizeType InValue, const TCHAR* ParameterName)
		{
			if (InValue < 0)
			{
				UE_LOG(LogRealtimeMeshInterface, Fatal, TEXT("Invalid value for %s, must not be negative..."), ParameterName);
			}
		}

		// Copies the already-written first row into the rest of [StartIndex, StartIndex+Num) by doubling
		// the filled block, so ~log2(Num) memcpys instead of Num.
		void ReplicateFirstRow(int32 StartIndex, int32 Num, const uint8* FirstRow, int32 RowStride)
		{
			for (int32 Filled = 1; Filled < Num; )
			{
				const int32 CopyCount = FMath::Min(Filled, Num - Filled);
				FMemory::Memcpy(GetDataRawAtVertex(StartIndex + Filled), FirstRow, static_cast<size_t>(CopyCount) * RowStride);
				Filled += CopyCount;
			}
		}


		
		void Append(const FRealtimeMeshBufferLayout& SourceLayout, const uint8* const SourceData, uint32 SourceCount)
		{
			const SizeType DestinationIndex = AddUninitialized(SourceCount);
			SetRange(DestinationIndex, SourceLayout, SourceData, SourceCount);
		}


		static void CopyStreamDataIntoStream(const FRealtimeMeshBufferLayout& DestinationLayout, uint8* DestinationData, uint32 ElementOffset, const FRealtimeMeshBufferLayout& SourceLayout, const uint8* const SourceData, uint32 SourceCount)
		{
			if (SourceCount == 0)
			{
				return;
			}

			const FRealtimeMeshElementType FromType = SourceLayout.GetElementType();
			const FRealtimeMeshElementType ToType = DestinationLayout.GetElementType();
			const uint32 NumElementsInDestination = DestinationLayout.GetNumElements();
			const uint32 NumElementsInSource = SourceLayout.GetNumElements();

			check((ElementOffset + NumElementsInSource) <= NumElementsInDestination);
			
			check(FromType == ToType || FRealtimeMeshTypeConversionUtilities::CanConvert(FromType, ToType));

			const uint32 SourceStride = FRealtimeMeshBufferLayoutUtilities::GetElementStride(SourceLayout.GetElementType()) * SourceLayout.GetNumElements();
			const uint32 DestinationStride = FRealtimeMeshBufferLayoutUtilities::GetElementStride(DestinationLayout.GetElementType()) * DestinationLayout.GetNumElements();
			
			if (SourceLayout == DestinationLayout && ElementOffset == 0)
			{
				check(SourceStride == DestinationStride);
				FMemory::Memcpy(DestinationData, SourceData, SourceCount * DestinationStride);
				return;
			}

			// Same element type but different row shape or offset: copy row by row.
			if (FromType == ToType)
			{
				for (uint32 Index = 0; Index < SourceCount; Index++)
				{
					FMemory::Memcpy(DestinationData + (DestinationStride * Index), SourceData + (SourceStride * Index), SourceStride);
				}
				return;
			}
			
			const FRealtimeMeshElementConverterHandle Converter = FRealtimeMeshTypeConversionUtilities::FindTypeConverter(FromType, ToType);
			check(Converter.IsValid());

			if (ElementOffset == 0 && NumElementsInDestination == NumElementsInSource)
			{
				Converter.ConvertContiguousArray(SourceData, DestinationData, SourceCount * NumElementsInSource);
				return;
			}

			// Interleaved: convert per row.
			if (SourceLayout.GetNumElements() > 1)
			{
				for (uint32 Index = 0; Index < SourceCount; Index++)
				{
					Converter.ConvertContiguousArray(SourceData + (SourceStride * Index), DestinationData + (DestinationStride * Index), NumElementsInSource);
				}
			}
			else
			{
				for (uint32 Index = 0; Index < SourceCount; Index++)
				{
					Converter.ConvertSingleElement(SourceData + (SourceStride * Index), DestinationData + (DestinationStride * Index));
				}
			}
		}

		void CopyRange(uint32 SourceIndex, const FRealtimeMeshBufferLayout& DestinationLayout, uint8* DestinationData, uint32 DestinationCount) const
		{
			if (DestinationCount == 0)
			{
				return;
			}
			RangeCheck(SourceIndex + DestinationCount - 1);
			CopyStreamDataIntoStream(DestinationLayout, DestinationData, 0, Layout, GetDataRawAtVertex(SourceIndex), DestinationCount);
		}

		friend struct FRealtimeMeshStreamLinkage;
	};


	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshStreamSet
	{
	private:
		// Never null. A stream handed out by Share is shared until those references go; it is never changed while
		// shared: mutable access replaces it with a copy first.
		TMap<FRealtimeMeshStreamKey, TSharedPtr<FRealtimeMeshStream>> Streams;

		static FRealtimeMeshStream& Unshare(TSharedPtr<FRealtimeMeshStream>& Entry)
		{
			if (!Entry.IsUnique())
			{
				Entry = MakeShared<FRealtimeMeshStream>(*Entry);
			}
			else
			{
				// Orders a reader that just dropped its reference (on another thread) before the writes that follow.
				std::atomic_thread_fence(std::memory_order_acquire);
			}
			return *Entry;
		}

	public:
		FRealtimeMeshStreamSet() = default;
		// Intentionally non-virtual: nothing derives from this or deletes through a base pointer.
		~FRealtimeMeshStreamSet() = default;

		
		// Explicit to avoid accidental stream copies. An empty DesiredStreams copies every stream. bIncludeLinkages
		// is ignored (kept for source compatibility): linkages are owned by the caller, not the StreamSet.
		explicit FRealtimeMeshStreamSet(const FRealtimeMeshStreamSet& Other, bool bIncludeLinkages = false, const TSet<FRealtimeMeshStreamKey>& DesiredStreams = TSet<FRealtimeMeshStreamKey>())
		{
			CopyFrom(Other, bIncludeLinkages, DesiredStreams);
		}
		FRealtimeMeshStreamSet(FRealtimeMeshStreamSet&&) = default;

		// Use CopyFrom or the explicit copy constructor.
		FRealtimeMeshStreamSet& operator=(const FRealtimeMeshStreamSet&) = delete;

		FRealtimeMeshStreamSet& operator=(FRealtimeMeshStreamSet&&) = default;

		// Deep copies; an empty DesiredStreams copies every stream. bIncludeLinkages is ignored (kept for source
		// compatibility).
		void CopyFrom(const FRealtimeMeshStreamSet& Other, bool /*bIncludeLinkages*/ = false, const TSet<FRealtimeMeshStreamKey>& DesiredStreams = TSet<FRealtimeMeshStreamKey>())
		{
			Streams.Empty(Other.Streams.Num());
			for (auto SetIt = Other.Streams.CreateConstIterator(); SetIt; ++SetIt)
			{
				if (DesiredStreams.IsEmpty() || DesiredStreams.Contains(SetIt.Value()->GetStreamKey()))
				{
					Streams.Emplace(SetIt.Value()->GetStreamKey(), MakeShared<FRealtimeMeshStream>(*SetIt->Value));
				}
			}
		}

		int32 Num() const { return Streams.Num(); }
		void Empty() { Streams.Empty(); }
		bool IsEmpty() const { return Streams.IsEmpty(); }

		int32 Remove(const FRealtimeMeshStreamKey& StreamKey)
		{
			// Streams unlink themselves on destruction.
			return Streams.Remove(StreamKey);
		}

		int32 RemoveAll(const TSet<FRealtimeMeshStreamKey>& StreamKeys)
		{
			int32 RemovedCount = 0;
			for (const FRealtimeMeshStreamKey& StreamKey : StreamKeys)
			{
				RemovedCount += Streams.Remove(StreamKey);
			}
			return RemovedCount;
		}
		
		// The mutable accessors (Find, FindChecked, FindOrAdd, ForEach) copy a stream that is still shared, for example
		// with an upload in flight, so the caller can write it. To only read, call them on AsConst(StreamSet).
		FRealtimeMeshStream* Find(const FRealtimeMeshStreamKey& StreamKey)
		{
			if (auto* Result = Streams.Find(StreamKey))
			{
				return &Unshare(*Result);
			}
			return nullptr;
		}
		
		const FRealtimeMeshStream* Find(const FRealtimeMeshStreamKey& StreamKey) const
		{
			if (const auto* Result = Streams.Find(StreamKey))
			{
				return Result->Get();
			}
			return nullptr;
		}
		
		FRealtimeMeshStream& FindOrAdd(const FRealtimeMeshStreamKey& StreamKey, const FRealtimeMeshBufferLayout& NewLayout, bool bKeepData = true)
		{
			if (auto* Result = Streams.Find(StreamKey))
			{
				FRealtimeMeshStream& Existing = Unshare(*Result);
				if (!bKeepData)
				{
					Existing.Empty();
				}
				if (!Existing.ConvertTo(NewLayout))
				{
					// Return the stream unchanged in its old layout rather than discarding the caller's data.
					UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("Failed to convert stream %s to requested layout; keeping existing data in its current layout"), *StreamKey.ToString());
				}
				return Existing;
			}
			
			auto& Entry = Streams.FindOrAdd(StreamKey);
			Entry = MakeShared<FRealtimeMeshStream>(StreamKey, NewLayout);
			return *Entry;
		}

		FRealtimeMeshStream& FindChecked(const FRealtimeMeshStreamKey& StreamKey)
		{
			auto* Result = Streams.Find(StreamKey);
			check(Result);
			return Unshare(*Result);
		}
		const FRealtimeMeshStream& FindChecked(const FRealtimeMeshStreamKey& StreamKey) const
		{
			const auto* Result = Streams.Find(StreamKey);
			check(Result);
			return *Result->Get();
		}

		bool Contains(const FRealtimeMeshStreamKey& StreamKey) const
		{
			return Streams.Contains(StreamKey);
		}

		TSet<FRealtimeMeshStreamKey> GetStreamKeys() const
		{
			TSet<FRealtimeMeshStreamKey> Keys;
			Streams.GetKeys(Keys);
			return Keys;
		}

		TSet<FRealtimeMeshStreamKey> FindDifference(const FRealtimeMeshStreamSet& Other) const
		{
			TSet<FRealtimeMeshStreamKey> Result;
			Result.Reserve(Streams.Num());

			for (auto SetIt = Streams.CreateConstIterator(); SetIt; ++SetIt)
			{
				if (!Other.Streams.Contains(SetIt->Key))
				{
					Result.Add(SetIt->Key);
				}
			}
			return Result;
		}

		FRealtimeMeshStream& AddStream(ERealtimeMeshStreamType StreamType, FName StreamName, const FRealtimeMeshBufferLayout& InLayout)
		{
			const FRealtimeMeshStreamKey StreamKey(StreamType, StreamName);
			auto& Entry = Streams.FindOrAdd(StreamKey);
			Entry = MakeShared<FRealtimeMeshStream>(StreamKey, InLayout);
			return *Entry;
		}
		
		FRealtimeMeshStream& AddStream(const FRealtimeMeshStreamKey& StreamKey, const FRealtimeMeshBufferLayout& InLayout)
		{
			auto& Entry = Streams.FindOrAdd(StreamKey);
			Entry = MakeShared<FRealtimeMeshStream>(StreamKey, InLayout);
			return *Entry;
		}

		template <typename StreamLayout>
		FRealtimeMeshStream& AddStream(ERealtimeMeshStreamType StreamType, FName StreamName)
		{
			const FRealtimeMeshStreamKey StreamKey(StreamType, StreamName);
			auto& Entry = Streams.FindOrAdd(StreamKey);
			Entry = MakeShared<FRealtimeMeshStream>(StreamKey, GetRealtimeMeshBufferLayout<StreamLayout>());
			return *Entry;
		}

		template <typename StreamLayout>
		FRealtimeMeshStream& AddStream(const FRealtimeMeshStreamKey& StreamKey)
		{
			auto& Entry = Streams.FindOrAdd(StreamKey);
			Entry = MakeShared<FRealtimeMeshStream>(StreamKey, GetRealtimeMeshBufferLayout<StreamLayout>());
			return *Entry;
		}

		FRealtimeMeshStream& AddStream(const FRealtimeMeshStream& Stream)
		{
			auto& Entry = Streams.FindOrAdd(Stream.GetStreamKey());
			Entry = MakeShared<FRealtimeMeshStream>(Stream);
			return *Entry;
		}

		FRealtimeMeshStream& AddStream(FRealtimeMeshStream&& Stream)
		{
			auto& Entry = Streams.FindOrAdd(Stream.GetStreamKey());
			Entry = MakeShared<FRealtimeMeshStream>(MoveTemp(Stream));
			return *Entry;
		}

		/**
		 * The stream's current contents, shared instead of copied: nothing done through this set changes them (a shared
		 * stream is copied before it is changed), so they can be read on any thread for as long as the reference is held.
		 * A stream that belongs to a linkage is copied, since its linkage resizes it directly. Null without such a stream.
		 */
		TSharedPtr<const FRealtimeMeshStream> Share(const FRealtimeMeshStreamKey& StreamKey) const
		{
			const auto* Result = Streams.Find(StreamKey);
			if (!Result)
			{
				return nullptr;
			}
			if ((*Result)->IsLinked())
			{
				return MakeShared<FRealtimeMeshStream>(**Result);
			}
			return *Result;
		}

		/** Whether a reference from Share still holds the stream, so changing it through this set copies it first. */
		bool IsShared(const FRealtimeMeshStreamKey& StreamKey) const
		{
			const auto* Result = Streams.Find(StreamKey);
			return Result && !Result->IsUnique();
		}


		void ForEach(const TFunctionRef<void(FRealtimeMeshStream&)>& Func)
		{
			for (auto SetIt = Streams.CreateIterator(); SetIt; ++SetIt)
			{
				Func(Unshare(SetIt->Value));
			}
		}
		
		void ForEach(const TFunctionRef<void(const FRealtimeMeshStream&)>& Func) const
		{
			for (auto SetIt = Streams.CreateConstIterator(); SetIt; ++SetIt)
			{
				Func(*SetIt->Value.Get());
			}
		}


		friend REALTIMEMESHCOMPONENT_API FArchive& operator<<(FArchive& Ar, FRealtimeMeshStreamSet& StreamSet);
	};

	using FRealtimeMeshStreamProxyMap = TMap<FRealtimeMeshStreamKey, TSharedPtr<FRealtimeMeshGPUBuffer>>;


}
