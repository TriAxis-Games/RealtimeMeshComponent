// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.


#include "Core/RealtimeMeshDataStream.h"
#include "Misc/ScopeLock.h"

#include <string>


namespace RealtimeMesh::NatVis
{
	template <typename DatumType, typename PrintType = DatumType>
	std::string ReadDatumAsString(const FRealtimeMeshStream& Stream, int32 Row, int32 ElementIndex, int32 DatumIndex)
	{
		return std::to_string(static_cast<PrintType>(*(reinterpret_cast<const DatumType*>(Stream.GetDataRawAtVertex(Row, ElementIndex)) + DatumIndex)));
	}

	std::string GetRowElementAsString(const FRealtimeMeshStream& Stream, int32 Row, int32 Element) noexcept
	{
		std::string (*DatumReader)(const FRealtimeMeshStream&, int32, int32, int32);
		switch (Stream.GetLayout().GetElementType().GetDatumType())
		{
		case ERealtimeMeshDatumType::UInt8: DatumReader = &ReadDatumAsString<uint8>; break;
		case ERealtimeMeshDatumType::Int8: DatumReader = &ReadDatumAsString<int8>; break;
		case ERealtimeMeshDatumType::UInt16: DatumReader = &ReadDatumAsString<uint16>; break;
		case ERealtimeMeshDatumType::Int16: DatumReader = &ReadDatumAsString<int16>; break;
		case ERealtimeMeshDatumType::UInt32: DatumReader = &ReadDatumAsString<uint32>; break;
		case ERealtimeMeshDatumType::Int32: DatumReader = &ReadDatumAsString<int32>; break;
		case ERealtimeMeshDatumType::Half: DatumReader = &ReadDatumAsString<FFloat16, float>; break;
		case ERealtimeMeshDatumType::Float: DatumReader = &ReadDatumAsString<float>; break;
		case ERealtimeMeshDatumType::Double: DatumReader = &ReadDatumAsString<double>; break;
		default:
			return "{ Unable to view data type }";
		}

		int32 NumDatums = Stream.GetLayout().GetElementType().GetNumDatums();

		std::string Result = "{ X:" + DatumReader(Stream, Row, Element, 0);

		if (NumDatums > 1)
		{
			Result += ", Y:" + DatumReader(Stream, Row, Element, 1);

			if (NumDatums > 2)
			{
				Result += ", Z:" + DatumReader(Stream, Row, Element, 2);

				if (NumDatums > 3)
				{
					Result += ", W:" + DatumReader(Stream, Row, Element, 3);
				}
			}
		}

		Result += " }";
		return Result;
	}

	// Called only by the debugger visualizer (Extras/RealtimeMeshComponent.natvis); exported so the linker keeps it.
	REALTIMEMESHCOMPONENT_API std::string GetRowAsString(const FRealtimeMeshStream& Stream, int32 Row) noexcept;
	std::string GetRowAsString(const FRealtimeMeshStream& Stream, int32 Row) noexcept
	{
		if (Stream.GetLayout().GetNumElements() > 1)
		{
			std::string Result = "{ ";
			for (int32 Element = 0; Element < Stream.GetLayout().GetNumElements(); ++Element)
			{
				Result += GetRowElementAsString(Stream, Row, Element);
				if (Element < Stream.GetLayout().GetNumElements() - 1)
				{
					Result += ", ";
				}
			}

			Result += " }";
			return Result;
		}

		return GetRowElementAsString(Stream, Row, 0);
	}
}


RealtimeMesh::FRealtimeMeshStreamSchema::FRealtimeMeshStreamSchema(const FRealtimeMeshStreamKey& InKey, const FRealtimeMeshElementType& InCanonicalType,
	std::initializer_list<FRealtimeMeshElementType> InNativeTypes, int32 InMinElements, int32 InMaxElements,
	ERealtimeMeshStreamRowDomain InDomain, bool bInBoundOnGPU, const FRealtimeMeshStreamDefaultRowValue& InDefaultRow)
	: Key(InKey)
	, CanonicalType(InCanonicalType)
	, NativeTypes(InNativeTypes)
	, MinElements(InMinElements)
	, MaxElements(InMaxElements)
	, Domain(InDomain)
	, bBoundOnGPU(bInBoundOnGPU)
	, DefaultRow(InDefaultRow)
{
}

