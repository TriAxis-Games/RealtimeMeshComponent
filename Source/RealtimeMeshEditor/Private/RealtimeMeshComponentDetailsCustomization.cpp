// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RealtimeMeshComponentDetailsCustomization.h"
#include "RealtimeMeshComponent.h"
#include "RealtimeMesh.h"
#include "RealtimeMeshSimple.h"
#include "RealtimeMeshManaged.h"
#include "Data/RealtimeMeshLOD.h"
#include "Data/RealtimeMeshBufferSet.h"
#include "Data/RealtimeMeshSection.h"
#include "RealtimeMeshStaticMeshConverter.h"
#include "Editor.h"
#include "Widgets/SWindow.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailGroup.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Styling/SlateColor.h"
#include "Styling/AppStyle.h"
#include "Core/RealtimeMeshDataTypes.h"
#include "Core/RealtimeMeshDataStream.h"
#include "PhysicsEngine/BodySetup.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/StaticMesh.h"
#include "AssetToolsModule.h"
#include "IAssetTools.h"
#include "ObjectTools.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Dialogs/Dialogs.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "EditorDirectories.h"

#define LOCTEXT_NAMESPACE "RealtimeMeshComponentDetailsCustomization"

TSharedRef<IDetailCustomization> FRealtimeMeshComponentDetailsCustomization::MakeInstance()
{
	return MakeShareable(new FRealtimeMeshComponentDetailsCustomization);
}

void FRealtimeMeshComponentDetailsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
	DetailBuilder.GetObjectsBeingCustomized(ObjectsBeingCustomized);

	if (ObjectsBeingCustomized.Num() > 0)
	{
		ComponentPtr = Cast<URealtimeMeshComponent>(ObjectsBeingCustomized[0].Get());
	}

	// Each section is an IDetailGroup of name/value rows, so it looks like the engine's own panels.
	IDetailCategoryBuilder& MeshStateCategory = DetailBuilder.EditCategory("Mesh Stats", LOCTEXT("MeshStatsCategory", "Mesh Stats"));

	const auto AddRow = [this](IDetailGroup& Group, FName RowId, const FText& Label,
		FText (FRealtimeMeshComponentDetailsCustomization::*Getter)() const,
		TAttribute<EVisibility> Visibility = EVisibility::Visible)
	{
		FDetailWidgetRow& Row = Group.AddWidgetRow();
		Row.FilterString(Label);
		Row.Visibility(Visibility);
		Row.NameContent()
		[
			SNew(STextBlock)
			.Text(Label)
			.Font(IDetailLayoutBuilder::GetDetailFont())
		];
		Row.ValueContent()
		.MinDesiredWidth(180.0f)
		[
			SNew(STextBlock)
			.Text(TAttribute<FText>::CreateRaw(this, Getter))
			.Font(IDetailLayoutBuilder::GetDetailFont())
		];
	};

	IDetailGroup& ComponentGroup = MeshStateCategory.AddGroup(TEXT("Component"), LOCTEXT("ComponentGroup", "Component"), false, true);
	AddRow(ComponentGroup, TEXT("MeshType"),     LOCTEXT("MeshTypeLabel",      "Mesh Type"),     &FRealtimeMeshComponentDetailsCustomization::GetMeshTypeText);
	AddRow(ComponentGroup, TEXT("Bounds"),       LOCTEXT("BoundsLabel",        "Bounds"),        &FRealtimeMeshComponentDetailsCustomization::GetBoundsText);
	AddRow(ComponentGroup, TEXT("Visible"),      LOCTEXT("VisibleLabel",       "Visible"),       &FRealtimeMeshComponentDetailsCustomization::GetVisibilityText);
	AddRow(ComponentGroup, TEXT("CastShadow"),   LOCTEXT("CastShadowLabel",    "Cast Shadow"),   &FRealtimeMeshComponentDetailsCustomization::GetCastShadowText);
	AddRow(ComponentGroup, TEXT("Materials"),    LOCTEXT("MaterialSlotsLabel", "Materials"),     &FRealtimeMeshComponentDetailsCustomization::GetMaterialSlotsText);

	// Geometry and Nanite groups hide when they don't apply; toggling Nanite shows up on next reselect.
	IDetailGroup& GeometryGroup = MeshStateCategory.AddGroup(TEXT("Geometry"), LOCTEXT("GeometryGroup", "Geometry"), false, true);
	GeometryGroup.HeaderRow().Visibility(TAttribute<EVisibility>::CreateRaw(this, &FRealtimeMeshComponentDetailsCustomization::GetStandardSectionVisibility));
	const TAttribute<EVisibility> StandardVis = TAttribute<EVisibility>::CreateRaw(this, &FRealtimeMeshComponentDetailsCustomization::GetStandardSectionVisibility);
	AddRow(GeometryGroup, TEXT("LODs"),          LOCTEXT("LODsLabel",         "LODs"),              &FRealtimeMeshComponentDetailsCustomization::GetLODCountText,      StandardVis);
	AddRow(GeometryGroup, TEXT("Vertices"),      LOCTEXT("VerticesLabel",     "Vertices (LOD 0)"),  &FRealtimeMeshComponentDetailsCustomization::GetVertexCountText,   StandardVis);
	AddRow(GeometryGroup, TEXT("Triangles"),     LOCTEXT("TrianglesLabel",    "Triangles (LOD 0)"), &FRealtimeMeshComponentDetailsCustomization::GetTriangleCountText, StandardVis);

	IDetailGroup& NaniteGroup = MeshStateCategory.AddGroup(TEXT("Nanite"), LOCTEXT("NaniteGroup", "Nanite"), false, true);
	NaniteGroup.HeaderRow().Visibility(TAttribute<EVisibility>::CreateRaw(this, &FRealtimeMeshComponentDetailsCustomization::GetNaniteSectionVisibility));
	const TAttribute<EVisibility> NaniteVis = TAttribute<EVisibility>::CreateRaw(this, &FRealtimeMeshComponentDetailsCustomization::GetNaniteSectionVisibility);
	AddRow(NaniteGroup, TEXT("NaniteTris"),     LOCTEXT("NaniteTrisLabel",     "Triangles"),         &FRealtimeMeshComponentDetailsCustomization::GetNaniteInputTrianglesText, NaniteVis);
	AddRow(NaniteGroup, TEXT("NaniteVerts"),    LOCTEXT("NaniteVertsLabel",    "Vertices"),          &FRealtimeMeshComponentDetailsCustomization::GetNaniteInputVerticesText,  NaniteVis);
	AddRow(NaniteGroup, TEXT("NaniteClusters"), LOCTEXT("NaniteClustersLabel", "Clusters"),          &FRealtimeMeshComponentDetailsCustomization::GetNaniteClustersText,       NaniteVis);
	AddRow(NaniteGroup, TEXT("NaniteHierNodes"),LOCTEXT("NaniteHierNodesLabel","Hierarchy Nodes"),   &FRealtimeMeshComponentDetailsCustomization::GetNaniteHierarchyNodesText, NaniteVis);
	AddRow(NaniteGroup, TEXT("NaniteHierDepth"),LOCTEXT("NaniteHierDepthLabel","Max Depth"),         &FRealtimeMeshComponentDetailsCustomization::GetNaniteHierarchyDepthText, NaniteVis);
	AddRow(NaniteGroup, TEXT("NanitePages"),    LOCTEXT("NanitePagesLabel",    "Pages"),             &FRealtimeMeshComponentDetailsCustomization::GetNanitePagesText,          NaniteVis);
	AddRow(NaniteGroup, TEXT("NaniteRoot"),     LOCTEXT("NaniteRootLabel",     "Root Data"),         &FRealtimeMeshComponentDetailsCustomization::GetNaniteRootDataText,       NaniteVis);
	AddRow(NaniteGroup, TEXT("NaniteStream"),   LOCTEXT("NaniteStreamLabel",   "Streaming Data"),    &FRealtimeMeshComponentDetailsCustomization::GetNaniteStreamingDataText,  NaniteVis);

	IDetailCategoryBuilder& RealtimeMeshCategory = DetailBuilder.EditCategory("RealtimeMesh", LOCTEXT("RealtimeMeshCategory", "Realtime Mesh"));

	RealtimeMeshCategory.AddCustomRow(LOCTEXT("CreateStaticMeshRow", "Create Static Mesh"))
		.WholeRowContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0, 4, 8, 4)
			[
				SNew(SButton)
				.Text(LOCTEXT("CreateStaticMesh", "Create Static Mesh"))
				.ToolTipText(LOCTEXT("CreateStaticMeshTooltip", "Create a new Static Mesh asset from this Realtime Mesh Component"))
				.OnClicked(this, &FRealtimeMeshComponentDetailsCustomization::OnCreateStaticMesh)
				.IsEnabled(this, &FRealtimeMeshComponentDetailsCustomization::IsCreateStaticMeshEnabled)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.ButtonStyle(FAppStyle::Get(), "FlatButton.Success")
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("CreateStaticMeshDescription", "Export mesh geometry to a Static Mesh asset"))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Justification(ETextJustify::Left)
			]
		];
}

