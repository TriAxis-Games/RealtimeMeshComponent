// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Core/RealtimeMeshDynamicBuilder.h"

namespace RealtimeMesh
{
	namespace
	{
		// Rows the linkage adds to Stream take its key's default.
		FRealtimeMeshStreamDefaultRowValue DefaultRowFor(const FRealtimeMeshStream& Stream)
		{
			return FRealtimeMeshStreamSchema::FindChecked(Stream.GetStreamKey()).GetDefaultRowValue(Stream.GetLayout());
		}

		// The layout a stream enabled with ElementType is stored in: the requested one, which must be
		// valid for the key.
		FRealtimeMeshBufferLayout RequestedLayout(const FRealtimeMeshStreamKey& Key, const FRealtimeMeshElementType& ElementType, int32 NumElements)
		{
			const FRealtimeMeshStreamSchema& Schema = FRealtimeMeshStreamSchema::FindChecked(Key);
			const FRealtimeMeshBufferLayout Layout(ElementType, NumElements);
			checkf(Schema.AcceptsLayout(Layout), TEXT("%s can't be stored in this element type (see FRealtimeMeshStreamSchema)."), *Key.ToString());
			Schema.WarnIfNotDrawable(Layout);
			return Layout;
		}

		// The existing stream for Key when its layout is valid for the key, in the type it has. A
		// triangle index stream with one index per row is laid out as three per row (same bytes).
		FRealtimeMeshStream* FindValidStream(FRealtimeMeshStreamSet& Streams, const FRealtimeMeshStreamKey& Key)
		{
			FRealtimeMeshStream* Stream = Streams.Find(Key);
			const FRealtimeMeshStreamSchema& Schema = FRealtimeMeshStreamSchema::FindChecked(Key);
			if (!Stream || !Schema.AcceptsLayout(Stream->GetLayout()))
			{
				return nullptr;
			}
			if (Schema.Domain == ERealtimeMeshStreamRowDomain::TriangleIndices)
			{
				const bool bWholeTriangles = FRealtimeMeshStreamSchema::NormalizeTriangleIndices(*Stream);
				if (!bWholeTriangles)
				{
					return nullptr;
				}
			}
			Schema.WarnIfNotDrawable(Stream->GetLayout());
			return Stream;
		}

		// FindValidStream for an optional stream: one the set has in a layout the builder can't use is
		// left out of the builder, and said so.
		FRealtimeMeshStream* FindValidOptionalStream(FRealtimeMeshStreamSet& Streams, const FRealtimeMeshStreamKey& Key)
		{
			FRealtimeMeshStream* Stream = FindValidStream(Streams, Key);
			if (!Stream)
			{
				if (const FRealtimeMeshStream* Unusable = AsConst(Streams).Find(Key))
				{
					UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("FRealtimeMeshDynamicBuilder: the %s stream's layout (%s) isn't valid for it (see FRealtimeMeshStreamSchema), so the builder leaves it out."),
						*Key.ToString(), *Unusable->GetLayout().ToString());
				}
			}
			return Stream;
		}

