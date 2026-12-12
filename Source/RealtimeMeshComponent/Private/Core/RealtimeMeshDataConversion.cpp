// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.


#include "Core/RealtimeMeshDataConversion.h"
#include "Misc/ScopeRWLock.h"
#include <atomic>


namespace RealtimeMesh
{
	void Private::LogTypedIntegerClamp(const TCHAR* FromName, const TCHAR* ToName)
	{
		UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("Converting %s to %s in a typed stream builder: a value did not fit and was clamped to the %s range. Later clamps of this pair are not logged."),
			FromName, ToName, ToName);
	}

	namespace
	{
		template <typename ToType, typename FromType>
		FORCEINLINE ToType ClampIntegerToRange(FromType Value)
		{
			return static_cast<ToType>(FMath::Clamp<int64>(static_cast<int64>(Value),
				static_cast<int64>(TNumericLimits<ToType>::Lowest()), static_cast<int64>(TNumericLimits<ToType>::Max())));
		}

#if !UE_BUILD_SHIPPING
		void WarnIntegerValuesClamped(const TCHAR* FromName, const TCHAR* ToName, uint32 NumClamped)
		{
			UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("Converting %s to %s: %u value(s) did not fit and were clamped to the %s range."),
				FromName, ToName, NumClamped, ToName);
		}
#endif

		struct FBuiltInConverter
		{
			FRealtimeMeshElementType FromType;
			FRealtimeMeshElementType ToType;
			FRealtimeMeshElementConverterHandle::FSingleElementFunction SingleElement;
			FRealtimeMeshElementConverterHandle::FContiguousArrayFunction ContiguousArray;
		};

#define RMC_BUILTIN_CONVERTER(FromElementType, ToElementType, ElementConverter) \
		FBuiltInConverter{ GetRealtimeMeshDataElementType<FromElementType>(), GetRealtimeMeshDataElementType<ToElementType>(), \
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
			} },

#define RMC_BUILTIN_CONVERTER_TRIVIAL(FromElementType, ToElementType) \
		RMC_BUILTIN_CONVERTER(FromElementType, ToElementType, { Destination = ToElementType(Source); })

		// Integer narrowing clamps to the destination range instead of wrapping. Outside Shipping, each
		// conversion call that clamps logs one warning. A conversion to the same width or wider keeps the bits (or
		// sign-extends), as ConvertRealtimeMeshType does, so a sentinel such as -1 survives an unsigned stream.
#if UE_BUILD_SHIPPING
#define RMC_BUILTIN_INTEGER_NARROWING_CONVERTER(FromElementType, ToElementType) \
		RMC_BUILTIN_CONVERTER(FromElementType, ToElementType, { Destination = ClampIntegerToRange<ToElementType>(Source); })