bool RealtimeMesh::FRealtimeMeshStreamSchema::IsNativeType(const FRealtimeMeshElementType& ElementType) const
{
	return NativeTypes.Contains(ElementType);
}

bool RealtimeMesh::FRealtimeMeshStreamSchema::AcceptsElementType(const FRealtimeMeshElementType& ElementType) const
{
	return IsNativeType(ElementType) || FRealtimeMeshTypeConversionUtilities::CanConvert(ElementType, CanonicalType);
}

bool RealtimeMesh::FRealtimeMeshStreamSchema::AcceptsElementCount(int32 NumElements) const
{
	if (Domain == ERealtimeMeshStreamRowDomain::TriangleIndices)
	{
		return NumElements == 1 || NumElements == 3;
	}
	return NumElements >= MinElements && NumElements <= MaxElements;
}

bool RealtimeMesh::FRealtimeMeshStreamSchema::AcceptsLayout(const FRealtimeMeshBufferLayout& Layout) const
{
	return Layout.IsValid() && AcceptsElementCount(Layout.GetNumElements()) && AcceptsElementType(Layout.GetElementType());
}

RealtimeMesh::FRealtimeMeshBufferLayout RealtimeMesh::FRealtimeMeshStreamSchema::GetStorageLayout(const FRealtimeMeshBufferLayout& Layout) const
{
	return IsNativeType(Layout.GetElementType()) ? Layout : FRealtimeMeshBufferLayout(CanonicalType, Layout.GetNumElements());
}

RealtimeMesh::FRealtimeMeshStreamDefaultRowValue RealtimeMesh::FRealtimeMeshStreamSchema::GetDefaultRowValue(const FRealtimeMeshBufferLayout& Layout) const
{
	if (!DefaultRow.HasData())
	{
		return FRealtimeMeshStreamDefaultRowValue();
	}
	if (DefaultRow.GetLayout() == Layout)
	{
		return DefaultRow;
	}

	const FRealtimeMeshElementConverterHandle Converter = FRealtimeMeshTypeConversionUtilities::FindTypeConverter(DefaultRow.GetLayout().GetElementType(), Layout.GetElementType());
	checkf(Converter.IsValid() && DefaultRow.GetLayout().GetNumElements() == Layout.GetNumElements(),
		TEXT("Stream %s: the default row can't be converted to the requested layout."), *Key.ToString());

	TArray<uint8, TInlineAllocator<64>> Converted;
	Converted.SetNumUninitialized(FRealtimeMeshBufferLayoutUtilities::GetElementStride(Layout.GetElementType()) * Layout.GetNumElements());
	ConvertRowValue(Converter, DefaultRow.GetDataPtr(), DefaultRow.GetData().Num(), Converted.GetData(), Converted.Num(), Layout.GetNumElements());
	return FRealtimeMeshStreamDefaultRowValue(Layout, MoveTemp(Converted));
}

bool RealtimeMesh::FRealtimeMeshStreamSchema::IsDrawable(const FRealtimeMeshElementType& ElementType) const
{
	return !bBoundOnGPU || IsNativeType(ElementType);
}

namespace RealtimeMesh
{
	namespace
	{
		FString GetElementTypeName(const FRealtimeMeshElementType& ElementType)
		{
			struct FNamedType
			{
				FRealtimeMeshElementType Type;
				const TCHAR* Name;
			};
			static const FNamedType NamedTypes[] =
			{
				{ GetRealtimeMeshDataElementType<uint16>(), TEXT("uint16") },
				{ GetRealtimeMeshDataElementType<int16>(), TEXT("int16") },
				{ GetRealtimeMeshDataElementType<uint32>(), TEXT("uint32") },
				{ GetRealtimeMeshDataElementType<int32>(), TEXT("int32") },
				{ GetRealtimeMeshDataElementType<float>(), TEXT("float") },
				{ GetRealtimeMeshDataElementType<FVector2f>(), TEXT("FVector2f") },
				{ GetRealtimeMeshDataElementType<FVector3f>(), TEXT("FVector3f") },
				{ GetRealtimeMeshDataElementType<FVector4f>(), TEXT("FVector4f or FLinearColor") },
				{ GetRealtimeMeshDataElementType<FFloat16>(), TEXT("FFloat16") },
				{ GetRealtimeMeshDataElementType<FVector2DHalf>(), TEXT("FVector2DHalf") },
				{ GetRealtimeMeshDataElementType<FColor>(), TEXT("FColor") },
				{ GetRealtimeMeshDataElementType<FPackedNormal>(), TEXT("FPackedNormal") },
				{ GetRealtimeMeshDataElementType<FPackedRGBA16N>(), TEXT("FPackedRGBA16N") },
				{ GetRealtimeMeshDataElementType<double>(), TEXT("double") },
				{ GetRealtimeMeshDataElementType<FVector2d>(), TEXT("FVector2d") },
				{ GetRealtimeMeshDataElementType<FVector3d>(), TEXT("FVector3d") },
				{ GetRealtimeMeshDataElementType<FVector4d>(), TEXT("FVector4d") },
			};
			for (const FNamedType& Named : NamedTypes)
			{
				if (Named.Type == ElementType)
				{
					return Named.Name;
				}
			}
			return ElementType.ToString();
		}
	}
}