FText FRealtimeMeshComponentDetailsCustomization::GetBoundsText() const
{
	if (!ComponentPtr.IsValid())
	{
		return LOCTEXT("NoComponent", "N/A");
	}

	URealtimeMeshComponent* Component = ComponentPtr.Get();
	FBoxSphereBounds LocalBounds = Component->GetLocalBounds();
	
	FString BoundsText = FString::Printf(TEXT("%.1f x %.1f x %.1f"), 
		LocalBounds.BoxExtent.X * 2.0f, LocalBounds.BoxExtent.Y * 2.0f, LocalBounds.BoxExtent.Z * 2.0f);
	
	return FText::FromString(BoundsText);
}

FText FRealtimeMeshComponentDetailsCustomization::GetVisibilityText() const
{
	if (!ComponentPtr.IsValid())
	{
		return LOCTEXT("NoComponent", "N/A");
	}

	URealtimeMeshComponent* Component = ComponentPtr.Get();
	return Component->IsVisible() ? LOCTEXT("Yes", "Yes") : LOCTEXT("No", "No");
}

FText FRealtimeMeshComponentDetailsCustomization::GetCastShadowText() const
{
	if (!ComponentPtr.IsValid())
	{
		return LOCTEXT("NoComponent", "N/A");
	}

	URealtimeMeshComponent* Component = ComponentPtr.Get();
	return Component->CastShadow ? LOCTEXT("Yes", "Yes") : LOCTEXT("No", "No");
}

bool FRealtimeMeshComponentDetailsCustomization::IsNaniteActive() const
{
	if (!ComponentPtr.IsValid())
	{
		return false;
	}
	URealtimeMeshManaged* ManagedMesh = Cast<URealtimeMeshManaged>(ComponentPtr->GetRealtimeMesh());
	if (!ManagedMesh)
	{
		return false;
	}
	RealtimeMesh::FRealtimeMeshAccessContext LockContext(ManagedMesh->GetMesh()->GetContext());
	return ManagedMesh->GetManagedMeshData()->HasNaniteResources(LockContext);
}