#else
#define RMC_BUILTIN_INTEGER_NARROWING_CONVERTER(FromElementType, ToElementType) \
		FBuiltInConverter{ GetRealtimeMeshDataElementType<FromElementType>(), GetRealtimeMeshDataElementType<ToElementType>(), \
			[](const void* SourceElement, void* DestinationElement) { \
				const FromElementType Source = *static_cast<const FromElementType*>(SourceElement); \
				const ToElementType Clamped = ClampIntegerToRange<ToElementType>(Source); \
				*static_cast<ToElementType*>(DestinationElement) = Clamped; \
				if (static_cast<int64>(Clamped) != static_cast<int64>(Source)) \
				{ \
					WarnIntegerValuesClamped(TEXT(#FromElementType), TEXT(#ToElementType), 1); \
				} \
			}, \
			[](const void* SourceArr, void* DestinationArr, uint32 Count) { \
				const FromElementType* SourceArrT = static_cast<const FromElementType*>(SourceArr); \
				ToElementType* DestinationArrT = static_cast<ToElementType*>(DestinationArr); \
				uint32 NumClamped = 0; \
				for (uint32 Index = 0; Index < Count; Index++) \
				{ \
					const ToElementType Clamped = ClampIntegerToRange<ToElementType>(SourceArrT[Index]); \
					NumClamped += static_cast<int64>(Clamped) != static_cast<int64>(SourceArrT[Index]); \
					DestinationArrT[Index] = Clamped; \
				} \
				if (NumClamped > 0) \
				{ \
					WarnIntegerValuesClamped(TEXT(#FromElementType), TEXT(#ToElementType), NumClamped); \
				} \
			} },
#endif

		// Constant-initialized, so it is complete before any static initializer can look a pair up.
		constexpr FBuiltInConverter GBuiltInConverters[] =
		{
			RMC_BUILTIN_CONVERTER_TRIVIAL(uint16, uint16)
			RMC_BUILTIN_CONVERTER_TRIVIAL(uint16, int16)
			RMC_BUILTIN_CONVERTER_TRIVIAL(uint16, uint32)
			RMC_BUILTIN_CONVERTER_TRIVIAL(uint16, int32)
			RMC_BUILTIN_CONVERTER_TRIVIAL(uint16, float)
			RMC_BUILTIN_CONVERTER_TRIVIAL(uint16, FFloat16)

			RMC_BUILTIN_CONVERTER_TRIVIAL(int16, uint16)
			RMC_BUILTIN_CONVERTER_TRIVIAL(int16, int16)
			RMC_BUILTIN_CONVERTER_TRIVIAL(int16, uint32)
			RMC_BUILTIN_CONVERTER_TRIVIAL(int16, int32)
			RMC_BUILTIN_CONVERTER_TRIVIAL(int16, float)
			RMC_BUILTIN_CONVERTER_TRIVIAL(int16, FFloat16)

			RMC_BUILTIN_INTEGER_NARROWING_CONVERTER(uint32, uint16)
			RMC_BUILTIN_INTEGER_NARROWING_CONVERTER(uint32, int16)
			RMC_BUILTIN_CONVERTER_TRIVIAL(uint32, uint32)
			RMC_BUILTIN_CONVERTER_TRIVIAL(uint32, int32)
			RMC_BUILTIN_CONVERTER_TRIVIAL(uint32, float)
			RMC_BUILTIN_CONVERTER_TRIVIAL(uint32, FFloat16)

			RMC_BUILTIN_INTEGER_NARROWING_CONVERTER(int32, uint16)
			RMC_BUILTIN_INTEGER_NARROWING_CONVERTER(int32, int16)
			RMC_BUILTIN_CONVERTER_TRIVIAL(int32, uint32)
			RMC_BUILTIN_CONVERTER_TRIVIAL(int32, int32)
			RMC_BUILTIN_CONVERTER_TRIVIAL(int32, float)
			RMC_BUILTIN_CONVERTER_TRIVIAL(int32, FFloat16)

			RMC_BUILTIN_CONVERTER_TRIVIAL(float, float)
			RMC_BUILTIN_CONVERTER_TRIVIAL(float, FFloat16)

			RMC_BUILTIN_CONVERTER_TRIVIAL(FFloat16, float)
			RMC_BUILTIN_CONVERTER_TRIVIAL(FFloat16, FFloat16)

			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector2DHalf, FVector2DHalf)
			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector2DHalf, FVector2f)
			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector2DHalf, FVector2d)

			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector2f, FVector2DHalf)
			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector2f, FVector2f)
			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector2f, FVector2d)

			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector2d, FVector2DHalf)
			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector2d, FVector2f)
			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector2d, FVector2d)

			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector3f, FVector3f)
			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector3f, FVector3d)

			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector3d, FVector3f)
			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector3d, FVector3d)

			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector4f, FVector4f)
			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector4f, FVector4d)
			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector4f, FPackedNormal)
			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector4f, FPackedRGBA16N)

			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector4d, FVector4f)
			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector4d, FVector4d)
			RMC_BUILTIN_CONVERTER_TRIVIAL(FVector4d, FPackedNormal)
			// FPackedRGBA16N has no FVector4d constructor (it would take the FVector3d one and set W to 1); its FVector4d assignment keeps W.
			RMC_BUILTIN_CONVERTER(FVector4d, FPackedRGBA16N, { Destination = Source; })

			RMC_BUILTIN_CONVERTER(FPackedNormal, FVector4f, { Destination = Source.ToFVector4f(); })
			RMC_BUILTIN_CONVERTER(FPackedNormal, FVector4d, { Destination = Source.ToFVector4(); })
			RMC_BUILTIN_CONVERTER_TRIVIAL(FPackedNormal, FPackedNormal)
			RMC_BUILTIN_CONVERTER(FPackedNormal, FPackedRGBA16N, { Destination = Source.ToFVector4f(); })

			RMC_BUILTIN_CONVERTER(FPackedRGBA16N, FVector4f, { Destination = Source.ToFVector4f(); })
			RMC_BUILTIN_CONVERTER(FPackedRGBA16N, FVector4d, { Destination = Source.ToFVector4(); })
			RMC_BUILTIN_CONVERTER(FPackedRGBA16N, FPackedNormal, { Destination = Source.ToFVector4f(); })
			RMC_BUILTIN_CONVERTER_TRIVIAL(FPackedRGBA16N, FPackedRGBA16N)

			RMC_BUILTIN_CONVERTER_TRIVIAL(FColor, FColor)
			RMC_BUILTIN_CONVERTER(FColor, FLinearColor, { Destination = FLinearColor::FromSRGBColor(Source); })

			RMC_BUILTIN_CONVERTER_TRIVIAL(FLinearColor, FLinearColor)
			RMC_BUILTIN_CONVERTER(FLinearColor, FColor, { Destination = Source.ToFColorSRGB(); })
		};