void RealtimeMesh::FRealtimeMeshStreamSchema::WarnIfNotDrawable(const FRealtimeMeshBufferLayout& Layout) const
{
	if (IsDrawable(Layout.GetElementType()))
	{
		return;
	}

	static FCriticalSection WarnedLock;
	static TSet<uint32> Warned;
	{
		FScopeLock Lock(&WarnedLock);
		bool bAlreadyWarned = false;
		Warned.Add(HashCombine(GetTypeHash(Key), GetTypeHash(Layout.GetElementType())), &bAlreadyWarned);
		if (bAlreadyWarned)
		{
			return;
		}
	}

	FString DrawableTypes;
	for (const FRealtimeMeshElementType& Native : NativeTypes)
	{
		DrawableTypes += (DrawableTypes.IsEmpty() ? TEXT("") : TEXT(" or ")) + GetElementTypeName(Native);
	}
	UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("Stream %s holds %s, which the GPU can't draw from; use %s."),
		*Key.GetName().ToString(), *GetElementTypeName(Layout.GetElementType()), *DrawableTypes);
}

namespace RealtimeMesh
{
	namespace
	{
		// Built on first use: the keys are statics of another translation unit.
		const TArray<FRealtimeMeshStreamSchema>& GetStreamSchemas()
		{
			static const TArray<FRealtimeMeshStreamSchema> Schemas = []()
			{
				const FRealtimeMeshElementType Float3 = GetRealtimeMeshDataElementType<FVector3f>();
				const FRealtimeMeshElementType Float2 = GetRealtimeMeshDataElementType<FVector2f>();
				const FRealtimeMeshElementType Half2 = GetRealtimeMeshDataElementType<FVector2DHalf>();
				const FRealtimeMeshElementType Color = GetRealtimeMeshDataElementType<FColor>();
				const FRealtimeMeshElementType PackedNormal = GetRealtimeMeshDataElementType<FPackedNormal>();
				const FRealtimeMeshElementType PackedRGBA16N = GetRealtimeMeshDataElementType<FPackedRGBA16N>();
				const FRealtimeMeshElementType UInt16 = GetRealtimeMeshDataElementType<uint16>();
				const FRealtimeMeshElementType Int16 = GetRealtimeMeshDataElementType<int16>();
				const FRealtimeMeshElementType UInt32 = GetRealtimeMeshDataElementType<uint32>();
				const FRealtimeMeshElementType Int32 = GetRealtimeMeshDataElementType<int32>();

				using EDomain = ERealtimeMeshStreamRowDomain;
				const FRealtimeMeshStreamDefaultRowValue TangentsDefault = FRealtimeMeshStreamDefaultRowValue::Create(
					TRealtimeMeshTangents<FVector4f>(FVector3f::ZAxisVector, FVector3f::XAxisVector));
				const FRealtimeMeshStreamDefaultRowValue ColorDefault = FRealtimeMeshStreamDefaultRowValue::Create(FColor::White);

				TArray<FRealtimeMeshStreamSchema> Result;
				Result.Emplace(FRealtimeMeshStreams::Position, Float3, std::initializer_list<FRealtimeMeshElementType>{ Float3 }, 1, 1, EDomain::Vertex, true);
				Result.Emplace(FRealtimeMeshStreams::PositionPrev, Float3, std::initializer_list<FRealtimeMeshElementType>{ Float3 }, 1, 1, EDomain::Vertex, true);
				Result.Emplace(FRealtimeMeshStreams::Tangents, PackedNormal, std::initializer_list<FRealtimeMeshElementType>{ PackedNormal, PackedRGBA16N }, 2, 2, EDomain::Vertex, true, TangentsDefault);
				Result.Emplace(FRealtimeMeshStreams::TexCoords, Float2, std::initializer_list<FRealtimeMeshElementType>{ Float2, Half2 }, 1, REALTIME_MESH_MAX_TEX_COORDS, EDomain::Vertex, true);
				Result.Emplace(FRealtimeMeshStreams::Color, Color, std::initializer_list<FRealtimeMeshElementType>{ Color }, 1, 1, EDomain::Vertex, true, ColorDefault);
				Result.Emplace(FRealtimeMeshStreams::Triangles, UInt32, std::initializer_list<FRealtimeMeshElementType>{ UInt16, Int16, UInt32, Int32 }, 1, 3, EDomain::TriangleIndices, true);
				// The depth-only streams are stored only; the deprecated builder functions still lay them out and grow them.
				PRAGMA_DISABLE_DEPRECATION_WARNINGS
				Result.Emplace(FRealtimeMeshStreams::DepthOnlyTriangles, UInt32, std::initializer_list<FRealtimeMeshElementType>{ UInt16, Int16, UInt32, Int32 }, 1, 3, EDomain::TriangleIndices, false);
				Result.Emplace(FRealtimeMeshStreams::PolyGroups, UInt32, std::initializer_list<FRealtimeMeshElementType>{ UInt16, Int16, UInt32, Int32 }, 1, 1, EDomain::Triangle, false);
				Result.Emplace(FRealtimeMeshStreams::DepthOnlyPolyGroups, UInt32, std::initializer_list<FRealtimeMeshElementType>{ UInt16, Int16, UInt32, Int32 }, 1, 1, EDomain::Triangle, false);
				PRAGMA_ENABLE_DEPRECATION_WARNINGS
				return Result;
			}();
			return Schemas;
		}
	}
}

