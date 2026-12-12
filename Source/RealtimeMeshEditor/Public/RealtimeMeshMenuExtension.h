// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Styling/AppStyle.h"
#include "Templates/SharedPointer.h"
#include "Framework/Commands/Commands.h"

class FRealtimeMeshEditorStyle
{
public:

	static void Initialize();

	static void Shutdown();

	/** reloads textures used by slate renderer */
	static void ReloadTextures();

	/** @return The Slate style set for the RealtimeMesh editor */
	static const ISlateStyle& Get();

	static FName GetStyleSetName();

private:

	static TSharedRef< class FSlateStyleSet > Create();

private:

	static TSharedPtr< class FSlateStyleSet > StyleInstance;
};

class FRealtimeMeshEditorCommands : public TCommands<FRealtimeMeshEditorCommands>
{
public:

	FRealtimeMeshEditorCommands() : TCommands<FRealtimeMeshEditorCommands>(TEXT("RealtimeMeshEditor"), NSLOCTEXT("Contexts", "RealtimeMeshEditor", "RealtimeMeshEditor Plugin"), NAME_None, FRealtimeMeshEditorStyle::GetStyleSetName())
	{
	}

	// TCommands<> interface
	virtual void RegisterCommands() override;

public:
	TSharedPtr<FUICommandInfo> MarketplaceCoreAction;
	TSharedPtr<FUICommandInfo> MarketplaceProAction;
	TSharedPtr<FUICommandInfo> DiscordAction;
	TSharedPtr<FUICommandInfo> DocumentationAction;
	TSharedPtr<FUICommandInfo> IssuesAction;
};


class UE_DEPRECATED(5.8, "RealtimeMeshMenuExtension does nothing; the editor module registers the Realtime Mesh menus itself.") REALTIMEMESHEDITOR_API RealtimeMeshMenuExtension
{
public:
	RealtimeMeshMenuExtension();
	~RealtimeMeshMenuExtension();
};
