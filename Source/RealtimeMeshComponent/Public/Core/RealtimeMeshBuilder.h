// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.


#pragma once

#include "RealtimeMeshDataTypes.h"
#include "RealtimeMeshDataStream.h"
#include "Templates/Invoke.h"
#include <type_traits>


// ReSharper disable CppMemberFunctionMayBeConst
namespace RealtimeMesh
{
	template<typename InType>
	struct TRealtimeMeshStreamDataAccessorTypeTraits
	{
		using Type = std::remove_cv_t<InType>;
		using ElementType = typename FRealtimeMeshBufferTypeTraits<Type>::ElementType;
		using QualifiedType = InType;
		using QualifiedElementType = typename TCopyQualifiersFromTo<InType, ElementType>::Type;

		static constexpr bool IsConst = std::is_const_v<InType>;
		static constexpr bool IsVoid = std::is_same_v<Type, void>;
		static constexpr int32 NumElements = FRealtimeMeshBufferTypeTraits<Type>::NumElements;

		template<typename OtherType>
		static constexpr bool IsConvertibleTo()
		{
			return !std::is_void_v<decltype(ConvertRealtimeMeshType<Type, std::remove_cv_t<OtherType>>(DeclVal<Type>()))>;
		}
	};

	
	/* Statically typed conversion between access and buffer types. */
	template<typename InAccessType, typename InBufferType, bool bAllowSubstreamAccess>
	struct TRealtimeMeshStreamDataAccessor
	{
		using AccessTypeTraits = TRealtimeMeshStreamDataAccessorTypeTraits<InAccessType>;
		using BufferTypeTraits = TRealtimeMeshStreamDataAccessorTypeTraits<InBufferType>;

		using AccessType = typename AccessTypeTraits::Type;
		using BufferType = typename BufferTypeTraits::Type;

		using AccessElementType = typename AccessTypeTraits::ElementType;
		using BufferElementType = typename BufferTypeTraits::ElementType;
		
		static_assert(!AccessTypeTraits::IsVoid, "AccessType cannot be void.");
		static_assert(!BufferTypeTraits::IsVoid, "BufferType cannot be void.");
		static_assert(BufferTypeTraits::NumElements == AccessTypeTraits::NumElements, "Buffer and Access types must have the same number of elements.");
		static_assert(AccessTypeTraits::template IsConvertibleTo<typename BufferTypeTraits::Type>(), "Conversion handler for this type is not implemented.");
		static_assert(BufferTypeTraits::template IsConvertibleTo<typename AccessTypeTraits::Type>(), "Conversion handler for this type is not implemented.");
		
		struct TContextWithoutSubstream
		{
			typename TCopyQualifiersFromTo<InAccessType, FRealtimeMeshStream>::Type& Stream;
		};
		struct TContextWithSubstream
		{
			typename TCopyQualifiersFromTo<InAccessType, FRealtimeMeshStream>::Type& Stream;
			int32 ElementOffset;
		};

		using TContext = std::conditional_t<bAllowSubstreamAccess, TContextWithSubstream, TContextWithoutSubstream>;
		
		static TContext InitializeContext(typename TCopyQualifiersFromTo<InAccessType, FRealtimeMeshStream>::Type& Stream, int32 ElementOffset)
		{
			checkf(Stream.GetLayout().GetElementType() == GetRealtimeMeshBufferLayout<BufferType>().GetElementType(), TEXT("Supplied stream not correct format for builder."));
			
			if constexpr (bAllowSubstreamAccess)
			{
				checkf(Stream.GetLayout().GetNumElements() >= AccessTypeTraits::NumElements + ElementOffset, TEXT("Substream section is outside of the supplied stream."));
				return TContext { Stream, ElementOffset * Stream.GetElementStride() };
			}
			else
			{
				checkf(ElementOffset == 0, TEXT("Cannot read elements with offset using this accessor."));
				return TContext { Stream };
			}
		}
		
		static AccessType GetBufferValue(const TContext& Context, int32 Index)
		{
			if constexpr (bAllowSubstreamAccess)
			{
				BufferType StreamData = *reinterpret_cast<const BufferType*>(Context.Stream.GetDataRawAtVertex(Index) + Context.ElementOffset);
				return ConvertRealtimeMeshType<BufferType, AccessType>(StreamData);
			}
			else
			{
				BufferType StreamData = *reinterpret_cast<const BufferType*>(Context.Stream.GetDataRawAtVertex(Index));
				return ConvertRealtimeMeshType<BufferType, AccessType>(StreamData);				
			}
		}
		static void SetBufferValue(const TContext& Context, int32 Index, const AccessType& InValue)
		{
			if constexpr (bAllowSubstreamAccess)
			{
				BufferType StreamData = ConvertRealtimeMeshType<AccessType, BufferType>(InValue);
				*reinterpret_cast<BufferType*>(Context.Stream.GetDataRawAtVertex(Index) + Context.ElementOffset) = StreamData;
			}
			else
			{
				BufferType StreamData = ConvertRealtimeMeshType<AccessType, BufferType>(InValue);
				*reinterpret_cast<BufferType*>(Context.Stream.GetDataRawAtVertex(Index)) = StreamData;		
			}
		}
		static AccessElementType GetElementValue(const TContext& Context, int32 Index, int32 ElementIndex)
		{
			if constexpr (bAllowSubstreamAccess)
			{
				BufferElementType StreamData = *reinterpret_cast<const BufferElementType*>(Context.Stream.GetDataRawAtVertex(Index) + Context.ElementOffset + Context.Stream.GetElementStride() * ElementIndex);
				return ConvertRealtimeMeshType<BufferElementType, AccessElementType>(StreamData);
			}
			else
			{
				BufferElementType StreamData = *reinterpret_cast<const BufferElementType*>(Context.Stream.GetDataRawAtVertex(Index) + Context.Stream.GetElementStride() * ElementIndex);
				return ConvertRealtimeMeshType<BufferElementType, AccessElementType>(StreamData);				
			}
		}
		static void SetElementValue(const TContext& Context, int32 Index, int32 ElementIndex, const AccessElementType& InValue)
		{
			if constexpr (bAllowSubstreamAccess)
			{
				BufferElementType StreamData = ConvertRealtimeMeshType<AccessElementType, BufferElementType>(InValue);
				*reinterpret_cast<BufferElementType*>(Context.Stream.GetDataRawAtVertex(Index) + Context.ElementOffset + Context.Stream.GetElementStride() * ElementIndex) = StreamData;
			}
			else
			{
				BufferElementType StreamData = ConvertRealtimeMeshType<AccessElementType, BufferElementType>(InValue);
				*reinterpret_cast<BufferElementType*>(Context.Stream.GetDataRawAtVertex(Index) + Context.Stream.GetElementStride() * ElementIndex) = StreamData;		
			}
		}
	};
	
	/* Access type matches buffer type: direct reads/writes, no conversion. */
	template<typename InStreamType, bool bAllowSubstreamAccess>
	struct TRealtimeMeshStreamDataAccessor<InStreamType, InStreamType, bAllowSubstreamAccess>
	{
		using StreamTypeTraits = TRealtimeMeshStreamDataAccessorTypeTraits<InStreamType>;

		using StreamType = typename StreamTypeTraits::Type;
		using StreamElementType = typename StreamTypeTraits::ElementType;
		
		static_assert(!StreamTypeTraits::IsVoid, "AccessType cannot be void.");
		
		struct TContextWithoutSubstream
		{
			typename TCopyQualifiersFromTo<InStreamType, FRealtimeMeshStream>::Type& Stream;
		};
		struct TContextWithSubstream
		{
			typename TCopyQualifiersFromTo<InStreamType, FRealtimeMeshStream>::Type& Stream;
			int32 ElementOffset;
		};

		using TContext = std::conditional_t<bAllowSubstreamAccess, TContextWithSubstream, TContextWithoutSubstream>;
		
		static TContext InitializeContext(typename TCopyQualifiersFromTo<InStreamType, FRealtimeMeshStream>::Type& Stream, int32 ElementOffset)
		{			
			if constexpr (bAllowSubstreamAccess)
			{
				checkf(Stream.GetLayout().GetNumElements() >= StreamTypeTraits::NumElements + ElementOffset, TEXT("Substream section is outside of the supplied stream."));
				return TContext { Stream, ElementOffset * Stream.GetElementStride() };
			}
			else
			{
				checkf(ElementOffset == 0, TEXT("Cannot read elements with offset using this accessor."));
				return TContext { Stream };
			}
		}
		
		static StreamType GetBufferValue(const TContext& Context, int32 Index)
		{
			if constexpr (bAllowSubstreamAccess)
			{
				return *reinterpret_cast<const StreamType*>(Context.Stream.GetDataRawAtVertex(Index) + Context.ElementOffset);
			}
			else
			{
				return *reinterpret_cast<const StreamType*>(Context.Stream.GetDataRawAtVertex(Index));		
			}
		}
		static void SetBufferValue(const TContext& Context, int32 Index, const StreamType& InValue)
		{
			if constexpr (bAllowSubstreamAccess)
			{
				*reinterpret_cast<StreamType*>(Context.Stream.GetDataRawAtVertex(Index) + Context.ElementOffset) = InValue;
			}
			else
			{
				*reinterpret_cast<StreamType*>(Context.Stream.GetDataRawAtVertex(Index)) = InValue;		
			}
		}
		static StreamElementType GetElementValue(const TContext& Context, int32 Index, int32 ElementIndex)
		{
			if constexpr (bAllowSubstreamAccess)
			{
				return *reinterpret_cast<const StreamElementType*>(Context.Stream.GetDataRawAtVertex(Index) + Context.ElementOffset + Context.Stream.GetElementStride() * ElementIndex);
			}
			else
			{
				return *reinterpret_cast<const StreamElementType*>(Context.Stream.GetDataRawAtVertex(Index) + Context.Stream.GetElementStride() * ElementIndex);
			}
		}
		static void SetElementValue(const TContext& Context, int32 Index, int32 ElementIndex, const StreamElementType& InValue)
		{
			if constexpr (bAllowSubstreamAccess)
			{
				*reinterpret_cast<StreamElementType*>(Context.Stream.GetDataRawAtVertex(Index) + Context.ElementOffset + Context.Stream.GetElementStride() * ElementIndex) = InValue;
			}
			else
			{
				*reinterpret_cast<StreamElementType*>(Context.Stream.GetDataRawAtVertex(Index) + Context.Stream.GetElementStride() * ElementIndex) = InValue;		
			}
		}
	};
	