EVisibility FRealtimeMeshComponentDetailsCustomization::GetNaniteSectionVisibility() const
{
	return IsNaniteActive() ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility FRealtimeMeshComponentDetailsCustomization::GetStandardSectionVisibility() const
{
	return IsNaniteActive() ? EVisibility::Collapsed : EVisibility::Visible;
}

FText FRealtimeMeshComponentDetailsCustomization::GetMeshTypeText() const
{
	if (!ComponentPtr.IsValid())
	{
		return LOCTEXT("NoComponent", "N/A");
	}
	URealtimeMeshComponent* Component = ComponentPtr.Get();
	URealtimeMesh* Mesh = Component->GetRealtimeMesh();
	if (!IsValid(Mesh))
	{
		return LOCTEXT("NoMesh", "No Mesh");
	}
	const FText ClassName = FText::FromString(Mesh->GetClass()->GetName());
	if (Cast<URealtimeMeshManaged>(Mesh))
	{
		return IsNaniteActive()
			? FText::Format(LOCTEXT("MeshTypeNanite",   "Nanite ({0})"), ClassName)
			: FText::Format(LOCTEXT("MeshTypeStandard", "Standard ({0})"), ClassName);
	}
	return FText::Format(LOCTEXT("MeshTypeOther", "Custom ({0})"), ClassName);
}

namespace
{
	FString FormatBytes(int64 Bytes)
	{
		if (Bytes <= 0)
		{
			return TEXT("0 B");
		}
		const double KB = 1024.0;
		const double MB = 1024.0 * 1024.0;
		if (Bytes >= static_cast<int64>(MB))
		{
			return FString::Printf(TEXT("%.2f MB"), static_cast<double>(Bytes) / MB);
		}
		if (Bytes >= static_cast<int64>(KB))
		{
			return FString::Printf(TEXT("%.1f KB"), static_cast<double>(Bytes) / KB);
		}
		return FString::Printf(TEXT("%lld B"), Bytes);
	}
}

// Returns nullptr unless the component is backed by a managed mesh with Nanite resources.
static const RealtimeMesh::FRealtimeMeshNaniteEngineResources* ResolveNaniteResources(URealtimeMeshComponent* Component)
{
	if (!Component) { return nullptr; }
	URealtimeMeshManaged* ManagedMesh = Cast<URealtimeMeshManaged>(Component->GetRealtimeMesh());
	if (!ManagedMesh) { return nullptr; }
	RealtimeMesh::FRealtimeMeshAccessContext LockContext(ManagedMesh->GetMesh()->GetContext());
	const RealtimeMesh::FRealtimeMeshNaniteResources* NaniteResources = ManagedMesh->GetManagedMeshData()->GetNaniteResources(LockContext);
	if (!NaniteResources)
	{
		return nullptr;
	}
	return NaniteResources->GetNaniteProvider();
}

// Array accessors across build tiers: provider getters on the fork, plain FResources fields on stock.
// Scalars (NumRootPages, NumInputTriangles, ...) are fields on both.
namespace
{
	using FNaniteResObj = RealtimeMesh::FRealtimeMeshNaniteEngineResources;
#if RMC_NANITE_ENGINE_PROVIDER
	static TConstArrayView<uint8>							NaniteRootDataView(const FNaniteResObj* R)			{ return R->GetRootData(); }
	static TConstArrayView<::Nanite::FPackedHierarchyNode>	NaniteHierarchyNodesView(const FNaniteResObj* R)	{ return R->GetHierarchyNodes(); }
	static TConstArrayView<::Nanite::FPageStreamingState>	NanitePageStatesView(const FNaniteResObj* R)		{ return R->GetPageStreamingStates(); }
#else
	static TConstArrayView<uint8>							NaniteRootDataView(const FNaniteResObj* R)			{ return R->RootData; }
	static TConstArrayView<::Nanite::FPackedHierarchyNode>	NaniteHierarchyNodesView(const FNaniteResObj* R)	{ return R->HierarchyNodes; }
	static TConstArrayView<::Nanite::FPageStreamingState>	NanitePageStatesView(const FNaniteResObj* R)		{ return R->PageStreamingStates; }
#endif
}

FText FRealtimeMeshComponentDetailsCustomization::GetLODCountText() const
{
	if (!ComponentPtr.IsValid())
	{
		return LOCTEXT("NoComponent", "N/A");
	}
	URealtimeMeshManaged* ManagedMesh = Cast<URealtimeMeshManaged>(ComponentPtr->GetRealtimeMesh());
	if (!ManagedMesh)
	{
		return LOCTEXT("NoMesh", "N/A");
	}
	return FText::AsNumber(ManagedMesh->GetLODs().Num());
}

FText FRealtimeMeshComponentDetailsCustomization::GetNaniteInputTrianglesText() const
{
	if (const RealtimeMesh::FRealtimeMeshNaniteEngineResources* R = ResolveNaniteResources(ComponentPtr.Get()))
	{
		return FText::AsNumber(R->NumInputTriangles);
	}
	return LOCTEXT("NoNanite", "—");
}

FText FRealtimeMeshComponentDetailsCustomization::GetNaniteInputVerticesText() const
{
	if (const RealtimeMesh::FRealtimeMeshNaniteEngineResources* R = ResolveNaniteResources(ComponentPtr.Get()))
	{
		return FText::AsNumber(R->NumInputVertices);
	}
	return LOCTEXT("NoNanite", "—");
}

FText FRealtimeMeshComponentDetailsCustomization::GetNaniteClustersText() const
{
	if (const RealtimeMesh::FRealtimeMeshNaniteEngineResources* R = ResolveNaniteResources(ComponentPtr.Get()))
	{
		return FText::AsNumber(R->NumClusters);
	}
	return LOCTEXT("NoNanite", "—");
}

FText FRealtimeMeshComponentDetailsCustomization::GetNaniteHierarchyNodesText() const
{
	if (const RealtimeMesh::FRealtimeMeshNaniteEngineResources* R = ResolveNaniteResources(ComponentPtr.Get()))
	{
		return FText::AsNumber(NaniteHierarchyNodesView(R).Num());
	}
	return LOCTEXT("NoNanite", "—");
}

FText FRealtimeMeshComponentDetailsCustomization::GetNaniteHierarchyDepthText() const
{
	const RealtimeMesh::FRealtimeMeshNaniteEngineResources* R = ResolveNaniteResources(ComponentPtr.Get());
	if (!R)
	{
		return LOCTEXT("NoNanite", "—");
	}
	// The mesh's depth is the max of each page's MaxHierarchyDepth.
	uint8 MaxDepth = 0;
	for (const ::Nanite::FPageStreamingState& Pss : NanitePageStatesView(R))
	{
		MaxDepth = FMath::Max(MaxDepth, Pss.MaxHierarchyDepth);
	}
	return FText::AsNumber(static_cast<uint32>(MaxDepth));
}

FText FRealtimeMeshComponentDetailsCustomization::GetNanitePagesText() const
{
	const RealtimeMesh::FRealtimeMeshNaniteEngineResources* R = ResolveNaniteResources(ComponentPtr.Get());
	if (!R)
	{
		return LOCTEXT("NoNanite", "—");
	}
	const uint32 NumPages = static_cast<uint32>(NanitePageStatesView(R).Num());
	const uint32 NumRoot = R->NumRootPages;
	const uint32 NumStream = NumPages > NumRoot ? NumPages - NumRoot : 0u;
	return FText::FromString(FString::Printf(TEXT("%u total  (%u root + %u streaming)"),
		NumPages, NumRoot, NumStream));
}

FText FRealtimeMeshComponentDetailsCustomization::GetNaniteRootDataText() const
{
	if (const RealtimeMesh::FRealtimeMeshNaniteEngineResources* R = ResolveNaniteResources(ComponentPtr.Get()))
	{
		return FText::FromString(FormatBytes(NaniteRootDataView(R).Num()));
	}
	return LOCTEXT("NoNanite", "—");
}

FText FRealtimeMeshComponentDetailsCustomization::GetNaniteStreamingDataText() const
{
	if (const RealtimeMesh::FRealtimeMeshNaniteEngineResources* R = ResolveNaniteResources(ComponentPtr.Get()))
	{
		// Streaming pages are those at index >= NumRootPages; BulkSize doesn't need cooked bulk data.
		const TConstArrayView<::Nanite::FPageStreamingState> Pages = NanitePageStatesView(R);
		int64 StreamingBytes = 0;
		for (int32 i = static_cast<int32>(R->NumRootPages); i < Pages.Num(); ++i)
		{
			StreamingBytes += Pages[i].BulkSize;
		}
		return FText::FromString(FormatBytes(StreamingBytes));
	}
	return LOCTEXT("NoNanite", "—");
}

FText FRealtimeMeshComponentDetailsCustomization::GetMaterialSlotsText() const
{
	if (!ComponentPtr.IsValid())
	{
		return LOCTEXT("NoComponent", "N/A");
	}

	URealtimeMeshComponent* Component = ComponentPtr.Get();
	int32 MaterialCount = Component->GetNumMaterials();
	return FText::AsNumber(MaterialCount);
}

FText FRealtimeMeshComponentDetailsCustomization::SumLOD0StreamElements(const FRealtimeMeshStreamKey& StreamKey, int32 Divisor) const
{
	if (!ComponentPtr.IsValid())
	{
		return LOCTEXT("NoComponent", "N/A");
	}

	URealtimeMeshComponent* Component = ComponentPtr.Get();
	URealtimeMesh* Mesh = Component->GetRealtimeMesh();

	if (!IsValid(Mesh))
	{
		return LOCTEXT("NoMesh", "N/A");
	}

	// What the sections draw, so the same data counts the same in every managed mesh type.
	if (URealtimeMeshManaged* ManagedMesh = Cast<URealtimeMeshManaged>(Mesh))
	{
		const bool bCountIndices = StreamKey == RealtimeMesh::FRealtimeMeshStreams::Triangles;
		const TSharedRef<RealtimeMesh::FRealtimeMeshManaged> MeshData = ManagedMesh->GetManagedMeshData();
		RealtimeMesh::FRealtimeMeshAccessContext LockContext(MeshData->GetContext());

		int32 TotalElements = 0;
		if (const RealtimeMesh::FRealtimeMeshLODPtr LOD = MeshData->GetNumLODs(LockContext) > 0 ? MeshData->GetLOD(LockContext, FRealtimeMeshLODKey(0)) : nullptr)
		{
			for (const FRealtimeMeshBufferSetKey& BufferSetKey : LOD->GetBufferSetKeys(LockContext))
			{
				const RealtimeMesh::FRealtimeMeshBufferSetPtr BufferSet = MeshData->GetBufferSet(LockContext, BufferSetKey);
				if (!BufferSet.IsValid())
				{
					continue;
				}

				// The union of the sections' ranges: they can overlap (several sections on one range) or leave gaps.
				TArray<FIntPoint, TInlineAllocator<16>> Spans;
				for (const FRealtimeMeshSectionKey& SectionKey : BufferSet->GetSectionKeys(LockContext))
				{
					if (const RealtimeMesh::FRealtimeMeshSectionPtr Section = BufferSet->GetSection(LockContext, SectionKey))
					{
						const FRealtimeMeshStreamRange Range = Section->GetStreamRange(LockContext);
						if (bCountIndices ? Range.NumPrimitives(1) > 0 : Range.NumVertices() > 0)
						{
							Spans.Add(bCountIndices ? FIntPoint(Range.GetMinIndex(), Range.GetMaxIndex()) : FIntPoint(Range.GetMinVertex(), Range.GetMaxVertex()));
						}
					}
				}
				Spans.Sort([](const FIntPoint& A, const FIntPoint& B) { return A.X < B.X; });
				int32 NumCovered = 0;
				int32 CoveredUpTo = TNumericLimits<int32>::Lowest();
				for (const FIntPoint& Span : Spans)
				{
					const int32 First = FMath::Max(Span.X, CoveredUpTo + 1);
					if (Span.Y >= First)
					{
						NumCovered += Span.Y - First + 1;
						CoveredUpTo = Span.Y;
					}
				}
				TotalElements += NumCovered / Divisor;
			}
		}
		return FText::AsNumber(TotalElements);
	}

	return LOCTEXT("UnsupportedMeshType", "N/A");
}

FText FRealtimeMeshComponentDetailsCustomization::GetVertexCountText() const
{
	return SumLOD0StreamElements(RealtimeMesh::FRealtimeMeshStreams::Position, 1);
}

FText FRealtimeMeshComponentDetailsCustomization::GetTriangleCountText() const
{
	return SumLOD0StreamElements(RealtimeMesh::FRealtimeMeshStreams::Triangles, 3); // 3 indices per triangle
}

FReply FRealtimeMeshComponentDetailsCustomization::OnCreateStaticMesh()
{
	if (!ComponentPtr.IsValid())
	{
		return FReply::Handled();
	}

	URealtimeMeshComponent* Component = ComponentPtr.Get();
	URealtimeMesh* RealtimeMesh = Component->GetRealtimeMesh();
	
	if (!IsValid(RealtimeMesh))
	{
		return FReply::Handled();
	}

	URealtimeMeshSimple* RealtimeMeshSimple = Cast<URealtimeMeshSimple>(RealtimeMesh);
	if (!RealtimeMeshSimple)
	{
		FNotificationInfo NotificationInfo(LOCTEXT("StaticMeshCreationUnsupported", "Static Mesh creation is currently only supported for RealtimeMeshSimple"));
		NotificationInfo.ExpireDuration = 5.0f;
		NotificationInfo.bUseLargeFont = false;
		FSlateNotificationManager::Get().AddNotification(NotificationInfo);
		return FReply::Handled();
	}

	FString PackagePath;
	FString AssetName;
	if (!ShowCreateStaticMeshDialog(PackagePath, AssetName))
	{
		return FReply::Handled(); // User cancelled
	}

	FAssetToolsModule& AssetToolsModule = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools");
	IAssetTools& AssetTools = AssetToolsModule.Get();

	FString FinalPackageName = PackagePath + TEXT("/") + AssetName;
	FString FinalMeshName = AssetName;

	UStaticMesh* StaticMesh = Cast<UStaticMesh>(AssetTools.CreateAsset(FinalMeshName, FPaths::GetPath(FinalPackageName), UStaticMesh::StaticClass(), nullptr));
	
	if (!StaticMesh)
	{
		FNotificationInfo NotificationInfo(LOCTEXT("FailedToCreateAsset", "Failed to create Static Mesh asset"));
		NotificationInfo.ExpireDuration = 5.0f;
		NotificationInfo.bUseLargeFont = false;
		FSlateNotificationManager::Get().AddNotification(NotificationInfo);
		return FReply::Handled();
	}

	FRealtimeMeshStaticMeshConversionOptions ConversionOptions;
	ConversionOptions.bWantTangents = true;
	ConversionOptions.bWantUVs = true;
	ConversionOptions.bWantVertexColors = true;
	ConversionOptions.bWantsDistanceField = true;
	ConversionOptions.bWantsMaterials = true;
	ConversionOptions.MinLODIndex = 0;
	ConversionOptions.MaxLODIndex = 0;

	ERealtimeMeshOutcomePins Outcome;
	URealtimeMeshStaticMeshConverter::CopyRealtimeMeshToStaticMesh(
		RealtimeMeshSimple,
		StaticMesh,
		ConversionOptions,
		Outcome
	);

	if (Outcome == ERealtimeMeshOutcomePins::Success)
	{
		StaticMesh->MarkPackageDirty();

		FNotificationInfo NotificationInfo(FText::Format(
			LOCTEXT("StaticMeshCreated", "Static Mesh '{0}' created successfully!"),
			FText::FromString(FinalMeshName)
		));
		NotificationInfo.ExpireDuration = 5.0f;
		NotificationInfo.bUseLargeFont = false;
		FSlateNotificationManager::Get().AddNotification(NotificationInfo);

		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
		TArray<FAssetData> AssetsToSync;
		AssetsToSync.Add(FAssetData(StaticMesh));
		ContentBrowserModule.Get().SyncBrowserToAssets(AssetsToSync);
	}
	else
	{
		// Don't leave an empty asset behind.
		ObjectTools::ForceDeleteObjects({ StaticMesh }, /*ShowConfirmation*/ false);

		FNotificationInfo NotificationInfo(LOCTEXT("ConversionFailed", "Failed to convert RealtimeMesh to Static Mesh"));
		NotificationInfo.ExpireDuration = 5.0f;
		NotificationInfo.bUseLargeFont = false;
		FSlateNotificationManager::Get().AddNotification(NotificationInfo);
	}

	return FReply::Handled();
}

bool FRealtimeMeshComponentDetailsCustomization::IsCreateStaticMeshEnabled() const
{
	if (!ComponentPtr.IsValid())
	{
		return false;
	}

	URealtimeMeshComponent* Component = ComponentPtr.Get();
	URealtimeMesh* RealtimeMesh = Component->GetRealtimeMesh();

	// The conversion reads a Simple mesh's buffer sets.
	return IsValid(RealtimeMesh) && RealtimeMesh->IsA<URealtimeMeshSimple>();
}

bool FRealtimeMeshComponentDetailsCustomization::ShowCreateStaticMeshDialog(FString& OutPackagePath, FString& OutAssetName) const
{
	FString DefaultPath = TEXT("/Game/GeneratedMeshes");
	FString DefaultName = TEXT("RealtimeMeshComponent_StaticMesh");
	
	if (ComponentPtr.IsValid())
	{
		URealtimeMeshComponent* Component = ComponentPtr.Get();
		DefaultName = FString::Printf(TEXT("%s_StaticMesh"), *Component->GetName());
	}

	TSharedPtr<SEditableTextBox> PackagePathTextBox;
	TSharedPtr<SEditableTextBox> AssetNameTextBox;

	TSharedRef<SVerticalBox> DialogContent = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 0, 0, 8)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("CreateStaticMeshDialogTitle", "Create Static Mesh Asset"))
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 4)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0, 0, 8, 0)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("PackagePath", "Package Path:"))
				.MinDesiredWidth(80)
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SAssignNew(PackagePathTextBox, SEditableTextBox)
				.Text(FText::FromString(DefaultPath))
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 4)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0, 0, 8, 0)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("AssetName", "Asset Name:"))
				.MinDesiredWidth(80)
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SAssignNew(AssetNameTextBox, SEditableTextBox)
				.Text(FText::FromString(DefaultName))
			]
		];

	TSharedRef<SWindow> DialogWindow = SNew(SWindow)
		.Title(LOCTEXT("CreateStaticMeshDialogWindowTitle", "Create Static Mesh"))
		.SizingRule(ESizingRule::UserSized)
		.ClientSize(FVector2D(400, 150))
		.SupportsMaximize(false)
		.SupportsMinimize(false);

	TSharedPtr<SButton> OkButton;
	TSharedPtr<SButton> CancelButton;

	TSharedRef<SWidget> ButtonRow = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			SNullWidget::NullWidget
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(4, 0)
		[
			// No OnClicked here either: installed below, with the confirmation flag.
			SAssignNew(OkButton, SButton)
			.Text(LOCTEXT("OK", "OK"))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			// No OnClicked here: the live handler is installed below via
			// CancelButton->SetOnClicked(), once DialogWindow exists to capture by reference.
			SAssignNew(CancelButton, SButton)
			.Text(LOCTEXT("Cancel", "Cancel"))
		];

	TSharedRef<SVerticalBox> FullContent = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		.Padding(16)
		[
			DialogContent
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(16, 8)
		[
			ButtonRow
		];

	DialogWindow->SetContent(FullContent);

	// Only OK confirms; Cancel and the window's close button don't.
	bool bUserConfirmed = false;

	OkButton->SetOnClicked(FOnClicked::CreateLambda([&DialogWindow, &bUserConfirmed]() -> FReply
	{
		bUserConfirmed = true;
		DialogWindow->RequestDestroyWindow();
		return FReply::Handled();
	}));

	CancelButton->SetOnClicked(FOnClicked::CreateLambda([&DialogWindow]() -> FReply
	{
		DialogWindow->RequestDestroyWindow();
		return FReply::Handled();
	}));

	GEditor->EditorAddModalWindow(DialogWindow);

	if (bUserConfirmed && PackagePathTextBox.IsValid() && AssetNameTextBox.IsValid())
	{
		OutPackagePath = PackagePathTextBox->GetText().ToString();
		OutAssetName = AssetNameTextBox->GetText().ToString();
		return true;
	}

	return false;
}

#undef LOCTEXT_NAMESPACE