const RealtimeMesh::FRealtimeMeshStreamSchema* RealtimeMesh::FRealtimeMeshStreamSchema::Find(const FRealtimeMeshStreamKey& Key)
{
	return GetStreamSchemas().FindByPredicate([&](const FRealtimeMeshStreamSchema& Schema) { return Schema.Key == Key; });
}

const RealtimeMesh::FRealtimeMeshStreamSchema& RealtimeMesh::FRealtimeMeshStreamSchema::FindChecked(const FRealtimeMeshStreamKey& Key)
{
	const FRealtimeMeshStreamSchema* Schema = Find(Key);
	checkf(Schema, TEXT("%s is not a well-known stream."), *Key.ToString());
	return *Schema;
}

TConstArrayView<RealtimeMesh::FRealtimeMeshStreamSchema> RealtimeMesh::FRealtimeMeshStreamSchema::GetAll()
{
	return GetStreamSchemas();
}

bool RealtimeMesh::FRealtimeMeshStreamSchema::NormalizeTriangleIndices(FRealtimeMeshStream& Stream)
{
	if (Stream.GetNumElements() == 3)
	{
		return true;
	}
	if (Stream.GetNumElements() != 1 || Stream.Num() % 3 != 0)
	{
		return false;
	}

	FRealtimeMeshStream Triples(Stream.GetStreamKey(), FRealtimeMeshBufferLayout(Stream.GetElementType(), 3));
	Triples.SetNumUninitialized(Stream.Num() / 3);
	FMemory::Memcpy(Triples.GetData(), Stream.GetData(), static_cast<SIZE_T>(Stream.Num()) * Stream.GetStride());
	Stream = MoveTemp(Triples);
	return true;
}


void RealtimeMesh::FRealtimeMeshStream::ReattachAfterAssign(FRealtimeMeshStreamLinkage* KeptLinkage)
{
	if (!KeptLinkage)
	{
		return;
	}

	KeptLinkage->HandleLayoutChanged(this);
	const FRealtimeMeshStreamDefaultRowValue* DefaultValue = KeptLinkage->FindDefaultRowValue(this);
	check(DefaultValue);
	KeptLinkage->ConformStream(this, *DefaultValue);
	Linkage = KeptLinkage;
	KeptLinkage->CheckStreams();
}