		// Converts an enabled stream to the layout asked for, keeping its rows.
		void ConvertEnabledStream(FRealtimeMeshStream& Stream, const FRealtimeMeshBufferLayout& Layout)
		{
			if (!Stream.ConvertTo(Layout))
			{
				UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("FRealtimeMeshDynamicBuilder: the %s stream can't be converted from %s to %s, so it keeps its layout."),
					*Stream.GetStreamKey().ToString(), *Stream.GetLayout().ToString(), *Layout.ToString());
			}
		}

		// The largest value an index or poly group element type holds.
		uint32 IntegerLimit(const FRealtimeMeshElementType& ElementType)
		{
			switch (ElementType.GetDatumType())
			{
			case ERealtimeMeshDatumType::UInt16: return MAX_uint16;
			case ERealtimeMeshDatumType::Int16: return MAX_int16;
			case ERealtimeMeshDatumType::Int32: return MAX_int32;
			default: return MAX_uint32;
			}
		}

		// The 32 bit type a 16 bit index or poly group type widens to, keeping its signedness.
		FRealtimeMeshElementType WidenedIntegerType(const FRealtimeMeshElementType& ElementType)
		{
			return ElementType.GetDatumType() == ERealtimeMeshDatumType::Int16 ? GetRealtimeMeshDataElementType<int32>() : GetRealtimeMeshDataElementType<uint32>();
		}
	}

	FRealtimeMeshDynamicBuilder::FRealtimeMeshDynamicBuilder(FRealtimeMeshStreamSet& InStreams)
		: Streams(InStreams)
	{
		const FRealtimeMeshStreamSchema& PositionSchema = FRealtimeMeshStreamSchema::FindChecked(FRealtimeMeshStreams::Position);
		FRealtimeMeshStream& PositionStream = Streams.FindOrAdd(FRealtimeMeshStreams::Position, FRealtimeMeshBufferLayout(PositionSchema.CanonicalType, 1));
		Vertices = MakeUnique<TRealtimeMeshStreamBuilder<FVector3f, void>>(PositionStream);
		VerticesLinkage.BindStream(PositionStream, DefaultRowFor(PositionStream));

		// An existing triangle stream keeps its index width; narrowing it could truncate indices.
		const bool bHasTriangles = Streams.Contains(FRealtimeMeshStreams::Triangles);
		FRealtimeMeshStream* ExistingTriangles = FindValidStream(Streams, FRealtimeMeshStreams::Triangles);
		checkf(ExistingTriangles || !bHasTriangles, TEXT("The Triangles stream isn't a valid triangle index stream (see FRealtimeMeshStreamSchema)."));
		FRealtimeMeshStream& TriangleStream = ExistingTriangles
			? *ExistingTriangles
			: Streams.AddStream(FRealtimeMeshStreams::Triangles, GetRealtimeMeshBufferLayout<TIndex3<uint16>>());
		BindTriangleBuilder(TriangleStream);
		TrianglesLinkage.BindStream(TriangleStream, DefaultRowFor(TriangleStream));

		// Existing optional streams with a valid layout for their key are picked up in the type they
		// have; enabling a stream with the type it already has leaves its data as it is.
		if (const FRealtimeMeshStream* Existing = FindValidOptionalStream(Streams, FRealtimeMeshStreams::Tangents))
		{
			EnableTangents(Existing->GetLayout().GetElementType());
		}
		if (FRealtimeMeshStream* Existing = FindValidOptionalStream(Streams, FRealtimeMeshStreams::Color))
		{
			Colors = MakeUnique<TRealtimeMeshStreamBuilder<FColor, void>>(*Existing);
			VerticesLinkage.BindStream(*Existing, DefaultRowFor(*Existing));
		}
		if (const FRealtimeMeshStream* Existing = FindValidOptionalStream(Streams, FRealtimeMeshStreams::TexCoords))
		{
			EnableTexCoords(Existing->GetLayout().GetElementType(), Existing->GetLayout().GetNumElements());
		}
		if (const FRealtimeMeshStream* Existing = FindValidOptionalStream(Streams, FRealtimeMeshStreams::PolyGroups))
		{
			EnablePolyGroups(Existing->GetLayout().GetElementType());
		}
		// Existing depth-only triangles keep growing with their own rows, as data.
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		if (const FRealtimeMeshStream* Existing = FindValidOptionalStream(Streams, FRealtimeMeshStreams::DepthOnlyTriangles))
		{
			EnableDepthOnlyTriangles(Existing->GetLayout().GetElementType());
		}
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FRealtimeMeshStream& FRealtimeMeshDynamicBuilder::FindOrAddDepthOnlyPolyGroups(const FRealtimeMeshBufferLayout& PolyGroupLayout)
	{
		// An existing valid stream is kept in the type it has; a missing one is added with every row 0.
		if (FRealtimeMeshStream* Existing = FindValidStream(Streams, FRealtimeMeshStreams::DepthOnlyPolyGroups))
		{
			return *Existing;
		}
		return Streams.FindOrAdd(FRealtimeMeshStreams::DepthOnlyPolyGroups, PolyGroupLayout);
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	void FRealtimeMeshDynamicBuilder::EnableTangents(const FRealtimeMeshElementType& ElementType)
	{
		check(ElementType.IsValid());
		const FRealtimeMeshBufferLayout Layout = RequestedLayout(FRealtimeMeshStreams::Tangents, ElementType, 2);

		if (HasTangents())
		{
			if (Tangents->GetStream().GetLayout() != Layout)
			{
				FRealtimeMeshStream& Stream = Tangents->GetStream();
				ConvertEnabledStream(Stream, Layout);
				Tangents = MakeUnique<TRealtimeMeshStreamBuilder<TRealtimeMeshTangents<FVector4f>, void>>(Stream);
			}
			return;
		}

		FRealtimeMeshStream& Stream = Streams.FindOrAdd(FRealtimeMeshStreams::Tangents, Layout);
		Tangents = MakeUnique<TRealtimeMeshStreamBuilder<TRealtimeMeshTangents<FVector4f>, void>>(Stream);
		VerticesLinkage.BindStream(Stream, DefaultRowFor(Stream));
	}

	void FRealtimeMeshDynamicBuilder::DisableTangents()
	{
		if (!HasTangents()) return;
		VerticesLinkage.RemoveStream(Tangents->GetStream());
		Tangents.Reset();
		Streams.Remove(FRealtimeMeshStreams::Tangents);
	}

	void FRealtimeMeshDynamicBuilder::EnableColors()
	{
		if (HasColors()) return;
		FRealtimeMeshStream& Stream = Streams.FindOrAdd(FRealtimeMeshStreams::Color, GetRealtimeMeshBufferLayout<FColor>());
		Colors = MakeUnique<TRealtimeMeshStreamBuilder<FColor, void>>(Stream);
		VerticesLinkage.BindStream(Stream, DefaultRowFor(Stream));
	}

	void FRealtimeMeshDynamicBuilder::DisableColors()
	{
		if (!HasColors()) return;
		VerticesLinkage.RemoveStream(Colors->GetStream());
		Colors.Reset();
		Streams.Remove(FRealtimeMeshStreams::Color);
	}

	void FRealtimeMeshDynamicBuilder::EnableTexCoords(const FRealtimeMeshElementType& ElementType, int32 NumChannels)
	{
		check(ElementType.IsValid());
		NumChannels = FMath::Clamp(NumChannels, 1, REALTIME_MESH_MAX_TEX_COORDS);
		const FRealtimeMeshBufferLayout Layout = RequestedLayout(FRealtimeMeshStreams::TexCoords, ElementType, NumChannels);

		if (!HasTexCoords())
		{
			FRealtimeMeshStream& Stream = Streams.FindOrAdd(FRealtimeMeshStreams::TexCoords, Layout);
			VerticesLinkage.BindStream(Stream, DefaultRowFor(Stream));
			RebuildTexCoordChannels();
			return;
		}

		FRealtimeMeshStream& Stream = TexCoordChannels[0]->GetStream();
		const int32 OldNumChannels = Stream.GetLayout().GetNumElements();
		if (Stream.GetLayout() == Layout)
		{
			return;
		}
		if (OldNumChannels == NumChannels)
		{
			ConvertEnabledStream(Stream, Layout);
			RebuildTexCoordChannels();
			return;
		}

		// Another channel count: copy the channels both layouts have into a stream of the new layout, which
		// takes the old one's place (same key, same linkage).
		if (NumChannels < OldNumChannels && Stream.Num() > 0)
		{
			UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("FRealtimeMeshDynamicBuilder::EnableTexCoords: going from %d UV channels to %d drops channels %d to %d of %d rows."),
				OldNumChannels, NumChannels, NumChannels, OldNumChannels - 1, Stream.Num());
		}
		FRealtimeMeshStream Resized(FRealtimeMeshStreams::TexCoords, Layout);
		Resized.SetNumUninitialized(Stream.Num());
		const FRealtimeMeshStreamDefaultRowValue NewDefault = DefaultRowFor(Resized);
		Resized.FillRange(0, Resized.Num(), NewDefault);
		for (int32 Channel = 0; Channel < FMath::Min(OldNumChannels, NumChannels); ++Channel)
		{
			const TRealtimeMeshStridedStreamBuilder<const FVector2f, void> From(AsConst(Stream), Channel);
			TRealtimeMeshStridedStreamBuilder<FVector2f, void> To(Resized, Channel);
			for (int32 Row = 0; Row < Stream.Num(); ++Row)
			{
				To.Set(Row, From.GetValue(Row));
			}
		}
		VerticesLinkage.RemoveStream(Stream);
		TexCoordChannels.Reset();
		FRealtimeMeshStream& Replaced = Streams.AddStream(MoveTemp(Resized));
		VerticesLinkage.BindStream(Replaced, NewDefault);
		RebuildTexCoordChannels();
	}

	void FRealtimeMeshDynamicBuilder::DisableTexCoords()
	{
		if (!HasTexCoords()) return;
		VerticesLinkage.RemoveStream(TexCoordChannels[0]->GetStream());
		TexCoordChannels.Reset();
		Streams.Remove(FRealtimeMeshStreams::TexCoords);
	}

	void FRealtimeMeshDynamicBuilder::RebuildTexCoordChannels()
	{
		TexCoordChannels.Reset();
		FRealtimeMeshStream* Stream = Streams.Find(FRealtimeMeshStreams::TexCoords);
		if (!Stream) return;

		const int32 NumChannels = Stream->GetLayout().GetNumElements();
		TexCoordChannels.Reserve(NumChannels);
		for (int32 Channel = 0; Channel < NumChannels; ++Channel)
		{
			TexCoordChannels.Add(MakeUnique<TRealtimeMeshStridedStreamBuilder<FVector2f, void>>(*Stream, Channel));
		}
	}

	const FRealtimeMeshStream* FRealtimeMeshDynamicBuilder::GetTexCoordsStream() const
	{
		return TexCoordChannels.Num() > 0 ? &TexCoordChannels[0]->GetStream() : nullptr;
	}

	void FRealtimeMeshDynamicBuilder::SetTriangleIndexType(const FRealtimeMeshElementType& IndexType)
	{
		check(IndexType.IsValid());
		check(TrianglesLinkage.GetNumRows() == 0); // Switching format with data present is unsafe; reset triangles first.
		const FRealtimeMeshBufferLayout Layout = RequestedLayout(FRealtimeMeshStreams::Triangles, IndexType, 3);
		FRealtimeMeshStream& Stream = Streams.FindOrAdd(FRealtimeMeshStreams::Triangles, Layout);
		BindTriangleBuilder(Stream);
	}

	void FRealtimeMeshDynamicBuilder::BindTriangleBuilder(FRealtimeMeshStream& Stream)
	{
		Triangles = MakeUnique<TRealtimeMeshStreamBuilder<TIndex3<uint32>, void>>(Stream);
		TriangleIndexLimit = IntegerLimit(Stream.GetLayout().GetElementType());
	}

	void FRealtimeMeshDynamicBuilder::BindPolyGroupBuilder(FRealtimeMeshStream& Stream)
	{
		TrianglePolyGroups = MakeUnique<TRealtimeMeshStreamBuilder<uint32, void>>(Stream);
		PolyGroupLimit = IntegerLimit(Stream.GetLayout().GetElementType());
	}

	void FRealtimeMeshDynamicBuilder::WidenTriangles()
	{
		FRealtimeMeshStream& Stream = Triangles->GetStream();
		const FRealtimeMeshElementType Wider = WidenedIntegerType(Stream.GetLayout().GetElementType());
		verify(Stream.ConvertTo(FRealtimeMeshBufferLayout(Wider, Stream.GetLayout().GetNumElements())));
		BindTriangleBuilder(Stream);
	}

	void FRealtimeMeshDynamicBuilder::WidenPolyGroups()
	{
		FRealtimeMeshStream& Stream = TrianglePolyGroups->GetStream();
		const FRealtimeMeshElementType Wider = WidenedIntegerType(Stream.GetLayout().GetElementType());
		verify(Stream.ConvertTo(FRealtimeMeshBufferLayout(Wider, Stream.GetLayout().GetNumElements())));
		BindPolyGroupBuilder(Stream);
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	void FRealtimeMeshDynamicBuilder::EnableDepthOnlyTriangles(const FRealtimeMeshElementType& IndexType)
	{
		check(IndexType.IsValid());
		if (DepthOnlyTriangles.IsValid()) return;
		const FRealtimeMeshBufferLayout Layout = RequestedLayout(FRealtimeMeshStreams::DepthOnlyTriangles, IndexType, 3);

		FRealtimeMeshStream& Stream = Streams.FindOrAdd(FRealtimeMeshStreams::DepthOnlyTriangles, Layout);
		DepthOnlyTriangles = MakeUnique<TRealtimeMeshStreamBuilder<TIndex3<uint32>, void>>(Stream);
		DepthOnlyTrianglesLinkage.BindStream(Stream, DefaultRowFor(Stream));

		// Mirror existing poly groups onto depth-only triangles, as the templated builder does.
		if (HasPolyGroups())
		{
			FRealtimeMeshStream& PolyStream = FindOrAddDepthOnlyPolyGroups(TrianglePolyGroups->GetBufferLayout());
			DepthOnlyTrianglePolyGroups = MakeUnique<TRealtimeMeshStreamBuilder<uint32, void>>(PolyStream);
			DepthOnlyTrianglesLinkage.BindStream(PolyStream, DefaultRowFor(PolyStream));
		}
	}

	void FRealtimeMeshDynamicBuilder::DisableDepthOnlyTriangles()
	{
		if (DepthOnlyTrianglePolyGroups.IsValid())
		{
			DepthOnlyTrianglesLinkage.RemoveStream(DepthOnlyTrianglePolyGroups->GetStream());
			DepthOnlyTrianglePolyGroups.Reset();
			Streams.Remove(FRealtimeMeshStreams::DepthOnlyPolyGroups);
		}
		if (!DepthOnlyTriangles.IsValid()) return;
		DepthOnlyTrianglesLinkage.RemoveStream(DepthOnlyTriangles->GetStream());
		DepthOnlyTriangles.Reset();
		Streams.Remove(FRealtimeMeshStreams::DepthOnlyTriangles);
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	void FRealtimeMeshDynamicBuilder::EnablePolyGroups(const FRealtimeMeshElementType& IndexType)
	{
		check(IndexType.IsValid());
		const FRealtimeMeshBufferLayout Layout = RequestedLayout(FRealtimeMeshStreams::PolyGroups, IndexType, 1);
		if (HasPolyGroups())
		{
			if (TrianglePolyGroups->GetStream().GetLayout() != Layout)
			{
				FRealtimeMeshStream& Stream = TrianglePolyGroups->GetStream();
				ConvertEnabledStream(Stream, Layout);
				BindPolyGroupBuilder(Stream);
			}
			return;
		}

		FRealtimeMeshStream& Stream = Streams.FindOrAdd(FRealtimeMeshStreams::PolyGroups, Layout);
		BindPolyGroupBuilder(Stream);
		TrianglesLinkage.BindStream(Stream, DefaultRowFor(Stream));

		// Poly groups also number depth-only triangles the stream set has.
		if (DepthOnlyTriangles.IsValid())
		{
			FRealtimeMeshStream& DepthPolyStream = FindOrAddDepthOnlyPolyGroups(Layout);
			DepthOnlyTrianglePolyGroups = MakeUnique<TRealtimeMeshStreamBuilder<uint32, void>>(DepthPolyStream);
			DepthOnlyTrianglesLinkage.BindStream(DepthPolyStream, DefaultRowFor(DepthPolyStream));
		}
	}

	void FRealtimeMeshDynamicBuilder::DisablePolyGroups()
	{
		if (TrianglePolyGroups.IsValid())
		{
			TrianglesLinkage.RemoveStream(TrianglePolyGroups->GetStream());
			TrianglePolyGroups.Reset();
			Streams.Remove(FRealtimeMeshStreams::PolyGroups);
		}
		if (DepthOnlyTrianglePolyGroups.IsValid())
		{
			DepthOnlyTrianglesLinkage.RemoveStream(DepthOnlyTrianglePolyGroups->GetStream());
			DepthOnlyTrianglePolyGroups.Reset();
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			Streams.Remove(FRealtimeMeshStreams::DepthOnlyPolyGroups);
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}
	}

	void FRealtimeMeshDynamicBuilder::EmptyVertices()
	{
		VerticesLinkage.SetNumRows(0);
	}

	void FRealtimeMeshDynamicBuilder::EmptyTriangles()
	{
		TrianglesLinkage.SetNumRows(0);
	}

	void FRealtimeMeshDynamicBuilder::EmptyDepthOnlyTriangles()
	{
		DepthOnlyTrianglesLinkage.SetNumRows(0);
	}

	void FRealtimeMeshDynamicBuilder::Reset()
	{
		EmptyVertices();
		EmptyTriangles();
		DepthOnlyTrianglesLinkage.SetNumRows(0);
	}

	void FRealtimeMeshDynamicBuilder::SetPosition(int32 Row, const FVector3f& Value)
	{
		check(Vertices);
		Vertices->Edit(Row).Set(Value);
	}

	void FRealtimeMeshDynamicBuilder::SetTangents(int32 Row, const FVector3f& Normal, const FVector3f& Tangent)
	{
		check(Tangents);
		Tangents->Edit(Row).Set(TRealtimeMeshTangents<FVector4f>(Normal, Tangent));
	}

	void FRealtimeMeshDynamicBuilder::SetTangents(int32 Row, const FVector3f& Normal, const FVector3f& Binormal, const FVector3f& Tangent)
	{
		check(Tangents);
		Tangents->Edit(Row).Set(TRealtimeMeshTangents<FVector4f>(Normal, Binormal, Tangent));
	}

	void FRealtimeMeshDynamicBuilder::SetColor(int32 Row, const FColor& Value)
	{
		check(Colors);
		Colors->Edit(Row).Set(Value);
	}

	void FRealtimeMeshDynamicBuilder::SetColor(int32 Row, const FLinearColor& Value)
	{
		check(Colors);
		Colors->Edit(Row).Set(Value.ToFColor(true));
	}

	void FRealtimeMeshDynamicBuilder::SetTexCoord(int32 Row, int32 Channel, const FVector2f& Value)
	{
		check(TexCoordChannels.IsValidIndex(Channel));
		TexCoordChannels[Channel]->Edit(Row).Set(Value);
	}

	void FRealtimeMeshDynamicBuilder::SetTriangle(int32 Row, uint32 A, uint32 B, uint32 C)
	{
		check(Triangles);
		if (FMath::Max3(A, B, C) > TriangleIndexLimit && TriangleIndexLimit < MAX_int32)
		{
			WidenTriangles();
		}
		Triangles->Edit(Row).Set(TIndex3<uint32>(A, B, C));
	}

	void FRealtimeMeshDynamicBuilder::SetTriangle(int32 Row, uint32 A, uint32 B, uint32 C, uint32 PolyGroup)
	{
		SetTriangle(Row, A, B, C);
		if (HasPolyGroups())
		{
			SetPolyGroup(Row, PolyGroup);
		}
		else if (PolyGroup != 0 && !bLoggedDroppedPolyGroup)
		{
			UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("FRealtimeMeshDynamicBuilder: a triangle was given poly group %u, but poly groups aren't enabled (EnablePolyGroups), so it was dropped. Later ones on this builder aren't logged."),
				PolyGroup);
			bLoggedDroppedPolyGroup = true;
		}
	}

	void FRealtimeMeshDynamicBuilder::SetDepthOnlyTriangle(int32 Row, uint32 A, uint32 B, uint32 C)
	{
		check(DepthOnlyTriangles);
		DepthOnlyTriangles->Edit(Row).Set(TIndex3<uint32>(A, B, C));
	}

	void FRealtimeMeshDynamicBuilder::SetPolyGroup(int32 Row, uint32 PolyGroupIndex)
	{
		check(TrianglePolyGroups);
		if (PolyGroupIndex > PolyGroupLimit && PolyGroupLimit < MAX_int32)
		{
			WidenPolyGroups();
		}
		TrianglePolyGroups->Edit(Row).Set(PolyGroupIndex);
	}

	void FRealtimeMeshDynamicBuilder::SetDepthOnlyPolyGroup(int32 Row, uint32 PolyGroupIndex)
	{
		check(DepthOnlyTrianglePolyGroups);
		DepthOnlyTrianglePolyGroups->Edit(Row).Set(PolyGroupIndex);
	}

	int32 FRealtimeMeshDynamicBuilder::AddVertex(const FVector3f& Position)
	{
		const int32 Row = VerticesLinkage.AddRowsDefaulted(1);
		SetPosition(Row, Position);
		return Row;
	}

	int32 FRealtimeMeshDynamicBuilder::AddTriangle(uint32 A, uint32 B, uint32 C)
	{
		const int32 Row = TrianglesLinkage.AddRowsDefaulted(1);
		SetTriangle(Row, A, B, C);
		return Row;
	}

	int32 FRealtimeMeshDynamicBuilder::AddTriangle(uint32 A, uint32 B, uint32 C, uint32 PolyGroup)
	{
		const int32 Row = TrianglesLinkage.AddRowsDefaulted(1);
		SetTriangle(Row, A, B, C, PolyGroup);
		return Row;
	}

	int32 FRealtimeMeshDynamicBuilder::AddDepthOnlyTriangle(uint32 A, uint32 B, uint32 C)
	{
		check(DepthOnlyTriangles);
		const int32 Row = DepthOnlyTrianglesLinkage.AddRowsDefaulted(1);
		DepthOnlyTriangles->Edit(Row).Set(TIndex3<uint32>(A, B, C));
		return Row;
	}

	FVector3f FRealtimeMeshDynamicBuilder::GetPosition(int32 Row) const
	{
		check(Vertices);
		return Vertices->Get(Row).Get();
	}

	FVector3f FRealtimeMeshDynamicBuilder::GetNormal(int32 Row) const
	{
		check(Tangents);
		return Tangents->Get(Row).Get().GetNormal();
	}

	FVector3f FRealtimeMeshDynamicBuilder::GetTangent(int32 Row) const
	{
		check(Tangents);
		return Tangents->Get(Row).Get().GetTangent();
	}

	FColor FRealtimeMeshDynamicBuilder::GetColor(int32 Row) const
	{
		check(Colors);
		return Colors->Get(Row).Get();
	}

	FVector2f FRealtimeMeshDynamicBuilder::GetTexCoord(int32 Row, int32 Channel) const
	{
		check(TexCoordChannels.IsValidIndex(Channel));
		return TexCoordChannels[Channel]->Get(Row).Get();
	}

	TIndex3<uint32> FRealtimeMeshDynamicBuilder::GetTriangle(int32 Row) const
	{
		check(Triangles);
		return Triangles->Get(Row).Get();
	}

	TIndex3<uint32> FRealtimeMeshDynamicBuilder::GetDepthOnlyTriangle(int32 Row) const
	{
		check(DepthOnlyTriangles);
		return DepthOnlyTriangles->Get(Row).Get();
	}

	uint32 FRealtimeMeshDynamicBuilder::GetPolyGroup(int32 Row) const
	{
		check(TrianglePolyGroups);
		return TrianglePolyGroups->Get(Row).Get();
	}

	uint32 FRealtimeMeshDynamicBuilder::GetDepthOnlyPolyGroup(int32 Row) const
	{
		check(DepthOnlyTrianglePolyGroups);
		return DepthOnlyTrianglePolyGroups->Get(Row).Get();
	}
}
