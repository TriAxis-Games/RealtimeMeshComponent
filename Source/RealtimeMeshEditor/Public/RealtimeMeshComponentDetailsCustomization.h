// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"

class URealtimeMeshComponent;

struct FRealtimeMeshStreamKey;

/** Details panel for URealtimeMeshComponent showing mesh stats (sections, vertex/triangle counts, Nanite). */
class FRealtimeMeshComponentDetailsCustomization : public IDetailCustomization
{
public:
	/** Makes a new instance of this detail layout class for a specific detail view requesting it */
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

private:
	/** True when the current component is backed by a managed mesh with Nanite resources. */
	bool IsNaniteActive() const;
	EVisibility GetNaniteSectionVisibility() const;
	EVisibility GetStandardSectionVisibility() const;

	/** Per-row text getters. */
	FText GetMeshTypeText() const;
	FText GetBoundsText() const;
	FText GetVisibilityText() const;
	FText GetCastShadowText() const;
	FText GetMaterialSlotsText() const;

	/** Standard-mesh section. */
	FText GetLODCountText() const;
	FText GetVertexCountText() const;
	FText GetTriangleCountText() const;

	// LOD 0 vertices (Position stream, Divisor 1) or triangles (Triangles stream, Divisor 3) summed over its buffer
	// sets, counting what the sections draw.
	FText SumLOD0StreamElements(const FRealtimeMeshStreamKey& StreamKey, int32 Divisor) const;

	/** Nanite section. */
	FText GetNaniteInputTrianglesText() const;
	FText GetNaniteInputVerticesText() const;
	FText GetNaniteClustersText() const;
	FText GetNaniteHierarchyNodesText() const;
	FText GetNaniteHierarchyDepthText() const;
	FText GetNanitePagesText() const;
	FText GetNaniteRootDataText() const;
	FText GetNaniteStreamingDataText() const;

	FReply OnCreateStaticMesh();
	bool IsCreateStaticMeshEnabled() const;
	bool ShowCreateStaticMeshDialog(FString& OutPackagePath, FString& OutAssetName) const;

	TWeakObjectPtr<URealtimeMeshComponent> ComponentPtr;
};