void RealtimeMesh::FRealtimeMeshStreamLinkage::HandleStreamRemoved(FRealtimeMeshStream* Stream)
{
	RemoveStream(Stream);
}

void RealtimeMesh::FRealtimeMeshStreamLinkage::HandleLayoutChanged(FRealtimeMeshStream* Stream)
{
	const int32 Index = LinkedStreams.IndexOfByPredicate([&](const FStreamLinkageInfo& Info) { return Info.Stream == Stream; });
	if (Index == INDEX_NONE)
	{
		return;
	}

	const FRealtimeMeshStreamDefaultRowValue& OldValue = LinkedStreams[Index].DefaultRowValue;
	const FRealtimeMeshBufferLayout& NewLayout = Stream->GetLayout();
	if (!OldValue.HasData() || OldValue.GetLayout() == NewLayout)
	{
		return;
	}

	// An unconvertible default falls back to zero-filled rows.
	const FRealtimeMeshStreamDefaultRowValue NewValue = [&]()
	{
		const FRealtimeMeshElementType FromType = OldValue.GetLayout().GetElementType();
		const FRealtimeMeshElementType ToType = NewLayout.GetElementType();
		if (OldValue.GetLayout().GetNumElements() != NewLayout.GetNumElements() || !FRealtimeMeshTypeConversionUtilities::CanConvert(FromType, ToType))
		{
			return FRealtimeMeshStreamDefaultRowValue();
		}
		TArray<uint8, TInlineAllocator<64>> Converted;
		Converted.SetNumUninitialized(Stream->GetStride());
		ConvertRowValue(FRealtimeMeshTypeConversionUtilities::FindTypeConverter(FromType, ToType), OldValue.GetDataPtr(), OldValue.GetData().Num(), Converted.GetData(), Converted.Num(), NewLayout.GetNumElements());
		return FRealtimeMeshStreamDefaultRowValue(NewLayout, MoveTemp(Converted));
	}();

	LinkedStreams.RemoveAt(Index, 1, EAllowShrinking::No);
	LinkedStreams.EmplaceAt(Index, Stream, NewValue);
}

#if DO_CHECK
void RealtimeMesh::FRealtimeMeshStreamLinkage::CheckStreams()
{
	bool bIsFirst = true;
	int32 MaxSize = INDEX_NONE;
	int32 Num = INDEX_NONE;

	ForEachStream([&](FRealtimeMeshStream& CurrentStream, const FRealtimeMeshStreamDefaultRowValue& DefaultValue)
	{
		check(CurrentStream.Linkage == this);

		if (bIsFirst)
		{
			MaxSize = CurrentStream.ArrayMax;
			Num = CurrentStream.ArrayNum;
			bIsFirst = false;
		}
		else
		{
			check(CurrentStream.ArrayMax == MaxSize);
			check(CurrentStream.ArrayNum == Num);
		}
	});
}
#endif // DO_CHECK

RealtimeMesh::FRealtimeMeshStreamLinkage::~FRealtimeMeshStreamLinkage()
{
	CheckStreams();
	while (LinkedStreams.Num() > 0)
	{
		LinkedStreams[0].Stream->UnLink();
	}
}


bool RealtimeMesh::FRealtimeMeshStreamLinkage::ContainsStream(const FRealtimeMeshStream* Stream) const
{
	return LinkedStreams.FindByPredicate([&](const FStreamLinkageInfo& Linkage)
	{
		return Linkage.Stream == Stream;
	}) != nullptr;
}

bool RealtimeMesh::FRealtimeMeshStreamLinkage::ContainsStream(const FRealtimeMeshStream& Stream) const
{
	return ContainsStream(&Stream);
}