	/* Runtime conversion from a stream whose type is only known at runtime. */
	template<typename InAccessType, bool bAllowSubstreamAccess>
	struct TRealtimeMeshStreamDataAccessor<InAccessType, void, bAllowSubstreamAccess>
	{
		using AccessTypeTraits = TRealtimeMeshStreamDataAccessorTypeTraits<InAccessType>;

		using AccessType = typename AccessTypeTraits::Type;
		using AccessElementType = typename AccessTypeTraits::ElementType;
		
		static_assert(!AccessTypeTraits::IsVoid, "AccessType cannot be void.");

		// Rows can be copied as raw bytes when the stream holds exactly the access type.
		static constexpr bool bCanAccessDirectly = sizeof(AccessType) == AccessTypeTraits::NumElements * sizeof(AccessElementType);
		
		struct TContextWithoutSubstream
		{
			typename TCopyQualifiersFromTo<InAccessType, FRealtimeMeshStream>::Type& Stream;
			FRealtimeMeshElementConverterHandle ReadConverter;
			FRealtimeMeshElementConverterHandle WriteConverter;
			bool bDirectAccess;
		};
		struct TContextWithSubstream
		{
			typename TCopyQualifiersFromTo<InAccessType, FRealtimeMeshStream>::Type& Stream;
			FRealtimeMeshElementConverterHandle ReadConverter;
			FRealtimeMeshElementConverterHandle WriteConverter;
			bool bDirectAccess;
			int32 ElementOffset;
		};

		using TContext = std::conditional_t<bAllowSubstreamAccess, TContextWithSubstream, TContextWithoutSubstream>;
		
		static TContext InitializeContext(typename TCopyQualifiersFromTo<InAccessType, FRealtimeMeshStream>::Type& Stream, int32 ElementOffset)
		{			
			const FRealtimeMeshElementType StreamElementTypeDef = Stream.GetLayout().GetElementType();
			const FRealtimeMeshElementType AccessElementTypeDef = GetRealtimeMeshBufferLayout<AccessType>().GetElementType();

			FRealtimeMeshElementConverterHandle ReadConverter = FRealtimeMeshTypeConversionUtilities::FindTypeConverter(StreamElementTypeDef, AccessElementTypeDef);
			FRealtimeMeshElementConverterHandle WriteConverter = FRealtimeMeshTypeConversionUtilities::FindTypeConverter(AccessElementTypeDef, StreamElementTypeDef);
			check(ReadConverter.IsValid());
			check(WriteConverter.IsValid());

			const bool bDirectAccess = bCanAccessDirectly && ReadConverter.IsIdentity() && WriteConverter.IsIdentity()
				&& Stream.GetElementStride() == static_cast<int32>(sizeof(AccessElementType));

			if constexpr (bAllowSubstreamAccess)
			{
				checkf(Stream.GetLayout().GetNumElements() >= AccessTypeTraits::NumElements + ElementOffset, TEXT("Substream section is outside of the supplied stream."));
				return TContext
				{
					Stream,
					MoveTemp(ReadConverter),
					MoveTemp(WriteConverter),
					bDirectAccess,
					ElementOffset * Stream.GetElementStride()
				};
			}
			else
			{
				checkf(ElementOffset == 0, TEXT("Cannot read elements with offset using this accessor."));
				return TContext
				{
					Stream,
					MoveTemp(ReadConverter),
					MoveTemp(WriteConverter),
					bDirectAccess
				};
			}
		}

		static FORCEINLINE auto* GetRowPtr(const TContext& Context, int32 Index)
		{
			if constexpr (bAllowSubstreamAccess)
			{
				return Context.Stream.GetDataRawAtVertex(Index) + Context.ElementOffset;
			}
			else
			{
				return Context.Stream.GetDataRawAtVertex(Index);
			}
		}
		
		static AccessType GetBufferValue(const TContext& Context, int32 Index)
		{
			const void* DataPtr = GetRowPtr(Context, Index);
			TTypeCompatibleBytes<AccessType> Result;
			if constexpr (bCanAccessDirectly)
			{
				if (Context.bDirectAccess)
				{
					FMemory::Memcpy(&Result, DataPtr, sizeof(AccessType));
					return *Result.GetTypedPtr();
				}
			}
			Context.ReadConverter.ConvertContiguousArray(DataPtr, &Result, AccessTypeTraits::NumElements);
			return *Result.GetTypedPtr();
		}
		static void SetBufferValue(const TContext& Context, int32 Index, const AccessType& InValue)
		{
			void* DataPtr = GetRowPtr(Context, Index);
			if constexpr (bCanAccessDirectly)
			{
				if (Context.bDirectAccess)
				{
					FMemory::Memcpy(DataPtr, &InValue, sizeof(AccessType));
					return;
				}
			}
			Context.WriteConverter.ConvertContiguousArray(&InValue, DataPtr, AccessTypeTraits::NumElements);
		}
		// Converts the whole span in one call when source and destination rows are tightly packed with no
		// substream offset. Returns false otherwise; the caller then falls back to per-row conversion.
		static bool SetBufferRange(const TContext& Context, int32 StartIndex, const AccessType* Elements, int32 Count)
		{
			constexpr uint32 NumElements = AccessTypeTraits::NumElements;

			if constexpr (!bCanAccessDirectly)
			{
				return false;
			}
			else
			{
				if constexpr (bAllowSubstreamAccess)
				{
					if (Context.ElementOffset != 0)
					{
						return false;
					}
				}

				if (Context.Stream.GetStride() != Context.Stream.GetElementStride() * static_cast<int32>(NumElements))
				{
					return false;
				}

				if (Context.bDirectAccess)
				{
					FMemory::Memcpy(Context.Stream.GetDataRawAtVertex(StartIndex), Elements, sizeof(AccessType) * static_cast<SIZE_T>(Count));
				}
				else
				{
					Context.WriteConverter.ConvertContiguousArray(Elements, Context.Stream.GetDataRawAtVertex(StartIndex), NumElements * static_cast<uint32>(Count));
				}
				return true;
			}
		}
		static AccessElementType GetElementValue(const TContext& Context, int32 Index, int32 ElementIndex)
		{
			const void* DataPtr = GetRowPtr(Context, Index) + Context.Stream.GetElementStride() * ElementIndex;
			TTypeCompatibleBytes<AccessElementType> Result;
			if (Context.bDirectAccess)
			{
				FMemory::Memcpy(&Result, DataPtr, sizeof(AccessElementType));
			}
			else
			{
				Context.ReadConverter.ConvertSingleElement(DataPtr, &Result);
			}
			return *Result.GetTypedPtr();
		}
		static void SetElementValue(const TContext& Context, int32 Index, int32 ElementIndex, const AccessElementType& InValue)
		{
			void* DataPtr = GetRowPtr(Context, Index) + Context.Stream.GetElementStride() * ElementIndex;
			if (Context.bDirectAccess)
			{
				FMemory::Memcpy(DataPtr, &InValue, sizeof(AccessElementType));
			}
			else
			{
				Context.WriteConverter.ConvertSingleElement(&InValue, DataPtr);
			}
		}
	};



	
	
	
	// InContextAccessType is the access type of the builder the accessor reads through; it differs
	// from InAccessType when a builder hands out a read-only accessor (InAccessType const).
	template<typename InAccessType, typename InBufferType, bool bAllowSubstreamAccess = false, typename InContextAccessType = InAccessType>
	struct TRealtimeMeshElementAccessor
	{	
		using SizeType = FRealtimeMeshStream::SizeType;

		using AccessTypeTraits = TRealtimeMeshStreamDataAccessorTypeTraits<InAccessType>;
		using BufferTypeTraits = TRealtimeMeshStreamDataAccessorTypeTraits<InBufferType>;

		using AccessType = typename AccessTypeTraits::Type;
		using BufferType = typename BufferTypeTraits::Type;

		using AccessElementType = typename AccessTypeTraits::ElementType;
		using BufferElementType = typename BufferTypeTraits::ElementType;

		static constexpr int32 NumElements = AccessTypeTraits::NumElements;
		static constexpr bool IsSingleElement = NumElements == 1;
		static constexpr bool IsWritable = !AccessTypeTraits::IsConst;

		using StreamDataAccessor = TRealtimeMeshStreamDataAccessor<InContextAccessType, InBufferType, bAllowSubstreamAccess>;

		template<typename RetVal, typename Dummy>
		using TEnableIfWritable = std::enable_if_t<sizeof(Dummy) && IsWritable, RetVal>;
		
	private:
		const typename StreamDataAccessor::TContext& Context;
		SizeType RowIndex;
		SizeType ElementIdx;

	public:
		TRealtimeMeshElementAccessor(const typename StreamDataAccessor::TContext& InContext, SizeType InRowIndex, SizeType InElementIndex)
			: Context(InContext)
			, RowIndex(InRowIndex)
			, ElementIdx(InElementIndex)
		{
			checkSlow(InElementIndex >= 0 && InElementIndex < NumElements);
		}

		AccessElementType GetValue() const
		{
			return StreamDataAccessor::GetElementValue(Context, RowIndex, ElementIdx);
		}
		
		template <typename U = AccessElementType>
		FORCEINLINE TEnableIfWritable<void, U> SetValue(const AccessElementType& InNewValue)
		{			
			StreamDataAccessor::SetElementValue(Context, RowIndex, ElementIdx, InNewValue);
		}
		
		FORCEINLINE operator AccessElementType() const
		{
			return GetValue();
		}
		
		template <typename U = AccessElementType>
		FORCEINLINE TEnableIfWritable<TRealtimeMeshElementAccessor&, U> operator=(const AccessElementType& InNewValue)
		{
			SetValue(InNewValue);
			return *this;
		}		

#define DEFINE_BINARY_OPERATOR_VARIATIONS(ret, op) \
		FORCEINLINE friend ret operator op(const TRealtimeMeshElementAccessor& Left, const TRealtimeMeshElementAccessor& Right) { return Left.GetValue() op Right.GetValue(); } \
		FORCEINLINE friend ret operator op(const TRealtimeMeshElementAccessor& Left, const AccessElementType& Right) { return Left.GetValue() op Right; } \
		FORCEINLINE friend ret operator op(const AccessElementType& Left, const TRealtimeMeshElementAccessor& Right) { return Left op Right.GetValue(); }
		DEFINE_BINARY_OPERATOR_VARIATIONS(bool, ==)
		DEFINE_BINARY_OPERATOR_VARIATIONS(bool, !=)
		DEFINE_BINARY_OPERATOR_VARIATIONS(bool, <)
		DEFINE_BINARY_OPERATOR_VARIATIONS(bool, >)
		DEFINE_BINARY_OPERATOR_VARIATIONS(bool, <=)
		DEFINE_BINARY_OPERATOR_VARIATIONS(bool, >=)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessElementType, +)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessElementType, -)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessElementType, *)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessElementType, /)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessElementType, %)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessElementType, &)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessElementType, |)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessElementType, ^)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessElementType, <<)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessElementType, >>)
