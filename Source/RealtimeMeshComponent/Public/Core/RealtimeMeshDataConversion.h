// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshDataTypes.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include <atomic>
#include <type_traits>

namespace RealtimeMesh
{
	using FRealtimeMeshElementDataConverter = TFunction<void(const void*, void*)>;
	using FRealtimeMeshContiguousElementDataConverter = TFunction<void(const void*, void*, uint32)>;

	
	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshElementConversionKey
	{
		const FRealtimeMeshElementType FromType;
		const FRealtimeMeshElementType ToType;

		FRealtimeMeshElementConversionKey(const FRealtimeMeshElementType& InFromType, const FRealtimeMeshElementType& InToType)
			: FromType(InFromType), ToType(InToType)
		{
		}

		bool operator==(const FRealtimeMeshElementConversionKey& OtherKey) const
		{
			return FromType == OtherKey.FromType && ToType == OtherKey.ToType;
		}

		friend uint32 GetTypeHash(const FRealtimeMeshElementConversionKey& Key)
		{
			return HashCombine(GetTypeHash(Key.FromType), GetTypeHash(Key.ToType));
		}
	};

	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshElementConverters
	{
	private:
		const FRealtimeMeshElementDataConverter ElementConverter;
		const FRealtimeMeshContiguousElementDataConverter ContiguousArrayConverter;

	public:
		FRealtimeMeshElementConverters(const FRealtimeMeshElementDataConverter& InElementConverter,
		                               const FRealtimeMeshContiguousElementDataConverter& InContiguousArrayConverter)
			: ElementConverter(InElementConverter)
			, ContiguousArrayConverter(InContiguousArrayConverter)
		{
		}

		void ConvertSingleElement(const void* Input, void* Output) const
		{
			ElementConverter(Input, Output);
		}
		void ConvertContiguousArray(const void* Input, void* Output, uint32 NumElements) const
		{
			ContiguousArrayConverter(Input, Output, NumElements);
		}
	};

	/**
	 * The converter for one element type pair, looked up once and then called as often as needed.
	 * Built-in conversions are plain function calls. A converter registered at runtime stays alive
	 * while a handle holds it, even if it is unregistered meanwhile.
	 */
	struct FRealtimeMeshElementConverterHandle
	{
		using FSingleElementFunction = void(*)(const void*, void*);
		using FContiguousArrayFunction = void(*)(const void*, void*, uint32);

		FRealtimeMeshElementConverterHandle() = default;

		bool IsValid() const { return SingleElement != nullptr || Registered.IsValid(); }

		// True for a built-in conversion of a type to itself, which is a plain copy.
		bool IsIdentity() const { return bIdentity; }

		FORCEINLINE void ConvertSingleElement(const void* Input, void* Output) const
		{
			if (SingleElement)
			{
				SingleElement(Input, Output);
			}
			else
			{
				Registered->ConvertSingleElement(Input, Output);
			}
		}

		FORCEINLINE void ConvertContiguousArray(const void* Input, void* Output, uint32 NumElements) const
		{
			if (ContiguousArray)
			{
				ContiguousArray(Input, Output, NumElements);
			}
			else
			{
				Registered->ConvertContiguousArray(Input, Output, NumElements);
			}
		}

	private:
		FSingleElementFunction SingleElement = nullptr;
		FContiguousArrayFunction ContiguousArray = nullptr;
		TSharedPtr<const FRealtimeMeshElementConverters, ESPMode::ThreadSafe> Registered;
		bool bIdentity = false;