#undef RMC_BUILTIN_INTEGER_NARROWING_CONVERTER
#undef RMC_BUILTIN_CONVERTER_TRIVIAL
#undef RMC_BUILTIN_CONVERTER

		constexpr int32 NumBuiltInConverters = UE_ARRAY_COUNT(GBuiltInConverters);

		// Set when a built-in pair is registered over or unregistered: the runtime registry then
		// decides that pair, so registering and unregistering work the same for every pair.
		std::atomic<bool> GBuiltInConverterReplaced[NumBuiltInConverters];

		// Searched from the end: types can share an element type (FVector4f and FLinearColor are both
		// Float x4), and the later entry wins, as a later registration replaces an earlier one. That
		// matters for alignment: the FVector4f copy assumes 16-byte alignment, the FLinearColor one doesn't.
		int32 FindBuiltInConverter(const FRealtimeMeshElementType& FromType, const FRealtimeMeshElementType& ToType)
		{
			for (int32 Index = NumBuiltInConverters - 1; Index >= 0; --Index)
			{
				if (GBuiltInConverters[Index].FromType == FromType && GBuiltInConverters[Index].ToType == ToType)
				{
					return Index;
				}
			}
			return INDEX_NONE;
		}

		bool IsBuiltInConverterInUse(int32 Index)
		{
			return Index != INDEX_NONE && !GBuiltInConverterReplaced[Index].load(std::memory_order_acquire);
		}

		// The built-ins in the TFunction form ProcessTypeConverter hands out, built once.
		const FRealtimeMeshElementConverters& GetBuiltInConverterFunctions(int32 Index)
		{
			static const TArray<FRealtimeMeshElementConverters> Functions = []()
			{
				TArray<FRealtimeMeshElementConverters> Result;
				Result.Reserve(NumBuiltInConverters);
				for (const FBuiltInConverter& BuiltIn : GBuiltInConverters)
				{
					Result.Emplace(FRealtimeMeshElementDataConverter(BuiltIn.SingleElement), FRealtimeMeshContiguousElementDataConverter(BuiltIn.ContiguousArray));
				}
				return Result;
			}();
			return Functions[Index];
		}

		// Converters registered at runtime. Held by shared reference so a handle keeps its converter
		// alive across a concurrent Register/Unregister.
		struct FRegisteredConverters
		{
			FRWLock Lock;
			TMap<FRealtimeMeshElementConversionKey, TSharedRef<const FRealtimeMeshElementConverters, ESPMode::ThreadSafe>> Converters;
		};

		FRegisteredConverters& GetRegisteredConverters()
		{
			static FRegisteredConverters Registered;
			return Registered;
		}
	}

	bool FRealtimeMeshTypeConversionUtilities::CanConvert(const FRealtimeMeshElementType& FromType, const FRealtimeMeshElementType& ToType)
	{
		if (IsBuiltInConverterInUse(FindBuiltInConverter(FromType, ToType)))
		{
			return true;
		}
		FRegisteredConverters& Registered = GetRegisteredConverters();
		FReadScopeLock ScopeLock(Registered.Lock);
		return Registered.Converters.Contains(FRealtimeMeshElementConversionKey(FromType, ToType));
	}

	void FRealtimeMeshTypeConversionUtilities::ProcessTypeConverter(const FRealtimeMeshElementType& FromType, const FRealtimeMeshElementType& ToType, TFunctionRef<void(const FRealtimeMeshElementConverters&)> Func)
	{
		const int32 BuiltIn = FindBuiltInConverter(FromType, ToType);
		if (IsBuiltInConverterInUse(BuiltIn))
		{
			Func(GetBuiltInConverterFunctions(BuiltIn));
			return;
		}
		FRegisteredConverters& Registered = GetRegisteredConverters();
		FReadScopeLock ScopeLock(Registered.Lock);
		Func(*Registered.Converters.FindChecked(FRealtimeMeshElementConversionKey(FromType, ToType)));
	}

	FRealtimeMeshElementConverterHandle FRealtimeMeshTypeConversionUtilities::FindTypeConverter(const FRealtimeMeshElementType& FromType, const FRealtimeMeshElementType& ToType)
	{
		FRealtimeMeshElementConverterHandle Handle;
		const int32 BuiltIn = FindBuiltInConverter(FromType, ToType);
		if (IsBuiltInConverterInUse(BuiltIn))
		{
			Handle.SingleElement = GBuiltInConverters[BuiltIn].SingleElement;
			Handle.ContiguousArray = GBuiltInConverters[BuiltIn].ContiguousArray;
			Handle.bIdentity = FromType == ToType;
			return Handle;
		}
		FRegisteredConverters& Registered = GetRegisteredConverters();
		FReadScopeLock ScopeLock(Registered.Lock);
		if (const TSharedRef<const FRealtimeMeshElementConverters, ESPMode::ThreadSafe>* Found = Registered.Converters.Find(FRealtimeMeshElementConversionKey(FromType, ToType)))
		{
			Handle.Registered = *Found;
		}
		return Handle;
	}

	void FRealtimeMeshTypeConversionUtilities::RegisterTypeConverter(const FRealtimeMeshElementType& FromType, const FRealtimeMeshElementType& ToType,
	                                                                 const FRealtimeMeshElementConverters& Converters)
	{
		FRegisteredConverters& Registered = GetRegisteredConverters();
		FWriteScopeLock ScopeLock(Registered.Lock);
		Registered.Converters.Add(FRealtimeMeshElementConversionKey(FromType, ToType), MakeShared<FRealtimeMeshElementConverters, ESPMode::ThreadSafe>(Converters));
		const int32 BuiltIn = FindBuiltInConverter(FromType, ToType);
		if (BuiltIn != INDEX_NONE)
		{
			GBuiltInConverterReplaced[BuiltIn].store(true, std::memory_order_release);
		}
	}

	void FRealtimeMeshTypeConversionUtilities::UnregisterTypeConverter(const FRealtimeMeshElementType& FromType, const FRealtimeMeshElementType& ToType)
	{
		FRegisteredConverters& Registered = GetRegisteredConverters();
		FWriteScopeLock ScopeLock(Registered.Lock);
		Registered.Converters.Remove(FRealtimeMeshElementConversionKey(FromType, ToType));
		const int32 BuiltIn = FindBuiltInConverter(FromType, ToType);
		if (BuiltIn != INDEX_NONE)
		{
			GBuiltInConverterReplaced[BuiltIn].store(true, std::memory_order_release);
		}
	}
}