#undef DEFINE_BINARY_OPERATOR_VARIATIONS
		
#define DEFINE_BINARY_OPERATOR_VARIATIONS(op, simpleop) \
		template <typename U = AccessElementType> \
		FORCEINLINE TEnableIfWritable<TRealtimeMeshElementAccessor&, U> operator op(const AccessElementType& Right) { SetValue(GetValue() simpleop Right); return *this; } \
		template <typename U = AccessElementType> \
		FORCEINLINE TEnableIfWritable<TRealtimeMeshElementAccessor&, U> operator op(const TRealtimeMeshElementAccessor& Right) { SetValue(GetValue() simpleop Right.GetValue()); return *this; }
		DEFINE_BINARY_OPERATOR_VARIATIONS(+=, +)
		DEFINE_BINARY_OPERATOR_VARIATIONS(-=, -)
		DEFINE_BINARY_OPERATOR_VARIATIONS(*=, *)
		DEFINE_BINARY_OPERATOR_VARIATIONS(/=, /)
		DEFINE_BINARY_OPERATOR_VARIATIONS(%=, %)
		DEFINE_BINARY_OPERATOR_VARIATIONS(&=, &)
		DEFINE_BINARY_OPERATOR_VARIATIONS(|=, |)
		DEFINE_BINARY_OPERATOR_VARIATIONS(^=, ^)
		DEFINE_BINARY_OPERATOR_VARIATIONS(<<=, <<)
		DEFINE_BINARY_OPERATOR_VARIATIONS(>>=, >>)
#undef DEFINE_BINARY_OPERATOR_VARIATIONS
	};
	
	template<typename InAccessType, typename InBufferType, bool bAllowSubstreamAccess = false, typename InContextAccessType = InAccessType>
	struct TRealtimeMeshIndexedBufferAccessor
	{
	public:
		using SizeType = FRealtimeMeshStream::SizeType;

		using AccessTypeTraits = TRealtimeMeshStreamDataAccessorTypeTraits<InAccessType>;
		using BufferTypeTraits = TRealtimeMeshStreamDataAccessorTypeTraits<InBufferType>;

		using AccessType = typename AccessTypeTraits::Type;
		using BufferType = typename BufferTypeTraits::Type;

		using AccessElementType = typename AccessTypeTraits::ElementType;
		using BufferElementType = typename BufferTypeTraits::ElementType;

		static constexpr int32 NumElements = AccessTypeTraits::NumElements;
		static constexpr bool IsSingleElement = NumElements == 1;
		static constexpr bool IsWritable = !AccessTypeTraits::IsConst;

		using StreamDataAccessor = TRealtimeMeshStreamDataAccessor<InContextAccessType, InBufferType, bAllowSubstreamAccess>;

		template<typename RetVal, typename Dummy>
		using TEnableIfWritable = std::enable_if_t<sizeof(Dummy) && IsWritable, RetVal>;

		using ElementAccessor = TRealtimeMeshElementAccessor<InAccessType, InBufferType, bAllowSubstreamAccess, InContextAccessType>;
		using ConstElementAccessor = TRealtimeMeshElementAccessor<const InAccessType, InBufferType, bAllowSubstreamAccess, InContextAccessType>;
		
	protected:
		const typename StreamDataAccessor::TContext& Context;
		SizeType RowIndex;

	public:
		TRealtimeMeshIndexedBufferAccessor(const typename StreamDataAccessor::TContext& InContext, int32 InRowIndex)
			: Context(InContext)
			, RowIndex(InRowIndex)
		{			
		}
		FORCEINLINE SizeType GetIndex() const { return RowIndex; }
		FORCEINLINE operator AccessType() const { return Get(); }
		
		FORCEINLINE AccessType Get() const
		{
			return StreamDataAccessor::GetBufferValue(Context, RowIndex);
		}
		
		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<TRealtimeMeshIndexedBufferAccessor&, U> Set(const AccessType& NewValue)
		{
			StreamDataAccessor::SetBufferValue(Context, RowIndex, NewValue);
			return *this;
		}
		
		FORCEINLINE ConstElementAccessor GetElement(SizeType ElementIdx) const
		{
			return ConstElementAccessor(Context, RowIndex, ElementIdx);
		}
		
		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<ElementAccessor, U> GetElement(SizeType ElementIdx)
		{
			return ElementAccessor(Context, RowIndex, ElementIdx);
		}
		
		template <typename U = AccessElementType>
		FORCEINLINE TEnableIfWritable<TRealtimeMeshIndexedBufferAccessor&, U> SetElement(SizeType ElementIdx, const AccessElementType& NewElementValue)
		{
			GetElement(ElementIdx) = NewElementValue;
			return *this;
		}

		FORCEINLINE ConstElementAccessor operator[](SizeType ElementIdx) const
		{
			return GetElement(ElementIdx);
		}
		
		template <typename U = AccessElementType>
		FORCEINLINE TEnableIfWritable<ElementAccessor, U> operator[](SizeType ElementIdx)
		{
			return GetElement(ElementIdx);
		}
	
		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<TRealtimeMeshIndexedBufferAccessor&, U> operator=(const AccessType& InNewValue)
		{
			Set(InNewValue);
			return *this;
		}		
	

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<TRealtimeMeshIndexedBufferAccessor&, U> SetRange(SizeType StartElementIdx, TArrayView<const AccessElementType> Elements)
		{
			checkSlow(StartElementIdx >= 0 && StartElementIdx <= NumElements);
			// Clamp so we never write past the end of the row.
			const int32 NumElementsToCopy = FMath::Min(Elements.Num(), NumElements - StartElementIdx);
			for (int32 ElementIdx = 0; ElementIdx < NumElementsToCopy; ++ElementIdx)
			{
				SetElement(StartElementIdx + ElementIdx, Elements[ElementIdx]);
			}
			return *this;
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<TRealtimeMeshIndexedBufferAccessor&, U> SetAll(TArrayView<const AccessElementType> Elements)
		{
			return SetRange<U>(0, Elements);
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<TRealtimeMeshIndexedBufferAccessor&, U> SetRange(SizeType StartElementIdx, std::initializer_list<AccessElementType> Elements)
		{
			return SetRange<U>(StartElementIdx, MakeArrayView(Elements));
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<TRealtimeMeshIndexedBufferAccessor&, U> SetAll(std::initializer_list<AccessElementType> Elements)
		{
			return SetRange<U>(0, MakeArrayView(Elements));
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<TRealtimeMeshIndexedBufferAccessor&, U> SetRange(SizeType StartElementIdx, const TArray<AccessElementType>& Elements)
		{
			return SetRange<U>(StartElementIdx, MakeArrayView(Elements));
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<TRealtimeMeshIndexedBufferAccessor&, U> SetAll(const TArray<AccessElementType>& Elements)
		{
			return SetRange<U>(0, MakeArrayView(Elements));
		}

#define DEFINE_BINARY_OPERATOR_VARIATIONS(ret, op) \
		FORCEINLINE friend ret operator op(const TRealtimeMeshIndexedBufferAccessor& Left, const TRealtimeMeshIndexedBufferAccessor& Right) { return Left.Get() op Right.Get(); } \
		FORCEINLINE friend ret operator op(const TRealtimeMeshIndexedBufferAccessor& Left, const AccessType& Right) { return Left.Get() op Right; } \
		FORCEINLINE friend ret operator op(const AccessType& Left, const TRealtimeMeshIndexedBufferAccessor& Right) { return Left op Right.Get(); }
		DEFINE_BINARY_OPERATOR_VARIATIONS(bool, ==)
		DEFINE_BINARY_OPERATOR_VARIATIONS(bool, !=)
		DEFINE_BINARY_OPERATOR_VARIATIONS(bool, <)
		DEFINE_BINARY_OPERATOR_VARIATIONS(bool, >)
		DEFINE_BINARY_OPERATOR_VARIATIONS(bool, <=)
		DEFINE_BINARY_OPERATOR_VARIATIONS(bool, >=)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessType, +)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessType, -)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessType, *)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessType, /)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessType, %)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessType, &)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessType, |)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessType, ^)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessType, <<)
		DEFINE_BINARY_OPERATOR_VARIATIONS(AccessType, >>)
#undef DEFINE_BINARY_OPERATOR_VARIATIONS
		
#define DEFINE_BINARY_OPERATOR_VARIATIONS(op, simpleop) \
		template <typename U = AccessType> \
		FORCEINLINE TEnableIfWritable<TRealtimeMeshIndexedBufferAccessor&, U> operator op(const AccessType& Right) { Set(Get() simpleop Right); return *this; } \
		template <typename U = AccessType> \
		FORCEINLINE TEnableIfWritable<TRealtimeMeshIndexedBufferAccessor&, U> operator op(const TRealtimeMeshIndexedBufferAccessor& Right) { Set(Get() simpleop Right.Get()); return *this; }
		DEFINE_BINARY_OPERATOR_VARIATIONS(+=, +)
		DEFINE_BINARY_OPERATOR_VARIATIONS(-=, -)
		DEFINE_BINARY_OPERATOR_VARIATIONS(*=, *)
		DEFINE_BINARY_OPERATOR_VARIATIONS(/=, /)
		DEFINE_BINARY_OPERATOR_VARIATIONS(%=, %)
		DEFINE_BINARY_OPERATOR_VARIATIONS(&=, &)
		DEFINE_BINARY_OPERATOR_VARIATIONS(|=, |)
		DEFINE_BINARY_OPERATOR_VARIATIONS(^=, ^)
		DEFINE_BINARY_OPERATOR_VARIATIONS(<<=, <<)
		DEFINE_BINARY_OPERATOR_VARIATIONS(>>=, >>)