		friend struct FRealtimeMeshTypeConversionUtilities;
	};

	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshTypeConversionUtilities
	{
	public:
		static bool CanConvert(const FRealtimeMeshElementType& FromType, const FRealtimeMeshElementType& ToType);
		// Invokes Func with the converter. Don't keep the reference past Func: a concurrent
		// Register/Unregister can replace it. Use FindTypeConverter to hold on to a converter.
		static void ProcessTypeConverter(const FRealtimeMeshElementType& FromType, const FRealtimeMeshElementType& ToType, TFunctionRef<void(const FRealtimeMeshElementConverters&)> Func);
		// Returns an invalid handle when the pair has no converter. Built-in pairs are found without locking.
		static FRealtimeMeshElementConverterHandle FindTypeConverter(const FRealtimeMeshElementType& FromType, const FRealtimeMeshElementType& ToType);
		// Registering a pair that is already registered, built-in or not, replaces its converter.
		static void RegisterTypeConverter(const FRealtimeMeshElementType& FromType, const FRealtimeMeshElementType& ToType,
		                                  const FRealtimeMeshElementConverters& Converters);
		// Unregistering a pair, built-in or not, leaves it with no converter.
		static void UnregisterTypeConverter(const FRealtimeMeshElementType& FromType, const FRealtimeMeshElementType& ToType);
	};

	template <typename FromType, typename ToType>
	class FRealtimeMeshTypeConverterRegistration : FNoncopyable
	{
		static_assert(FRealtimeMeshElementTypeTraits<FromType>::IsValid);
		static_assert(FRealtimeMeshElementTypeTraits<ToType>::IsValid);

	public:
		FRealtimeMeshTypeConverterRegistration(FRealtimeMeshElementConverters Converters)
		{
			FRealtimeMeshTypeConversionUtilities::RegisterTypeConverter(GetRealtimeMeshDataElementType<FromType>(), GetRealtimeMeshDataElementType<ToType>(), Converters);
		}

		~FRealtimeMeshTypeConverterRegistration()
		{
			FRealtimeMeshTypeConversionUtilities::UnregisterTypeConverter(GetRealtimeMeshDataElementType<FromType>(), GetRealtimeMeshDataElementType<ToType>());
		}
	};


#define RMC_DEFINE_ELEMENT_TYPE_CONVERTER(FromElementType, ToElementType, ElementConverter) \
	FRealtimeMeshTypeConverterRegistration<FromElementType, ToElementType> GRegister##FromElementType##To##ToElementType(FRealtimeMeshElementConverters( \
			[](const void* SourceElement, void* DestinationElement) { \
				const FromElementType& Source = *static_cast<const FromElementType*>(SourceElement); \
				ToElementType& Destination = *static_cast<ToElementType*>(DestinationElement); \
				ElementConverter \
			}, \
			[](const void* SourceArr, void* DestinationArr, uint32 Count) { \
				const FromElementType* SourceArrT = static_cast<const FromElementType*>(SourceArr); \
				ToElementType* DestinationArrT = static_cast<ToElementType*>(DestinationArr); \
				for (uint32 Index = 0; Index < Count; Index++) \
				{ \
					const FromElementType& Source = SourceArrT[Index]; \
					ToElementType& Destination = DestinationArrT[Index]; \
					ElementConverter; \
				} \
			} \
		) \
	);