void RealtimeMesh::FRealtimeMeshStreamLinkage::ConformStream(FRealtimeMeshStream* Stream, const FRealtimeMeshStreamDefaultRowValue& DefaultValue)
{
	check(Stream && Stream->Linkage == nullptr);

	const FStreamLinkageInfo* Reference = LinkedStreams.FindByPredicate([&](const FStreamLinkageInfo& Info) { return Info.Stream != Stream; });
	if (!Reference)
	{
		return;
	}

	const int32 TargetNum = Reference->Stream->ArrayNum;
	const int32 ExistingNum = Stream->Num();
	if (ExistingNum > TargetNum)
	{
		UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("Stream %s has %d rows but the streams it is linked with have %d; the extra rows were dropped."),
			*Stream->GetStreamKey().ToString(), ExistingNum, TargetNum);
		Stream->SetNumUninitialized(TargetNum, false);
	}

	Stream->ResizeAllocation(Reference->Stream->ArrayMax);

	// Fill new rows with the stream's default (not zero), or a late-bound color stream would be transparent black.
	if (TargetNum > ExistingNum)
	{
		Stream->SetNumUninitialized(TargetNum, false);
		Stream->FillRange(ExistingNum, TargetNum - ExistingNum, DefaultValue);
	}
}

const RealtimeMesh::FRealtimeMeshStreamDefaultRowValue* RealtimeMesh::FRealtimeMeshStreamLinkage::FindDefaultRowValue(const FRealtimeMeshStream* Stream) const
{
	const FStreamLinkageInfo* Info = LinkedStreams.FindByPredicate([&](const FStreamLinkageInfo& Entry) { return Entry.Stream == Stream; });
	return Info ? &Info->DefaultRowValue : nullptr;
}

void RealtimeMesh::FRealtimeMeshStreamLinkage::BindStream(FRealtimeMeshStream* Stream,
                                                          const FRealtimeMeshStreamDefaultRowValue& DefaultValue)
{
	check(Stream && Stream->Linkage == nullptr);

	check(LinkedStreams.FindByPredicate([&](const FStreamLinkageInfo& Linkage) { return Linkage.Stream == Stream; }) ==
		nullptr);
	ConformStream(Stream, DefaultValue);

	LinkedStreams.Emplace(Stream, DefaultValue);
	Stream->Linkage = this;
	CheckStreams();
}

void RealtimeMesh::FRealtimeMeshStreamLinkage::BindStream(FRealtimeMeshStream& Stream,
                                                          const FRealtimeMeshStreamDefaultRowValue& DefaultValue)
{
	BindStream(&Stream, DefaultValue);
}

void RealtimeMesh::FRealtimeMeshStreamLinkage::RemoveStream(const FRealtimeMeshStream* Stream)
{
	check(Stream && Stream->Linkage == this);

	const_cast<FRealtimeMeshStream*>(Stream)->Linkage = nullptr;
	LinkedStreams.RemoveAll([&](const FStreamLinkageInfo& Linkage) { return Linkage.Stream == Stream; });
	CheckStreams();
}

void RealtimeMesh::FRealtimeMeshStreamLinkage::RemoveStream(const FRealtimeMeshStream& Stream)
{
	RemoveStream(&Stream);
}

int32 RealtimeMesh::FRealtimeMeshStreamLinkage::GetNumRows() const
{
	if (LinkedStreams.Num() == 0)
	{
		return 0;
	}
	// All linked streams share Num by invariant.
	return LinkedStreams[0].Stream->ArrayNum;
}

void RealtimeMesh::FRealtimeMeshStreamLinkage::ResizeAllStreamAllocations(int32 NewCapacityRows)
{
	for (FStreamLinkageInfo& Info : LinkedStreams)
	{
		FRealtimeMeshStream* Stream = Info.Stream;
		check(Stream->ArrayNum <= NewCapacityRows);
		if (NewCapacityRows != Stream->ArrayMax)
		{
			Stream->Allocator.ResizeAllocation(Stream->ArrayNum, NewCapacityRows, Stream->Stride, Stream->Alignment);
			Stream->ArrayMax = NewCapacityRows;
		}
	}
}

void RealtimeMesh::FRealtimeMeshStreamLinkage::SetAllStreamsNum(int32 NewNum, bool bFillNewRows, const FRealtimeMeshStream* Unfilled)
{
	for (FStreamLinkageInfo& Info : LinkedStreams)
	{
		FRealtimeMeshStream* Stream = Info.Stream;
		check(NewNum <= Stream->ArrayMax);
		const int32 OldNum = Stream->ArrayNum;
		Stream->ArrayNum = NewNum;
		if (bFillNewRows && NewNum > OldNum && Stream != Unfilled)
		{
			Stream->FillRange(OldNum, NewNum - OldNum, Info.DefaultRowValue);
		}
	}
}