#undef DEFINE_BINARY_OPERATOR_VARIATIONS	
	};





	template <typename InAccessType, typename InBufferType, bool bAllowSubstreamAccess>
	struct TRealtimeMeshStreamBuilderBase
	{
	public:
		using SizeType = FRealtimeMeshStream::SizeType;

		using AccessTypeTraits = TRealtimeMeshStreamDataAccessorTypeTraits<InAccessType>;
		using BufferTypeTraits = TRealtimeMeshStreamDataAccessorTypeTraits<InBufferType>;

		using AccessType = typename AccessTypeTraits::Type;
		using BufferType = typename BufferTypeTraits::Type;

		using AccessElementType = typename AccessTypeTraits::ElementType;
		using BufferElementTypeT = typename BufferTypeTraits::ElementType;

		static constexpr int32 NumElements = AccessTypeTraits::NumElements;
		static constexpr bool IsSingleElement = NumElements == 1;
		static constexpr bool IsWritable = !AccessTypeTraits::IsConst;

		using StreamDataAccessor = TRealtimeMeshStreamDataAccessor<InAccessType, InBufferType, bAllowSubstreamAccess>;

		template<typename RetVal, typename Dummy>
		using TEnableIfWritable = std::enable_if_t<sizeof(Dummy) && IsWritable, RetVal>;

		using ElementAccessor = TRealtimeMeshElementAccessor<InAccessType, InBufferType, bAllowSubstreamAccess>;
		using ConstElementAccessor = TRealtimeMeshElementAccessor<const InAccessType, InBufferType, bAllowSubstreamAccess, InAccessType>;

		using RowAccessor = TRealtimeMeshIndexedBufferAccessor<InAccessType, InBufferType, bAllowSubstreamAccess>;
		using ConstRowAccessor = TRealtimeMeshIndexedBufferAccessor<const InAccessType, InBufferType, bAllowSubstreamAccess, InAccessType>;
	protected:
		typename StreamDataAccessor::TContext Context;

	public:
		TRealtimeMeshStreamBuilderBase(typename TCopyQualifiersFromTo<InAccessType, FRealtimeMeshStream>::Type& InStream, int32 ElementOffset = 0)
			: Context(StreamDataAccessor::InitializeContext(InStream, ElementOffset))
		{
			if constexpr (!std::is_void_v<BufferType>)
			{
				checkf(InStream.GetLayout().GetElementType() == GetRealtimeMeshBufferLayout<BufferType>().GetElementType(),
					TEXT("Supplied stream not correct format for builder."));
			}
			checkf(bAllowSubstreamAccess || ElementOffset == 0, TEXT("Cannot offset element within stream without substream access enabled."));
			checkf(GetRealtimeMeshBufferLayout<AccessType>().GetNumElements() + ElementOffset <= InStream.GetLayout().GetNumElements(),
				TEXT("Substream section is outside of the supplied stream."));
		}
		
		TRealtimeMeshStreamBuilderBase(const TRealtimeMeshStreamBuilderBase&) = default;
		TRealtimeMeshStreamBuilderBase& operator=(const TRealtimeMeshStreamBuilderBase&) = delete;
		TRealtimeMeshStreamBuilderBase(TRealtimeMeshStreamBuilderBase&&) = default;
		TRealtimeMeshStreamBuilderBase& operator=(TRealtimeMeshStreamBuilderBase&&) = delete;

		FORCEINLINE const FRealtimeMeshStream& GetStream() const { return Context.Stream; }
		
		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<FRealtimeMeshStream&, U> GetStream() { return Context.Stream; }
		FORCEINLINE const FRealtimeMeshBufferLayout& GetBufferLayout() const { return Context.Stream.GetLayout(); }

		FORCEINLINE SizeType Num() const { return Context.Stream.Num(); }

		FORCEINLINE SIZE_T GetAllocatedSize() const { return Context.Stream.GetAllocatedSize(); }
		FORCEINLINE SizeType GetSlack() const { return Context.Stream.GetSlack(); }
		FORCEINLINE bool IsValidIndex(SizeType Index) const { return Context.Stream.IsValidIndex(Index); }
		FORCEINLINE bool IsEmpty() const { return Context.Stream.IsEmpty(); }
		FORCEINLINE SizeType Max() const { return Context.Stream.Max(); }





		

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<RowAccessor, U> AddUninitialized()
		{
			return RowAccessor(Context, Context.Stream.AddUninitialized());
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<SizeType, U> AddUninitialized(SizeType Count)
		{
			return Context.Stream.AddUninitialized(Count);
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<RowAccessor, U> AddZeroed(SizeType Count = 1)
		{
			return RowAccessor(Context, Context.Stream.AddZeroed(Count));
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> Shrink()
		{
			Context.Stream.Shrink();
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> Empty(SizeType ExpectedUseSize = 0, SizeType MaxSlack = 0)
		{
			Context.Stream.Empty(ExpectedUseSize, MaxSlack);			
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> Reserve(SizeType Number)
		{
			Context.Stream.Reserve(Number);
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> SetNumUninitialized(SizeType NewNum)
		{
			Context.Stream.SetNumUninitialized(NewNum);
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> SetNumZeroed(SizeType NewNum)
		{
			Context.Stream.SetNumZeroed(NewNum);
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> SetNumWithFill(SizeType NewNum, const AccessType& FillValue)
		{
			const int32 StartIndex = Context.Stream.Num();
			Context.Stream.SetNumUninitialized(NewNum);
			for (int32 Index = StartIndex; Index < NewNum; Index++)
			{
				Edit(Index) = FillValue;
			}
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> RemoveAt(SizeType Index, SizeType Count = 1)
		{
			Context.Stream.RemoveAt(Index, Count);
		}

		FORCEINLINE AccessType GetValue(int32 Index) const
		{
			return StreamDataAccessor::GetBufferValue(Context, Index);
		}

		FORCEINLINE AccessElementType GetElementValue(SizeType Index, SizeType ElementIdx) const
		{
			checkSlow(ElementIdx >= 0 && ElementIdx < NumElements);
			return StreamDataAccessor::GetElementValue(Context, Index, ElementIdx);
		}
		
		FORCEINLINE ConstRowAccessor Get(SizeType Index) const
		{
			return ConstRowAccessor(Context, Index);
		}
		
		FORCEINLINE RowAccessor Get(SizeType Index)
		{
			return RowAccessor(Context, Index);
		}
		
		FORCEINLINE ConstRowAccessor operator[](int32 Index) const
		{
			return Get(Index);
		}
		
		FORCEINLINE RowAccessor operator[](int32 Index)
		{
			return Get(Index);
		}
		
		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<RowAccessor, U> Add()
		{
			return AddUninitialized().Set(AccessType());
		}
		
		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<SizeType, U> Add(const AccessType& Entry)
		{
			return AddUninitialized().Set(Entry).GetIndex();
		}
		
				
		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<SizeType, U> Emplace(TArrayView<AccessElementType> Elements)
		{
			return Add().SetAll(Elements).GetIndex();
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<SizeType, U> Emplace(const TArray<AccessElementType>& Elements)
		{
			return Emplace(MakeArrayView(Elements));
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<SizeType, U> Emplace(std::initializer_list<AccessElementType> Elements)
		{
			return Emplace(MakeArrayView(Elements));
		}

		

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<RowAccessor, U> Edit(SizeType Index)
		{
			return Get(Index);
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> Set(int32 Index, const AccessType& Entry)
		{
			Edit(Index) = Entry;
		}
		
		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> SetElements(int32 Index, TArrayView<AccessElementType> Elements)
		{			
			Edit(Index).SetAll(Elements);
		}
		
		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> SetElements(int32 Index, const TArray<AccessElementType>& Elements)
		{			
			Edit(Index).SetAll(MakeArrayView(Elements));
		}
		
		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> SetElements(int32 Index, std::initializer_list<AccessElementType> Elements)
		{			
			Edit(Index).SetAll(MakeArrayView(Elements));
		}
		
		

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> SetElement(int32 Index, int32 ElementIndex, const AccessElementType& Element)
		{
			Edit(Index).SetElement(ElementIndex, Element);
		}


		template <typename GeneratorFunc>
		FORCEINLINE TEnableIfWritable<void, GeneratorFunc> SetElementGenerator(int32 StartIndex, int32 Count, int32 ElementIndex, GeneratorFunc Generator)
		{
			ElementCheck(ElementIndex);
			if (Count <= 0)
			{
				return;
			}
			RangeCheck(StartIndex + Count - 1);
			for (int32 Index = 0; Index < Count; Index++)
			{
				Edit(StartIndex + Index).SetElement(ElementIndex, Generator(Index, StartIndex + Index));
			}
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> SetRange(int32 StartIndex, TArrayView<const AccessType> Elements)
		{
			if (Elements.Num() == 0)
			{
				return;
			}
			RangeCheck(StartIndex + Elements.Num() - 1);

			// Same type and one AccessType per row (the stride check rules out substreams): single memcpy.
			if constexpr (std::is_same_v<InAccessType, InBufferType>)
			{
				if (Context.Stream.GetStride() == sizeof(AccessType))
				{
					FMemory::Memcpy(Context.Stream.GetDataRawAtVertex(StartIndex), Elements.GetData(), sizeof(AccessType) * static_cast<size_t>(Elements.Num()));
					return;
				}
			}
			else if constexpr (std::is_same_v<InBufferType, void>)
			{
				if (StreamDataAccessor::SetBufferRange(Context, StartIndex, Elements.GetData(), Elements.Num()))
				{
					return;
				}
			}

			for (int32 Index = 0; Index < Elements.Num(); Index++)
			{
				StreamDataAccessor::SetBufferValue(Context, StartIndex + Index, Elements[Index]);
			}
		}

		template <typename InAllocatorType>
		FORCEINLINE TEnableIfWritable<void, InAllocatorType> SetRange(int32 StartIndex, const TArray<AccessType, InAllocatorType>& Elements)
		{
			SetRange(StartIndex, MakeArrayView(Elements));
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> SetRange(int32 StartIndex, AccessType* Elements, int32 Count)
		{
			SetRange(StartIndex, MakeArrayView(Elements, Count));
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> SetRange(int32 StartIndex, std::initializer_list<AccessType> Elements)
		{
			SetRange(StartIndex, MakeArrayView(Elements.begin(), Elements.size()));
		}

		template <typename GeneratorFunc>
		FORCEINLINE TEnableIfWritable<void, GeneratorFunc> SetGenerator(int32 StartIndex, int32 Count, GeneratorFunc Generator)
		{
			if (Count <= 0)
			{
				return;
			}
			RangeCheck(StartIndex + Count - 1);
			for (int32 Index = 0; Index < Count; Index++)
			{
				const int32 FinalIndex = StartIndex + Index;
				Edit(FinalIndex) = Invoke(Generator, Index, FinalIndex);
			}
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> Append(TArrayView<const AccessType> Elements)
		{
			const SizeType StartIndex = AddUninitialized(Elements.Num());
			SetRange(StartIndex, Elements);
		}

		template <typename InAllocatorType>
		FORCEINLINE TEnableIfWritable<void, InAllocatorType> Append(const TArray<AccessType, InAllocatorType>& Elements)
		{
			Append(MakeArrayView(Elements));
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> Append(AccessType* Elements, int32 Count)
		{
			Append(MakeArrayView(Elements, Count));
		}

		template <typename U = AccessType>
		FORCEINLINE TEnableIfWritable<void, U> Append(std::initializer_list<AccessType> Elements)
		{
			Append(MakeArrayView(Elements.begin(), Elements.size()));
		}

		template <typename GeneratorFunc>
		FORCEINLINE TEnableIfWritable<void, GeneratorFunc> AppendGenerator(int32 Count, GeneratorFunc Generator)
		{
			if (Count > 0)
			{
				const SizeType StartIndex = AddUninitialized<GeneratorFunc>(Count);
				SetGenerator<GeneratorFunc>(StartIndex, Count, Forward<GeneratorFunc>(Generator));
			}
		}

		


	protected:
		static FORCEINLINE void ElementCheck(int32 ElementIndex)
		{
			checkf((ElementIndex >= 0) & (ElementIndex < NumElements), TEXT("Element index out of bounds: %d from an element list of size %d"), ElementIndex,
			       NumElements); // & for one branch
		}
		
		FORCEINLINE void RangeCheck(SizeType Index) const
		{
			checkf((Index >= 0) & (Index < Num()), TEXT("Array index out of bounds: %lld from an array of size %lld"), static_cast<int64>(Index),
			       static_cast<int64>(Num())); // & for one branch
		}
	};



	template<typename InAccessType, typename InBufferType = InAccessType>
	using TRealtimeMeshStreamBuilder = TRealtimeMeshStreamBuilderBase<InAccessType, InBufferType, false>;
	
	template<typename InAccessType, typename InBufferType = InAccessType>
	using TRealtimeMeshStridedStreamBuilder = TRealtimeMeshStreamBuilderBase<InAccessType, InBufferType, true>;

	template <typename MeshBuilderType>
	struct TRealtimeMeshVertexBuilderLocal;


	

	/**
	 * Builder for standard mesh data, laid out for FLocalVertexFactory. Custom vertex factories may want
	 * their own builder built from the same stream-builder pieces.
	 * Compile-time typed only; for runtime layouts use FRealtimeMeshDynamicBuilder.
	 * @tparam IndexType Type used for an individual index, usually uint16 or uint32 for 16 or 32 bit indices respectively
	 * @tparam TangentElementType Type used for a single tangent, usually FPackedNormal or FPackedRGBA16N
	 * @tparam TexCoordElementType Type used for a single tex coord, usually FVector2f or FVector2DHalf
	 * @tparam NumTexCoords Number of texture coordinates to use, supported values are between 1 and 8
	 * @tparam PolyGroupIndexType Type used to index the polygroup, usually uint16, or uint32 for more polygroups
	 */
	template <typename IndexType = uint32, typename TangentElementType = FPackedNormal, typename TexCoordElementType = FVector2DHalf, int32 NumTexCoords = 1, typename PolyGroupIndexType = uint16>
	struct TRealtimeMeshBuilderLocal
	{
		static_assert(!std::is_void_v<IndexType>, "TRealtimeMeshBuilderLocal requires a concrete IndexType. For runtime layout, use FRealtimeMeshDynamicBuilder.");
		static_assert(!std::is_void_v<TangentElementType>, "TRealtimeMeshBuilderLocal requires a concrete TangentElementType. For runtime layout, use FRealtimeMeshDynamicBuilder.");
		static_assert(!std::is_void_v<TexCoordElementType>, "TRealtimeMeshBuilderLocal requires a concrete TexCoordElementType. For runtime layout, use FRealtimeMeshDynamicBuilder.");
		static_assert(!std::is_void_v<PolyGroupIndexType>, "TRealtimeMeshBuilderLocal requires a concrete PolyGroupIndexType. For runtime layout, use FRealtimeMeshDynamicBuilder.");

		using TriangleAccessType = TIndex3<uint32>;
		using TangentAccessType = TRealtimeMeshTangents<FVector4f>;
		using TexCoordAccessType = TRealtimeMeshTexCoords<FVector2f, NumTexCoords>;

		using TriangleStreamType = TIndex3<IndexType>;
		using TangentStreamType = TRealtimeMeshTangents<TangentElementType>;
		using TexCoordStreamType = TRealtimeMeshTexCoords<TexCoordElementType, NumTexCoords>;

		using TriangleStreamBuilder = TRealtimeMeshStreamBuilder<TriangleAccessType, TriangleStreamType>;
		using PositionStreamBuilder = TRealtimeMeshStreamBuilder<FVector3f, FVector3f>;
		using TangentStreamBuilder = TRealtimeMeshStreamBuilder<TangentAccessType, TangentStreamType>;
		using TexCoordStreamBuilder = TRealtimeMeshStridedStreamBuilder<TexCoordAccessType, TexCoordStreamType>;
		using ColorStreamBuilder = TRealtimeMeshStreamBuilder<FColor, FColor>;
		using PolyGroupStreamBuilder = TRealtimeMeshStreamBuilder<uint32, PolyGroupIndexType>;

		using VertexBuilder = TRealtimeMeshVertexBuilderLocal<TRealtimeMeshBuilderLocal>;
		using SizeType = PositionStreamBuilder::SizeType;

		static_assert(FRealtimeMeshBufferTypeTraits<TexCoordStreamType>::NumElements == NumTexCoords, "NumTexCoords must match the number of elements in the TexCoordStreamType");

	private:
		FRealtimeMeshStreamSet& Streams;

		PositionStreamBuilder Vertices;
		TOptional<TangentStreamBuilder> Tangents;
		TOptional<TexCoordStreamBuilder> TexCoords;
		TOptional<ColorStreamBuilder> Colors;

		TriangleStreamBuilder Triangles;
		TOptional<TriangleStreamBuilder> DepthOnlyTriangles;

		TOptional<PolyGroupStreamBuilder> TrianglePolyGroups;
		TOptional<PolyGroupStreamBuilder> DepthOnlyTrianglePolyGroups;

		// Keep each pool's streams size-locked for the builder's lifetime (unlinked on destruction).
		// Linkages are non-movable, so the builder is too.
		FRealtimeMeshStreamLinkage VerticesLinkage;
		FRealtimeMeshStreamLinkage TrianglesLinkage;
		FRealtimeMeshStreamLinkage DepthOnlyTrianglesLinkage;

		template <typename AccessLayout, typename DataLayout = AccessLayout, bool bAllowSubstreamAccess = false>
		TOptional<TRealtimeMeshStreamBuilderBase<AccessLayout, DataLayout, bAllowSubstreamAccess>> GetStreamBuilder(const FRealtimeMeshStreamKey& StreamKey,
			bool bCreateIfNotAvailable = false, const FRealtimeMeshBufferLayout& DefaultLayout = FRealtimeMeshBufferLayout::Invalid, bool bForceConvertToDefaultType = false)
		{			
			if (auto* ExistingStream = Streams.Find(StreamKey))
			{
				const FRealtimeMeshStreamSchema* Schema = FRealtimeMeshStreamSchema::Find(StreamKey);
				if (Schema && Schema->Domain == ERealtimeMeshStreamRowDomain::TriangleIndices)
				{
					// One index per row is laid out as the three per row the builder accesses.
					FRealtimeMeshStreamSchema::NormalizeTriangleIndices(*ExistingStream);
				}
				if constexpr (!std::is_void_v<DataLayout>)
				{
					// A layout valid for the key but in another element type is converted to the
					// builder's own type when a converter exists; otherwise it is left as it is and
					// the checks below fail.
					const FRealtimeMeshElementType BuilderType = GetRealtimeMeshBufferLayout<DataLayout>().GetElementType();
					const FRealtimeMeshElementType StoredType = ExistingStream->GetLayout().GetElementType();
					if (StoredType != BuilderType && Schema && Schema->AcceptsLayout(ExistingStream->GetLayout())
						&& FRealtimeMeshTypeConversionUtilities::CanConvert(StoredType, BuilderType))
					{
						ExistingStream->ConvertTo(FRealtimeMeshBufferLayout(BuilderType, ExistingStream->GetNumElements()));
					}
				}

				if constexpr (bAllowSubstreamAccess && !std::is_void_v<DataLayout>)
				{
					// The stream may carry more elements than the builder accesses (e.g. extra tex coord channels).
					check(ExistingStream->GetLayout().GetElementType() == GetRealtimeMeshBufferLayout<DataLayout>().GetElementType());
					check(ExistingStream->GetNumElements() >= GetRealtimeMeshBufferLayout<DataLayout>().GetNumElements());
				}
				else if constexpr (std::is_same_v<AccessLayout, DataLayout>)
				{
					check(GetRealtimeMeshBufferLayout<AccessLayout>() == DefaultLayout || DefaultLayout == FRealtimeMeshBufferLayout::Invalid);
					check(ExistingStream->IsOfType(GetRealtimeMeshBufferLayout<AccessLayout>()));
				}
				else if constexpr (!std::is_same_v<DataLayout, void>)
				{
					check(ExistingStream->template IsOfType<DataLayout>());
				}
				else
				{
					if (bAllowSubstreamAccess)
					{
						const FRealtimeMeshElementType FromType = ExistingStream->GetLayout().GetElementType();
						const FRealtimeMeshElementType ToType = GetRealtimeMeshBufferLayout<AccessLayout>().GetElementType();
						check(FRealtimeMeshTypeConversionUtilities::CanConvert(FromType, ToType));
						check(FRealtimeMeshTypeConversionUtilities::CanConvert(ToType, FromType));
						check(GetRealtimeMeshBufferLayout<AccessLayout>().GetNumElements() <= ExistingStream->GetNumElements());
					}
					else
					{
						check(ExistingStream->template CanConvertTo<AccessLayout>());
					}
				}

				if (bForceConvertToDefaultType && !ExistingStream->IsOfType(DefaultLayout))
				{
					ExistingStream->ConvertTo(DefaultLayout);
				}
				
				return TRealtimeMeshStreamBuilderBase<AccessLayout, DataLayout, bAllowSubstreamAccess>(*ExistingStream);
			}

			if (bCreateIfNotAvailable)
			{
				FRealtimeMeshBufferLayout FinalLayout;
				if constexpr (!std::is_void_v<DataLayout>)
				{
					FinalLayout = GetRealtimeMeshBufferLayout<DataLayout>();
					// With substream access a wider default layout of the same element type takes effect: the
					// builder reaches its own elements and the rest stay zeroed.
					if constexpr (bAllowSubstreamAccess)
					{
						if (DefaultLayout.IsValid() && DefaultLayout.GetElementType() == FinalLayout.GetElementType()
							&& DefaultLayout.GetNumElements() >= FinalLayout.GetNumElements())
						{
							FinalLayout = DefaultLayout;
						}
					}
				}
				else
				{
					FinalLayout = DefaultLayout;
				}
				FRealtimeMeshStream& NewStream = Streams.AddStream(StreamKey, FinalLayout);
				return TRealtimeMeshStreamBuilderBase<AccessLayout, DataLayout, bAllowSubstreamAccess>(NewStream);
			}
			
			return TOptional<TRealtimeMeshStreamBuilderBase<AccessLayout, DataLayout, bAllowSubstreamAccess>>();
		}

		// Rows the linkage adds to Stream take its key's default. Binding a stream the GPU can't draw
		// from logs once.
		static FRealtimeMeshStreamDefaultRowValue DefaultRowFor(const FRealtimeMeshStream& Stream)
		{
			const FRealtimeMeshStreamSchema& Schema = FRealtimeMeshStreamSchema::FindChecked(Stream.GetStreamKey());
			Schema.WarnIfNotDrawable(Stream.GetLayout());
			return Schema.GetDefaultRowValue(Stream.GetLayout());
		}

		// A disabled stream that stays in the set must stop following the pool's row count.
		template <typename StreamBuilderType>
		static void UnbindAndReset(FRealtimeMeshStreamLinkage& Linkage, TOptional<StreamBuilderType>& Builder)
		{
			if (Builder.IsSet())
			{
				if (Linkage.ContainsStream(Builder->GetStream()))
				{
					Linkage.RemoveStream(Builder->GetStream());
				}
				Builder.Reset();
			}
		}

	public:

		// Existing depth-only streams are picked up and kept growing with their own triangles, as data.
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		TRealtimeMeshBuilderLocal(FRealtimeMeshStreamSet& InExistingStreams)
			: Streams(InExistingStreams)
			, Vertices(GetStreamBuilder<FVector3f>(FRealtimeMeshStreams::Position, true, GetRealtimeMeshBufferLayout<FVector3f>())->GetStream())
			, Tangents(GetStreamBuilder<TangentAccessType, TangentStreamType>(FRealtimeMeshStreams::Tangents))
			, TexCoords(GetStreamBuilder<TexCoordAccessType, TexCoordStreamType, true>(FRealtimeMeshStreams::TexCoords))
			, Colors(GetStreamBuilder<FColor>(FRealtimeMeshStreams::Color))
			, Triangles(GetStreamBuilder<TriangleAccessType, TriangleStreamType>(FRealtimeMeshStreams::Triangles, true,
				GetRealtimeMeshBufferLayout<TriangleStreamType>())->GetStream())
			, DepthOnlyTriangles(GetStreamBuilder<TriangleAccessType, TriangleStreamType>(FRealtimeMeshStreams::DepthOnlyTriangles))
			, TrianglePolyGroups(GetStreamBuilder<uint32, PolyGroupIndexType>(FRealtimeMeshStreams::PolyGroups))
			, DepthOnlyTrianglePolyGroups(GetStreamBuilder<uint32, PolyGroupIndexType>(FRealtimeMeshStreams::DepthOnlyPolyGroups))
		{
			VerticesLinkage.BindStream(Vertices.GetStream(), DefaultRowFor(Vertices.GetStream()));
			if (Tangents.IsSet())
			{
				VerticesLinkage.BindStream(Tangents->GetStream(), DefaultRowFor(Tangents->GetStream()));
			}
			if (TexCoords.IsSet())
			{
				VerticesLinkage.BindStream(TexCoords->GetStream(), DefaultRowFor(TexCoords->GetStream()));
			}

			if (Colors.IsSet())
			{
				VerticesLinkage.BindStream(Colors->GetStream(), DefaultRowFor(Colors->GetStream()));
			}

			TrianglesLinkage.BindStream(Triangles.GetStream(), DefaultRowFor(Triangles.GetStream()));

			if (TrianglePolyGroups.IsSet())
			{
				TrianglesLinkage.BindStream(TrianglePolyGroups->GetStream(), DefaultRowFor(TrianglePolyGroups->GetStream()));
			}

			if (DepthOnlyTriangles.IsSet())
			{
				DepthOnlyTrianglesLinkage.BindStream(DepthOnlyTriangles->GetStream(), DefaultRowFor(DepthOnlyTriangles->GetStream()));
			}
			if (DepthOnlyTrianglePolyGroups.IsSet())
			{
				DepthOnlyTrianglesLinkage.BindStream(DepthOnlyTrianglePolyGroups->GetStream(), DefaultRowFor(DepthOnlyTrianglePolyGroups->GetStream()));
			}
		}
		PRAGMA_ENABLE_DEPRECATION_WARNINGS




		
		FORCEINLINE bool HasTangents() const { return Tangents.IsSet(); }
		FORCEINLINE bool HasTexCoords() const { return TexCoords.IsSet(); }
		FORCEINLINE bool HasVertexColors() const { return Colors.IsSet(); }
		// The builder's channel count (its NumTexCoords parameter), not the stream's.
		FORCEINLINE SizeType NumTexCoordChannels() const { return HasTexCoords()? TexCoords->NumElements : 0; }
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		FORCEINLINE bool HasDepthOnlyTriangles() const { return DepthOnlyTriangles.IsSet(); }
		FORCEINLINE bool HasPolyGroups() const { return TrianglePolyGroups.IsSet(); }


		void EnableTangents(const FRealtimeMeshElementType& ElementType)
		{
			checkf(ElementType.IsValid(), TEXT("Element type must be a valid type"));
			checkf(ElementType == GetRealtimeMeshDataElementType<TangentElementType>(),
				TEXT("ElementType must match this builder's TangentElementType. For runtime-determined tangent type, use FRealtimeMeshDynamicBuilder."));

			if (!Tangents.IsSet())
			{
				Tangents = GetStreamBuilder<TangentAccessType, TangentStreamType>(FRealtimeMeshStreams::Tangents, true, GetRealtimeMeshBufferLayout(ElementType, 2), true);
				VerticesLinkage.BindStream(Tangents->GetStream(), DefaultRowFor(Tangents->GetStream()));
			}
		}
		template<typename NewTangentElementType = TangentElementType>
		void EnableTangents()
		{
			static_assert(std::is_same_v<TangentElementType, NewTangentElementType>,
				"NewTangentElementType must match the builder's TangentElementType. For runtime-determined tangent type, use FRealtimeMeshDynamicBuilder.");

			EnableTangents(GetRealtimeMeshDataElementType<NewTangentElementType>());
		}
		void DisableTangents(bool bRemoveExistingStreams = true)
		{
			UnbindAndReset(VerticesLinkage, Tangents);
			if (bRemoveExistingStreams)
			{
				Streams.Remove(FRealtimeMeshStreams::Tangents);
			}
		}

		void EnableColors()
		{
			if (!Colors.IsSet())
			{
				Colors = GetStreamBuilder<FColor>(FRealtimeMeshStreams::Color, true, GetRealtimeMeshBufferLayout<FColor>());
				VerticesLinkage.BindStream(Colors->GetStream(), DefaultRowFor(Colors->GetStream()));
			}
		}
		void DisableColors(bool bRemoveExistingStreams = true)
		{
			UnbindAndReset(VerticesLinkage, Colors);
			if (bRemoveExistingStreams)
			{
				Streams.Remove(FRealtimeMeshStreams::Color);
			}
		}

		void EnableTexCoords(const FRealtimeMeshElementType& ElementType, int32 NumChannels = 1)
		{
			checkf(ElementType.IsValid(), TEXT("Element type must be a valid type"));
			checkf(NumChannels >= NumTexCoords, TEXT("NumChannels must be greater or equal to the number of tex coords"));
			checkf(ElementType == GetRealtimeMeshDataElementType<TexCoordElementType>(),
				TEXT("ElementType must match this builder's TexCoordElementType. For runtime-determined tex coord type, use FRealtimeMeshDynamicBuilder."));

			if (!TexCoords.IsSet())
			{
				TexCoords = GetStreamBuilder<TexCoordAccessType, TexCoordStreamType, true>(FRealtimeMeshStreams::TexCoords, true, GetRealtimeMeshBufferLayout(ElementType, NumChannels), true);
				VerticesLinkage.BindStream(TexCoords->GetStream(), DefaultRowFor(TexCoords->GetStream()));
			}
		}
		template<typename NewTexCoordElementType = TexCoordElementType>
		void EnableTexCoords(int32 NumChannels = NumTexCoords)
		{
			static_assert(std::is_same_v<TexCoordElementType, NewTexCoordElementType>,
				"NewTexCoordElementType must match the builder's TexCoordElementType. For runtime-determined tex coord type, use FRealtimeMeshDynamicBuilder.");

			EnableTexCoords(GetRealtimeMeshDataElementType<NewTexCoordElementType>(), NumChannels);
		}
		void DisableTexCoords(bool bRemoveExistingStreams = true)
		{
			UnbindAndReset(VerticesLinkage, TexCoords);
			if (bRemoveExistingStreams)
			{
				Streams.Remove(FRealtimeMeshStreams::TexCoords);
			}
		}

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void EnableDepthOnlyTriangles(const FRealtimeMeshElementType& ElementType)
		{
			checkf(ElementType.IsValid(), TEXT("Element type must be a valid type"));
			checkf(ElementType == GetRealtimeMeshDataElementType<IndexType>(),
				TEXT("ElementType must match this builder's IndexType. For runtime-determined index type, use FRealtimeMeshDynamicBuilder."));

			if (!DepthOnlyTriangles.IsSet())
			{
				DepthOnlyTriangles = GetStreamBuilder<TriangleAccessType, TriangleStreamType>(FRealtimeMeshStreams::DepthOnlyTriangles, true, GetRealtimeMeshBufferLayout(ElementType, 3), true);
				DepthOnlyTrianglesLinkage.BindStream(DepthOnlyTriangles->GetStream(), DefaultRowFor(DepthOnlyTriangles->GetStream()));
			}

			if (TrianglePolyGroups.IsSet() && !DepthOnlyTrianglePolyGroups.IsSet())
			{
				DepthOnlyTrianglePolyGroups = GetStreamBuilder<uint32, PolyGroupIndexType>(FRealtimeMeshStreams::DepthOnlyPolyGroups, true,
					TrianglePolyGroups->GetBufferLayout());
				DepthOnlyTrianglesLinkage.BindStream(DepthOnlyTrianglePolyGroups->GetStream(), DefaultRowFor(DepthOnlyTrianglePolyGroups->GetStream()));
			}
		}
		template<typename NewIndexType = IndexType>
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void EnableDepthOnlyTriangles()
		{
			static_assert(std::is_same_v<IndexType, NewIndexType>,
				"NewIndexType must match the builder's IndexType. For runtime-determined index type, use FRealtimeMeshDynamicBuilder.");

			EnableDepthOnlyTriangles(GetRealtimeMeshDataElementType<NewIndexType>());
		}
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void DisableDepthOnlyTriangles(bool bRemoveExistingStreams = true)
		{
			// Depth-only poly groups have no meaning without depth-only triangles.
			UnbindAndReset(DepthOnlyTrianglesLinkage, DepthOnlyTrianglePolyGroups);
			UnbindAndReset(DepthOnlyTrianglesLinkage, DepthOnlyTriangles);
			if (bRemoveExistingStreams)
			{
				Streams.Remove(FRealtimeMeshStreams::DepthOnlyTriangles);
				Streams.Remove(FRealtimeMeshStreams::DepthOnlyPolyGroups);
			}
		}
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		// Poly groups also number the depth-only triangles a stream set already has.
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		void EnablePolyGroups(const FRealtimeMeshElementType& ElementType)
		{
			checkf(ElementType.IsValid(), TEXT("Element type must be a valid type"));
			checkf(ElementType == GetRealtimeMeshDataElementType<PolyGroupIndexType>(),
				TEXT("ElementType must match this builder's PolyGroupIndexType. For runtime-determined poly group index type, use FRealtimeMeshDynamicBuilder."));

			if (!TrianglePolyGroups.IsSet())
			{
				TrianglePolyGroups = GetStreamBuilder<uint32, PolyGroupIndexType>(FRealtimeMeshStreams::PolyGroups, true, GetRealtimeMeshBufferLayout(ElementType, 1), true);
				TrianglesLinkage.BindStream(TrianglePolyGroups->GetStream(), DefaultRowFor(TrianglePolyGroups->GetStream()));
			}
			if (DepthOnlyTriangles.IsSet() && !DepthOnlyTrianglePolyGroups.IsSet())
			{
				DepthOnlyTrianglePolyGroups = GetStreamBuilder<uint32, PolyGroupIndexType>(FRealtimeMeshStreams::DepthOnlyPolyGroups, true, GetRealtimeMeshBufferLayout(ElementType, 1), true);
				DepthOnlyTrianglesLinkage.BindStream(DepthOnlyTrianglePolyGroups->GetStream(), DefaultRowFor(DepthOnlyTrianglePolyGroups->GetStream()));
			}
		}
		template<typename NewPolyGroupIndexType = PolyGroupIndexType>
		void EnablePolyGroups()
		{
			static_assert(std::is_same_v<PolyGroupIndexType, NewPolyGroupIndexType>,
				"NewPolyGroupIndexType must match the builder's PolyGroupIndexType. For runtime-determined poly group index type, use FRealtimeMeshDynamicBuilder.");

			EnablePolyGroups(GetRealtimeMeshDataElementType<NewPolyGroupIndexType>());
		}
		void DisablePolyGroups(bool bRemoveExistingStreams = true)
		{
			UnbindAndReset(TrianglesLinkage, TrianglePolyGroups);
			UnbindAndReset(DepthOnlyTrianglesLinkage, DepthOnlyTrianglePolyGroups);
			if (bRemoveExistingStreams)
			{
				Streams.Remove(FRealtimeMeshStreams::PolyGroups);
				Streams.Remove(FRealtimeMeshStreams::DepthOnlyPolyGroups);
			}
		}
		PRAGMA_ENABLE_DEPRECATION_WARNINGS



		SizeType NumVertices() const
		{
			return Vertices.Num();
		}
		void ReserveNumVertices(SizeType TotalNum)
		{
			Vertices.Reserve(TotalNum);
		}
		void ReserveAdditionalVertices(SizeType NumToAdd)
		{
			Vertices.Reserve(Vertices.Num() + NumToAdd);
		}
		void SetNumVertices(SizeType NewNum)
		{
			Vertices.SetNumUninitialized(NewNum);
		}
		void EmptyVertices()
		{
			Vertices.Empty();
		}

		SizeType NumTriangles() const
		{
			return Triangles.Num();
		}
		void ReserveNumTriangles(SizeType TotalNum)
		{
			Triangles.Reserve(TotalNum);
		}
		void ReserveAdditionalTriangles(SizeType NumToAdd)
		{
			Triangles.Reserve(Triangles.Num() + NumToAdd);
		}
		void SetNumTriangles(SizeType NewNum)
		{
			Triangles.SetNumUninitialized(NewNum);
		}
		void EmptyTriangles()
		{
			Triangles.Empty();
		}

		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		SizeType NumDepthOnlyTriangles() const
		{
			return DepthOnlyTriangles.IsSet() ? DepthOnlyTriangles->Num() : 0;
		}
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void ReserveNumDepthOnlyTriangles(SizeType TotalNum)
		{
			checkf(DepthOnlyTriangles.IsSet(), TEXT("Depth only triangles not enabled"));
			DepthOnlyTriangles->Reserve(TotalNum);
		}
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void ReserveAdditionalDepthOnlyTriangles(SizeType NumToAdd)
		{
			checkf(DepthOnlyTriangles.IsSet(), TEXT("Depth only triangles not enabled"));
			DepthOnlyTriangles->Reserve(DepthOnlyTriangles->Num() + NumToAdd);
		}
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void SetNumDepthOnlyTriangles(SizeType NewNum)
		{
			checkf(DepthOnlyTriangles.IsSet(), TEXT("Depth only triangles not enabled"));
			DepthOnlyTriangles->SetNumUninitialized(NewNum);
		}
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void EmptyDepthOnlyTriangles()
		{
			check(DepthOnlyTriangles.IsSet());
			DepthOnlyTriangles->Empty();
		}


		

		VertexBuilder AddVertex()
		{
			// Batch-add one row to every linked vertex stream, each filled with its default row value.
			const SizeType Index = VerticesLinkage.AddRowsDefaulted(1);
			return VertexBuilder(*this, Index);
		}

		VertexBuilder AddVertex(const FVector3f& InPosition)
		{
			const SizeType Index = VerticesLinkage.AddRowsDefaulted(1);
			Vertices.Set(Index, InPosition);
			return VertexBuilder(*this, Index);
		}

		VertexBuilder EditVertex(int32 VertIdx)
		{
			return VertexBuilder(*this, VertIdx);
		}


		void SetPosition(int32 VertIdx, const FVector3f& InPosition)
		{
			Vertices.Set(VertIdx, InPosition);
		}

		FVector3f GetPosition(int32 VertIdx)
		{
			return Vertices.Get(VertIdx);
		}

		void SetNormal(int32 VertIdx, const FVector3f& Normal)
		{
			checkf(HasTangents(), TEXT("Vertex tangents not enabled"));
			Tangents->SetElement(VertIdx, 1, FVector4f(Normal, Tangents->GetElementValue(VertIdx, 1).W));
		}

		FVector3f GetNormal(int32 VertIdx)
		{
			checkf(HasTangents(), TEXT("Vertex tangents not enabled"));
			return Tangents->GetElementValue(VertIdx, 1);			
		}

		void SetTangent(int32 VertIdx, const FVector3f& Tangent)
		{
			checkf(HasTangents(), TEXT("Vertex tangents not enabled"));
			Tangents->SetElement(VertIdx, 0, FVector4f(Tangent));
		}

		FVector3f GetTangent(int32 VertIdx)
		{			
			checkf(HasTangents(), TEXT("Vertex tangents not enabled"));
			return Tangents->GetElementValue(VertIdx, 0);
		}

		void SetNormalAndTangent(int32 VertIdx, const FVector3f& Normal, const FVector3f& Tangent, bool bShouldFlipBinormal = false)
		{
			checkf(HasTangents(), TEXT("Vertex tangents not enabled"));
			Tangents->Set(VertIdx, TRealtimeMeshTangents<FVector4f>(Normal, Tangent, bShouldFlipBinormal));
		}

		void SetTangents(int32 VertIdx, const FVector3f& Normal, const FVector3f& Binormal, const FVector3f& Tangent)
		{
			checkf(HasTangents(), TEXT("Vertex tangents not enabled"));
			Tangents->Set(VertIdx, TRealtimeMeshTangents<FVector4f>(Normal, Binormal, Tangent));
		}

		void SetTexCoord(int32 VertIdx, int32 TexCoordIdx, const FVector2f& TexCoord)
		{
			checkf(HasTexCoords(), TEXT("Vertex texcoords not enabled"));
			if constexpr (FRealtimeMeshBufferTypeTraits<TexCoordStreamType>::NumElements == 1)
			{
				check(TexCoordIdx == 0);
				TexCoords->Set(VertIdx, TexCoord);
			}
			else
			{
				TexCoords->SetElement(VertIdx, TexCoordIdx, TexCoord);
			}
		}

		FVector2f GetTexCoord(int32 VertIdx, int32 TexCoordIdx)
		{			
			checkf(HasTexCoords(), TEXT("Vertex texcoords not enabled"));
			if constexpr (FRealtimeMeshBufferTypeTraits<TexCoordStreamType>::NumElements == 1)
			{
				check(TexCoordIdx == 0);
				return TexCoords->GetValue(VertIdx)[0];
			}
			else
			{
				return TexCoords->GetElementValue(VertIdx, TexCoordIdx);
			}
		}

		void SetColor(int32 VertIdx, FColor VertexColor)
		{
			checkf(HasVertexColors(), TEXT("Vertex colors not enabled"));
			// No auto-grow: that would silently extend every linked vertex stream.
			checkf(VertIdx < Colors->Num(), TEXT("SetColor index %d out of bounds (Num %d); append the vertex first"), VertIdx, Colors->Num());
			Colors->Set(VertIdx, VertexColor);
		}

		void SetColor(int32 VertIdx, const FLinearColor& VertexColor, bool bSRGB = true)
		{
			checkf(HasVertexColors(), TEXT("Vertex colors not enabled"));
			checkf(VertIdx < Colors->Num(), TEXT("SetColor index %d out of bounds (Num %d); append the vertex first"), VertIdx, Colors->Num());
			Colors->Set(VertIdx, VertexColor.ToFColor(bSRGB));
		}
		
		FColor GetColor(int32 VertIdx)
		{
			checkf(HasVertexColors(), TEXT("Vertex colors not enabled"));
			return Colors->Get(VertIdx);
		}


		SizeType AddTriangle(const TIndex3<uint32>& Triangle)
		{
			// Also grows PolyGroups when bound.
			const SizeType Result = TrianglesLinkage.AddRowsDefaulted(1);
			Triangles.Set(Result, Triangle);
			return Result;
		}

		SizeType AddTriangle(const TIndex3<uint32>& Triangle, uint32 MaterialIndex)
		{
			checkf(HasPolyGroups(), TEXT("Triangle material indices not enabled"));
			const SizeType Result = TrianglesLinkage.AddRowsDefaulted(1);
			Triangles.Set(Result, Triangle);
			TrianglePolyGroups->Set(Result, MaterialIndex);
			return Result;
		}

		SizeType AddTriangle(uint32 Vert0, uint32 Vert1, uint32 Vert2)
		{
			const SizeType Result = TrianglesLinkage.AddRowsDefaulted(1);
			Triangles.Set(Result, TIndex3<uint32>(Vert0, Vert1, Vert2));
			return Result;
		}

		SizeType AddTriangle(uint32 Vert0, uint32 Vert1, uint32 Vert2, uint32 MaterialIndex)
		{
			checkf(HasPolyGroups(), TEXT("Triangle material indices not enabled"));
			const SizeType Result = TrianglesLinkage.AddRowsDefaulted(1);
			Triangles.Set(Result, TIndex3<uint32>(Vert0, Vert1, Vert2));
			TrianglePolyGroups->Set(Result, MaterialIndex);
			return Result;
		}

		void SetTriangle(SizeType Index, const TIndex3<uint32>& NewTriangle)
		{
			Triangles.Set(Index, NewTriangle);
		}

		void SetTriangle(SizeType Index, const TIndex3<uint32>& NewTriangle, uint32 MaterialIndex)
		{
			checkf(HasPolyGroups(), TEXT("Triangle material indices not enabled"));
			Triangles.Set(Index, NewTriangle);
			TrianglePolyGroups->Set(Index, MaterialIndex);
		}

		void SetTriangle(SizeType Index, uint32 Vert0, uint32 Vert1, uint32 Vert2)
		{
			Triangles.Set(Index, TIndex3<uint32>(Vert0, Vert1, Vert2));
		}

		void SetTriangle(SizeType Index, uint32 Vert0, uint32 Vert1, uint32 Vert2, uint32 MaterialIndex)
		{
			checkf(HasPolyGroups(), TEXT("Triangle material indices not enabled"));
			Triangles.Set(Index, TIndex3<uint32>(Vert0, Vert1, Vert2));
			TrianglePolyGroups->Set(Index, MaterialIndex);
		}

		TIndex3<uint32> GetTriangle(SizeType Index)
		{
			return Triangles.Get(Index);
		}
		
		uint32 GetMaterialIndex(SizeType Index)
		{
			checkf(HasPolyGroups(), TEXT("Triangle material indices not enabled"));
			return TrianglePolyGroups->Get(Index);
		}

		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		int32 AddDepthOnlyTriangle(const TIndex3<uint32>& Triangle)
		{
			checkf(DepthOnlyTriangles.IsSet(), TEXT("Depth only triangles not enabled"));
			const int32 Result = DepthOnlyTrianglesLinkage.AddRowsDefaulted(1);
			DepthOnlyTriangles->Set(Result, Triangle);
			return Result;
		}
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		int32 AddDepthOnlyTriangle(const TIndex3<uint32>& Triangle, uint32 MaterialIndex)
		{
			checkf(DepthOnlyTriangles.IsSet(), TEXT("Depth only triangles not enabled"));
			checkf(HasPolyGroups(), TEXT("Depth only triangle material indices not enabled"));
			const int32 Result = DepthOnlyTrianglesLinkage.AddRowsDefaulted(1);
			DepthOnlyTriangles->Set(Result, Triangle);
			DepthOnlyTrianglePolyGroups->Set(Result, MaterialIndex);
			return Result;
		}

		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		int32 AddDepthOnlyTriangle(uint32 Vert0, uint32 Vert1, uint32 Vert2)
		{
			checkf(DepthOnlyTriangles.IsSet(), TEXT("Depth only triangles not enabled"));
			const int32 Result = DepthOnlyTrianglesLinkage.AddRowsDefaulted(1);
			DepthOnlyTriangles->Set(Result, TIndex3<uint32>(Vert0, Vert1, Vert2));
			return Result;
		}

		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		int32 AddDepthOnlyTriangle(uint32 Vert0, uint32 Vert1, uint32 Vert2, uint32 MaterialIndex)
		{
			checkf(DepthOnlyTriangles.IsSet(), TEXT("Depth only triangles not enabled"));
			checkf(HasPolyGroups(), TEXT("Depth only triangle material indices not enabled"));
			const int32 Result = DepthOnlyTrianglesLinkage.AddRowsDefaulted(1);
			DepthOnlyTriangles->Set(Result, TIndex3<uint32>(Vert0, Vert1, Vert2));
			DepthOnlyTrianglePolyGroups->Set(Result, MaterialIndex);
			return Result;
		}

		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void SetDepthOnlyTriangle(SizeType Index, const TIndex3<uint32>& NewTriangle)
		{
			checkf(DepthOnlyTriangles.IsSet(), TEXT("Depth only triangles not enabled"));
			DepthOnlyTriangles->Set(Index, NewTriangle);
		}
		
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void SetDepthOnlyTriangle(SizeType Index, const TIndex3<uint32>& NewTriangle, uint32 MaterialIndex)
		{
			checkf(DepthOnlyTriangles.IsSet(), TEXT("Depth only triangles not enabled"));
			checkf(HasPolyGroups(), TEXT("Depth only triangle material indices not enabled"));
			DepthOnlyTriangles->Set(Index, NewTriangle);
			DepthOnlyTrianglePolyGroups->Set(Index, MaterialIndex);
		}

		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void SetDepthOnlyTriangle(SizeType Index, uint32 Vert0, uint32 Vert1, uint32 Vert2)
		{
			checkf(DepthOnlyTriangles.IsSet(), TEXT("Depth only triangles not enabled"));
			DepthOnlyTriangles->Set(Index, TIndex3<uint32>(Vert0, Vert1, Vert2));
		}
		
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void SetDepthOnlyTriangle(SizeType Index, uint32 Vert0, uint32 Vert1, uint32 Vert2, uint32 MaterialIndex)
		{
			checkf(DepthOnlyTriangles.IsSet(), TEXT("Depth only triangles not enabled"));
			checkf(HasPolyGroups(), TEXT("Depth only triangle material indices not enabled"));
			DepthOnlyTriangles->Set(Index, TIndex3<uint32>(Vert0, Vert1, Vert2));
			DepthOnlyTrianglePolyGroups->Set(Index, MaterialIndex);
		}
		
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		TIndex3<uint32> GetDepthOnlyTriangle(SizeType Index)
		{
			checkf(DepthOnlyTriangles.IsSet(), TEXT("Depth only triangles not enabled"));
			return DepthOnlyTriangles->Get(Index);
		}
		
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		uint32 GetDepthOnlyMaterialIndex(SizeType Index)
		{
			checkf(DepthOnlyTriangles.IsSet(), TEXT("Depth only triangles not enabled"));
			checkf(HasPolyGroups(), TEXT("Depth only triangle material indices not enabled"));
			return DepthOnlyTrianglePolyGroups->Get(Index);
		}

	};


	template <typename MeshBuilderType>
	struct TRealtimeMeshVertexBuilderLocal : FNoncopyable
	{
		using VertexBuilder = TRealtimeMeshVertexBuilderLocal<MeshBuilderType>;
		using SizeType = typename MeshBuilderType::SizeType;
	private:
		MeshBuilderType& ParentBuilder;
		const SizeType RowIndex;
	public:
		TRealtimeMeshVertexBuilderLocal(MeshBuilderType& InBuilder, SizeType InRowIndex)
			: ParentBuilder(InBuilder), RowIndex(InRowIndex)
		{
		}
		
		SizeType GetIndex() const { return RowIndex; }
		operator SizeType() const { return GetIndex(); }
		
		bool HasTangents() const { return ParentBuilder.HasTangents(); }
		bool HasTexCoords() const { return ParentBuilder.HasTexCoords(); }
		bool HasVertexColors() const { return ParentBuilder.HasVertexColors(); }
		SizeType NumTexCoordChannels() const { return ParentBuilder.NumTexCoordChannels(); }



		VertexBuilder& SetPosition(const FVector3f& Position)
		{
			ParentBuilder.SetPosition(RowIndex, Position);
			return *this;
		}

		FVector3f GetPosition() const
		{
			return ParentBuilder.GetPosition(RowIndex);
		}

		VertexBuilder& SetNormal(const FVector3f& Normal)
		{
			ParentBuilder.SetNormal(RowIndex, Normal);
			return *this;
		}

		FVector3f GetNormal() const
		{
			checkf(HasTangents(), TEXT("Vertex tangents not enabled"));
			return ParentBuilder.GetNormal(RowIndex);
		}

		VertexBuilder& SetTangent(const FVector3f& Tangent)
		{
			ParentBuilder.SetTangent(RowIndex, Tangent);
			return *this;
		}

		FVector3f GetTangent() const
		{
			checkf(HasTangents(), TEXT("Vertex tangents not enabled"));
			return ParentBuilder.GetTangent(RowIndex);
		}

		VertexBuilder& SetNormalAndTangent(const FVector3f& Normal, const FVector3f& Tangent)
		{
			ParentBuilder.SetNormalAndTangent(RowIndex, Normal, Tangent);
			return *this;
		}

		VertexBuilder& SetTangents(const FVector3f& Normal, const FVector3f& Binormal, const FVector3f& Tangent)
		{
			ParentBuilder.SetTangents(RowIndex, Normal, Binormal, Tangent);
			return *this;
		}

		VertexBuilder& SetTexCoord(const FVector2f& TexCoord)
		{
			ParentBuilder.SetTexCoord(RowIndex, 0, TexCoord);
			return *this;
		}

		VertexBuilder& SetTexCoord(int32 TexCoordIdx, const FVector2f& TexCoord)
		{
			ParentBuilder.SetTexCoord(RowIndex, TexCoordIdx, TexCoord);
			return *this;
		}

		FVector2f GetTexCoord(int32 TexCoordIdx = 0) const
		{
			checkf(HasTexCoords(), TEXT("Vertex texcoords not enabled"));
			return ParentBuilder.GetTexCoord(RowIndex, TexCoordIdx);
		}

		VertexBuilder& SetColor(FColor VertexColor)
		{
			ParentBuilder.SetColor(RowIndex, VertexColor);
			return *this;
		}

		VertexBuilder& SetColor(const FLinearColor& VertexColor, bool bSRGB = true)
		{
			ParentBuilder.SetColor(RowIndex, VertexColor.ToFColor(bSRGB));
			return *this;
		}

		FColor GetColor() const
		{
			checkf(HasVertexColors(), TEXT("Vertex colors not enabled"));
			return ParentBuilder.GetColor(RowIndex);
		}

		FLinearColor GetLinearColor() const
		{
			return FLinearColor(GetColor());
		}
		
	};

	
}