#define RMC_DEFINE_ELEMENT_TYPE_CONVERTER_TRIVIAL(FromElementType, ToElementType) \
	RMC_DEFINE_ELEMENT_TYPE_CONVERTER(FromElementType, ToElementType, { Destination = ToElementType(Source); });


	namespace Private
	{
		template <typename T> struct TIsRealtimeMeshIndex3 : std::false_type { };
		template <typename T> struct TIsRealtimeMeshIndex3<TIndex3<T>> : std::true_type { };

		template <typename T>
		constexpr const TCHAR* GetIntegerTypeName()
		{
			if constexpr (std::is_same_v<T, uint8>) { return TEXT("uint8"); }
			else if constexpr (std::is_same_v<T, int8>) { return TEXT("int8"); }
			else if constexpr (std::is_same_v<T, uint16>) { return TEXT("uint16"); }
			else if constexpr (std::is_same_v<T, int16>) { return TEXT("int16"); }
			else if constexpr (std::is_same_v<T, uint32>) { return TEXT("uint32"); }
			else if constexpr (std::is_same_v<T, int32>) { return TEXT("int32"); }
			else { return TEXT("integer"); }
		}

		REALTIMEMESHCOMPONENT_API void LogTypedIntegerClamp(const TCHAR* FromName, const TCHAR* ToName);

		// Typed accessors convert one value at a time, so only the first clamp of each pair is logged.
		template <typename FromType, typename ToType>
		FORCENOINLINE void ReportTypedIntegerClamp()
		{
			static std::atomic<bool> bLogged(false);
			if (!bLogged.exchange(true, std::memory_order_relaxed))
			{
				LogTypedIntegerClamp(GetIntegerTypeName<FromType>(), GetIntegerTypeName<ToType>());
			}
		}

		// A conversion to a narrower integer clamps to the destination range. One to the same width or wider keeps the
		// bits (or sign-extends), so a sentinel such as -1 written through an unsigned stream reads back unchanged.
		template <typename ToType, typename FromType>
		FORCEINLINE ToType ClampIntegerToRange(FromType Value)
		{
			if constexpr (sizeof(ToType) >= sizeof(FromType) || sizeof(FromType) > 4)
			{
				return static_cast<ToType>(Value);
			}
			else
			{
				const int64 Wide = static_cast<int64>(Value);
				const int64 Clamped = FMath::Clamp<int64>(Wide, static_cast<int64>(TNumericLimits<ToType>::Lowest()), static_cast<int64>(TNumericLimits<ToType>::Max()));
				if (Clamped != Wide)
				{
					ReportTypedIntegerClamp<FromType, ToType>();
				}
				return static_cast<ToType>(Clamped);
			}
		}
	}

	template<typename SourceType, typename DestinationType>
	FORCEINLINE_DEBUGGABLE DestinationType ConvertRealtimeMeshType(const SourceType& Source)
	{
		if constexpr (std::is_integral_v<SourceType> && std::is_integral_v<DestinationType> && !std::is_same_v<SourceType, bool> && !std::is_same_v<DestinationType, bool>)
		{
			return Private::ClampIntegerToRange<DestinationType>(Source);
		}
		else if constexpr (Private::TIsRealtimeMeshIndex3<SourceType>::value && Private::TIsRealtimeMeshIndex3<DestinationType>::value)
		{
			using DestinationIndexType = std::remove_cv_t<std::remove_reference_t<decltype(DeclVal<DestinationType>().V0)>>;
			return DestinationType(Private::ClampIntegerToRange<DestinationIndexType>(Source.V0),
				Private::ClampIntegerToRange<DestinationIndexType>(Source.V1),
				Private::ClampIntegerToRange<DestinationIndexType>(Source.V2));
		}
		else
		{
			return DestinationType(Source);
		}
	}

	template<> FORCEINLINE_DEBUGGABLE FVector3f ConvertRealtimeMeshType<FPackedNormal, FVector3f>(const FPackedNormal& Source) { return Source.ToFVector3f(); }
	template<> FORCEINLINE_DEBUGGABLE FVector4f ConvertRealtimeMeshType<FPackedNormal, FVector4f>(const FPackedNormal& Source) { return Source.ToFVector4f(); }
	template<> FORCEINLINE_DEBUGGABLE FVector3f ConvertRealtimeMeshType<FPackedRGBA16N, FVector3f>(const FPackedRGBA16N& Source) { return Source.ToFVector3f(); }
	template<> FORCEINLINE_DEBUGGABLE FVector4f ConvertRealtimeMeshType<FPackedRGBA16N, FVector4f>(const FPackedRGBA16N& Source) { return Source.ToFVector4f(); }

	template<> FORCEINLINE_DEBUGGABLE FPackedNormal ConvertRealtimeMeshType<FPackedRGBA16N, FPackedNormal>(const FPackedRGBA16N& Source) { return FPackedNormal(Source.ToFVector4f()); }
	template<> FORCEINLINE_DEBUGGABLE FPackedRGBA16N ConvertRealtimeMeshType<FPackedNormal, FPackedRGBA16N>(const FPackedNormal& Source) { return FPackedRGBA16N(Source.ToFVector4f()); }

	// FPackedRGBA16N(FVector4d) would take the FVector3d constructor and set W to 1; the assignment keeps W.
	template<> FORCEINLINE_DEBUGGABLE FPackedRGBA16N ConvertRealtimeMeshType<FVector4d, FPackedRGBA16N>(const FVector4d& Source) { FPackedRGBA16N Result; Result = Source; return Result; }


	
}