int32 RealtimeMesh::FRealtimeMeshStreamLinkage::GrowRows(int32 NumRows, const FRealtimeMeshStream& SlackSource, bool bFillNewRows, const FRealtimeMeshStream* Unfilled)
{
	check(NumRows >= 0);
	const int32 OldNum = SlackSource.ArrayNum;
	// Also guards against a negative count when checks are compiled out.
	if (NumRows <= 0)
	{
		return OldNum;
	}

	const int32 NewNum = OldNum + NumRows;
	if (NewNum > SlackSource.ArrayMax)
	{
		ResizeAllStreamAllocations(SlackSource.Allocator.CalculateSlackGrow(NewNum, SlackSource.ArrayMax, SlackSource.Stride, SlackSource.Alignment));
	}
	SetAllStreamsNum(NewNum, bFillNewRows, Unfilled);
	return OldNum;
}

void RealtimeMesh::FRealtimeMeshStreamLinkage::MatchStream(const FRealtimeMeshStream& Source)
{
	ResizeAllStreamAllocations(Source.ArrayMax);
	SetAllStreamsNum(Source.ArrayNum, true);
}

int32 RealtimeMesh::FRealtimeMeshStreamLinkage::AddRowsUninitialized(int32 NumRows)
{
	check(NumRows >= 0);
	if (LinkedStreams.Num() == 0)
	{
		return 0;
	}
	// The first member's slack policy picks one capacity for every member.
	return GrowRows(NumRows, *LinkedStreams[0].Stream, false, nullptr);
}

int32 RealtimeMesh::FRealtimeMeshStreamLinkage::AddRowsDefaulted(int32 NumRows)
{
	check(NumRows >= 0);
	if (LinkedStreams.Num() == 0)
	{
		return 0;
	}
	return GrowRows(NumRows, *LinkedStreams[0].Stream, true, nullptr);
}

int32 RealtimeMesh::FRealtimeMeshStreamLinkage::SetNumRows(int32 NewNum)
{
	check(NewNum >= 0);
	if (LinkedStreams.Num() == 0)
	{
		return 0;
	}

	FRealtimeMeshStream* Leader = LinkedStreams[0].Stream;
	const int32 OldNum = Leader->ArrayNum;

	if (NewNum > OldNum)
	{
		AddRowsDefaulted(NewNum - OldNum);
	}
	else if (NewNum < OldNum)
	{
		RemoveRows(NewNum, OldNum - NewNum);
	}
	return OldNum;
}

void RealtimeMesh::FRealtimeMeshStreamLinkage::RemoveRows(int32 StartIdx, int32 Count, bool bAllowShrinking)
{
	check(StartIdx >= 0 && Count >= 0);
	if (Count == 0 || LinkedStreams.Num() == 0)
	{
		return;
	}

	FRealtimeMeshStream* Leader = LinkedStreams[0].Stream;
	check(StartIdx + Count <= Leader->ArrayNum);

	const int32 NumToMove = Leader->ArrayNum - StartIdx - Count;

	for (FStreamLinkageInfo& Info : LinkedStreams)
	{
		FRealtimeMeshStream* Stream = Info.Stream;
		if (NumToMove > 0)
		{
			uint8* Base = reinterpret_cast<uint8*>(Stream->Allocator.GetAllocation());
			FMemory::Memmove(
				Base + StartIdx * Stream->Stride,
				Base + (StartIdx + Count) * Stream->Stride,
				NumToMove * Stream->Stride);
		}
		Stream->ArrayNum -= Count;
	}

	if (bAllowShrinking)
	{
		const int32 NewCapacity = Leader->Allocator.CalculateSlackShrink(Leader->ArrayNum, Leader->ArrayMax, Leader->Stride, Leader->Alignment);
		if (NewCapacity != Leader->ArrayMax)
		{
			ResizeAllStreamAllocations(NewCapacity);
		}
	}
}

void RealtimeMesh::FRealtimeMeshStreamLinkage::ReserveRows(int32 NumRows)
{
	check(NumRows >= 0);
	if (LinkedStreams.Num() == 0)
	{
		return;
	}
	FRealtimeMeshStream* Leader = LinkedStreams[0].Stream;
	if (NumRows > Leader->ArrayMax)
	{
		ResizeAllStreamAllocations(NumRows);
	}
}
