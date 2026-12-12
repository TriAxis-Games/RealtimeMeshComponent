// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RealtimeMeshEditor.h"

#include "AssetToolsModule.h"
#include "ComponentAssetBroker.h"
#include "EngineUtils.h"
#include "IAssetTools.h"
#include "Editor.h"
#include "ToolMenus.h"
#include "RealtimeMeshComponent.h"
#include "RealtimeMeshMenuExtension.h"
#include "RealtimeMeshComponentDetailsCustomization.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Interfaces/IPluginManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "PropertyEditorModule.h"
#include "SceneInterface.h"
#include "RealtimeMeshEditorSettings.h"

#define LOCTEXT_NAMESPACE "RealtimeMeshEditorModule"

// Defer window and lifetime show cap for the upgrade notification. Kept conservative: it's an
// upsell, not a warning.
static constexpr int32 GRealtimeMeshProNotificationDeferDays = 30;
static constexpr int32 GRealtimeMeshProNotificationMaxShows = 3;

namespace
{
	bool IsRealtimeMeshProInstalled()
	{
		// Check for the Pro-only Ext module first: both tiers are named RealtimeMeshComponent, so
		// FindPlugin can resolve to a stale Core copy left behind after upgrading.
		if (FModuleManager::Get().IsModuleLoaded(TEXT("RealtimeMeshExt")) ||
			FModuleManager::Get().ModuleExists(TEXT("RealtimeMeshExt")))
		{
			return true;
		}

		if (auto Plugin = IPluginManager::Get().FindPlugin(TEXT("RealtimeMeshComponent")))
		{
			return Plugin->GetDescriptor().FriendlyName.Contains(TEXT("Pro")) ||
				Plugin->GetDescriptor().Modules.ContainsByPredicate([](const FModuleDescriptor& Module)
				{
					return Module.Name == TEXT("RealtimeMeshExt");
				});
		}
		return false;
	}

	// Entries of both Realtime Mesh menus, the main menu one and the toolbar dropdown. Store links only
	// for users who don't already own Pro.
	TArray<TSharedPtr<FUICommandInfo>> GetRealtimeMeshMenuCommands()
	{
		const FRealtimeMeshEditorCommands& Commands = FRealtimeMeshEditorCommands::Get();
		TArray<TSharedPtr<FUICommandInfo>> Entries;
		if (!IsRealtimeMeshProInstalled())
		{
			Entries.Add(Commands.MarketplaceProAction);
			Entries.Add(Commands.MarketplaceCoreAction);
		}
		Entries.Add(Commands.DiscordAction);
		Entries.Add(Commands.DocumentationAction);
		Entries.Add(Commands.IssuesAction);
		return Entries;
	}
}

static bool GRealtimeMeshNotifyLumenUseInCore = true;
static FAutoConsoleVariableRef CVarRealtimeMeshEnableProUpgradeNotifications(
	TEXT("RealtimeMesh.EnableProUpgradeNotifications"),
	GRealtimeMeshNotifyLumenUseInCore,
	TEXT("Show the editor notification pointing Core users at RMC-Pro for runtime Lumen support. No effect when Pro is installed."),
	ECVF_Default);
// The name existing ini files and console settings use.
static FAutoConsoleVariableRef CVarRealtimeMeshNotifyLumenUseInCoreAlias(
	TEXT("RealtimeMesh.EnableNotificationsForLumenSupportInPro"),
	GRealtimeMeshNotifyLumenUseInCore,
	TEXT("Deprecated alias for RealtimeMesh.EnableProUpgradeNotifications."),
	ECVF_Default);
	
void FRealtimeMeshEditorModule::StartupModule()
{
	FRealtimeMeshEditorStyle::Initialize();
	FRealtimeMeshEditorStyle::ReloadTextures();
	FRealtimeMeshEditorCommands::Register();

	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.RegisterCustomClassLayout(
		URealtimeMeshComponent::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FRealtimeMeshComponentDetailsCustomization::MakeInstance)
	);

	PluginCommands = MakeShareable(new FUICommandList);

	PluginCommands->MapAction(
		FRealtimeMeshEditorCommands::Get().MarketplaceProAction,
		FExecuteAction::CreateRaw(this, &FRealtimeMeshEditorModule::MarketplaceProButtonClicked),
		FCanExecuteAction());
	PluginCommands->MapAction(
		FRealtimeMeshEditorCommands::Get().MarketplaceCoreAction,
		FExecuteAction::CreateRaw(this, &FRealtimeMeshEditorModule::MarketplaceCoreButtonClicked),
		FCanExecuteAction());
	PluginCommands->MapAction(
		FRealtimeMeshEditorCommands::Get().DiscordAction,
		FExecuteAction::CreateRaw(this, &FRealtimeMeshEditorModule::DiscordButtonClicked),
		FCanExecuteAction());
	PluginCommands->MapAction(
		FRealtimeMeshEditorCommands::Get().DocumentationAction,
		FExecuteAction::CreateRaw(this, &FRealtimeMeshEditorModule::DocumentationButtonClicked),
		FCanExecuteAction());
	PluginCommands->MapAction(
		FRealtimeMeshEditorCommands::Get().IssuesAction,
		FExecuteAction::CreateRaw(this, &FRealtimeMeshEditorModule::IssuesButtonClicked),
		FCanExecuteAction());

	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FRealtimeMeshEditorModule::RegisterMenus));


	OnMapOpenedHandle = FEditorDelegates::OnMapOpened.AddLambda([this](const FString&, bool)
	{
		SetupEditorTimer();
	});
	OnMapLoadHandle = FEditorDelegates::OnMapLoad.AddLambda([this](const FString&, FCanLoadMap&)
	{		
		SetupEditorTimer();
	});
}

void FRealtimeMeshEditorModule::ShutdownModule()
{	
	FEditorDelegates::OnMapOpened.Remove(OnMapOpenedHandle);
	FEditorDelegates::OnMapLoad.Remove(OnMapLoadHandle);
	OnMapOpenedHandle.Reset();
	OnMapLoadHandle.Reset();

	ClearLumenUseTimer();

	if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.UnregisterCustomClassLayout(URealtimeMeshComponent::StaticClass()->GetFName());
	}

	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);
	FRealtimeMeshEditorStyle::Shutdown();
	FRealtimeMeshEditorCommands::Unregister();
}


void FRealtimeMeshEditorModule::RegisterMenus()
{
	// Owner will be used for cleanup in call to UToolMenus::UnregisterOwner
	FToolMenuOwnerScoped OwnerScoped(this);

	{
		UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("MainFrame.MainMenu");
		Menu = Menu->AddSubMenu("MainMenu", NAME_None, "RealtimeMesh", LOCTEXT("RealtimeMesh", "Realtime Mesh"), LOCTEXT("RealtimeMesh_Tooltip", "Open the Realtime Mesh menu"));

		FToolMenuSection& Section = Menu->FindOrAddSection("Tools");

		for (const TSharedPtr<FUICommandInfo>& Command : GetRealtimeMeshMenuCommands())
		{
			Section.AddMenuEntryWithCommandList(Command, PluginCommands);
		}
	}

	{
		UToolMenu* ToolbarMenu = UToolMenus::Get()->ExtendMenu("LevelEditor.LevelEditorToolBar.PlayToolBar");
		{
			FToolMenuSection& Section = ToolbarMenu->FindOrAddSection("RealtimeMeshTools");
			{
				FToolMenuEntry MenuEntry = FToolMenuEntry::InitComboButton(
					"RealtimeMeshTools",
					FUIAction(),
					FOnGetContent::CreateStatic(&FRealtimeMeshEditorModule::GenerateToolbarMenuContent, PluginCommands),
					LOCTEXT("RealtimeMeshTools_Label", "Realtime Mesh"),
					LOCTEXT("RealtimeMeshTools_Tooltip", "Open the Realtime Mesh menu"),
					FSlateIcon(FRealtimeMeshEditorStyle::Get().GetStyleSetName(), "RealtimeMesh.MenuAction")
				);
				Section.AddEntry(MenuEntry);
			}
		}
	}
}

TSharedRef<SWidget> FRealtimeMeshEditorModule::GenerateToolbarMenuContent(TSharedPtr<FUICommandList> Commands)
{
	const bool bShouldCloseWindowAfterMenuSelection = true;
	FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, Commands);

	MenuBuilder.BeginSection("RealtimeMesh", LOCTEXT("RealtimeMesh", "Realtime Mesh"));
	{
		for (const TSharedPtr<FUICommandInfo>& Command : GetRealtimeMeshMenuCommands())
		{
			MenuBuilder.AddMenuEntry(Command);
		}
	}
	MenuBuilder.EndSection();
	return MenuBuilder.MakeWidget();
}

void FRealtimeMeshEditorModule::MarketplaceProButtonClicked()
{
	FPlatformProcess::LaunchURL(TEXT("https://www.fab.com/listings/c04e6977-a3bd-4e24-b0a2-0b696bee90da"), nullptr, nullptr);
}

void FRealtimeMeshEditorModule::MarketplaceCoreButtonClicked()
{
	FPlatformProcess::LaunchURL(TEXT("https://www.fab.com/listings/bb2e4fbb-617c-41d3-aac6-e181eddf8b3b"), nullptr, nullptr);
}

void FRealtimeMeshEditorModule::DiscordButtonClicked()
{
	FPlatformProcess::LaunchURL(TEXT("https://discord.gg/WCgffd3h6r"), nullptr, nullptr);
}

void FRealtimeMeshEditorModule::DocumentationButtonClicked()
{
	FPlatformProcess::LaunchURL(TEXT("https://triaxis.games/realtime-mesh/"), nullptr, nullptr);
}

void FRealtimeMeshEditorModule::IssuesButtonClicked()
{
	FPlatformProcess::LaunchURL(TEXT("https://github.com/TriAxis-Games/RealtimeMeshComponent/issues"), nullptr, nullptr);
}

bool FRealtimeMeshEditorModule::IsProVersion()
{
	return IsRealtimeMeshProInstalled();
}

void FRealtimeMeshEditorModule::SetupEditorTimer()
{
	if (CanNeverShowLumenNotification())
	{
		return;
	}

	if (GEditor && !LumenUseCheckHandle.IsValid())
	{
		if (GEditor->IsTimerManagerValid())
		{
			GEditor->GetTimerManager().Get().SetTimer(LumenUseCheckHandle,
				FTimerDelegate::CreateRaw(this, &FRealtimeMeshEditorModule::CheckLumenUseTimer), 30.0f, true, 300.0f);
		}
	}
}

void FRealtimeMeshEditorModule::ClearLumenUseTimer()
{
	if (GEditor && LumenUseCheckHandle.IsValid() && GEditor->IsTimerManagerValid())
	{
		GEditor->GetTimerManager().Get().ClearTimer(LumenUseCheckHandle);
	}
	LumenUseCheckHandle.Invalidate();
}

bool FRealtimeMeshEditorModule::CanNeverShowLumenNotification()
{
	const URealtimeMeshEditorSettings* EditorSettings = GetDefault<URealtimeMeshEditorSettings>();
	// The lifetime cap is independent of the defer window.
	return IsProVersion()
		|| EditorSettings->bSuppressProUpgradeNotification
		|| EditorSettings->ProUpgradeNotificationShowCount >= GRealtimeMeshProNotificationMaxShows;
}

bool FRealtimeMeshEditorModule::CanShowLumenNotificationNow()
{
	if (LumenNotification.Pin() || !GRealtimeMeshNotifyLumenUseInCore || CanNeverShowLumenNotification())
	{
		return false;
	}

	const URealtimeMeshEditorSettings* EditorSettings = GetDefault<URealtimeMeshEditorSettings>();
	return EditorSettings->bEnableProUpgradeNotifications
		&& FDateTime::UtcNow().ToUnixTimestamp() >= EditorSettings->NextProUpgradeNotificationTime;
}

void FRealtimeMeshEditorModule::ShowLumenNotification()
{
	if (!CanShowLumenNotificationNow())
	{
		return;
	}

	{
		URealtimeMeshEditorSettings* MutableSettings = GetMutableDefault<URealtimeMeshEditorSettings>();
		MutableSettings->ProUpgradeNotificationShowCount++;
		MutableSettings->SaveConfig();
	}

	FNotificationInfo Notification(LOCTEXT("RealtimeMeshToast", "Realtime Mesh Pro adds runtime Lumen and distance field support for dynamic meshes."));

	Notification.ButtonDetails.Add(FNotificationButtonInfo(
		LOCTEXT("BuyPro", "Buy Pro!"),
		LOCTEXT("BuyProTooltip", "Open Fab to purchase the Pro version of the RealtimeMesh Component"),
		FSimpleDelegate::CreateRaw(this, &FRealtimeMeshEditorModule::HandleLumenNotificationBuyNowClicked)));
	Notification.ButtonDetails.Add(FNotificationButtonInfo(
		LOCTEXT("RemindMeLater", "Remind Me Later"),
		LOCTEXT("RemindMeLaterTooltip", "Remind me later"),
		FSimpleDelegate::CreateRaw(this, &FRealtimeMeshEditorModule::HandleLumenNotificationLaterClicked)));
	Notification.ButtonDetails.Add(FNotificationButtonInfo(
		LOCTEXT("DontRemindMe", "Ignore"),
		LOCTEXT("DontRemindMeTooltip", "Ignore this warning"),
		FSimpleDelegate::CreateRaw(this, &FRealtimeMeshEditorModule::HandleLumenNotificationIgnoreClicked)));

	// Dismissed explicitly via the buttons.
	Notification.bFireAndForget = false;
	Notification.ExpireDuration = 0.0f;

	// Set the width so that the notification doesn't resize as its text changes
	Notification.WidthOverride = 450.0f;

	Notification.bUseLargeFont = false;
	Notification.bUseThrobber = false;
	Notification.bUseSuccessFailIcons = false;

	LumenNotification = FSlateNotificationManager::Get().AddNotification(Notification);

	if (LumenNotification.IsValid())
	{
		LumenNotification.Pin()->SetCompletionState(SNotificationItem::CS_Pending);
	}
}

// Records when (or whether) the notification may reappear, saves it, and fades the toast out.
void FRealtimeMeshEditorModule::DismissLumenNotification(int32 DeferDays, bool bSuppressPermanently)
{
	URealtimeMeshEditorSettings* EditorSettings = GetMutableDefault<URealtimeMeshEditorSettings>();
	EditorSettings->NextProUpgradeNotificationTime =
		(FDateTime::UtcNow() + FTimespan::FromDays(DeferDays)).ToUnixTimestamp();
	if (bSuppressPermanently)
	{
		EditorSettings->bSuppressProUpgradeNotification = true;
	}
	EditorSettings->SaveConfig();

	if (auto Notification = LumenNotification.Pin())
	{
		Notification->SetCompletionState(SNotificationItem::CS_Success);
		Notification->SetExpireDuration(0.0f);
		Notification->ExpireAndFadeout();
	}
}

void FRealtimeMeshEditorModule::HandleLumenNotificationBuyNowClicked()
{
	MarketplaceProButtonClicked();

	// They followed the link; do not ask again regardless of whether they complete the purchase.
	DismissLumenNotification(GRealtimeMeshProNotificationDeferDays, /*bSuppressPermanently*/ true);
}

void FRealtimeMeshEditorModule::HandleLumenNotificationLaterClicked()
{
	DismissLumenNotification(GRealtimeMeshProNotificationDeferDays, /*bSuppressPermanently*/ false);
}

void FRealtimeMeshEditorModule::HandleLumenNotificationIgnoreClicked()
{
	DismissLumenNotification(GRealtimeMeshProNotificationDeferDays, /*bSuppressPermanently*/ true);
}

void FRealtimeMeshEditorModule::CheckLumenUseTimer()
{
	if (CanNeverShowLumenNotification())
	{
		ClearLumenUseTimer();
		return;
	}

	// The sweep below is the expensive part; skip it while the notification couldn't show anyway.
	if (!CanShowLumenNotificationNow())
	{
		return;
	}

	// Shows the notification if any editor world whose platform supports Lumen GI has a Realtime Mesh Component.
	bool bHasActiveRMC = false;
	for (TObjectIterator<URealtimeMeshComponent> It; It; ++It)
	{
		const AActor* Owner = It->GetOwner();
		if (!IsValid(*It) || !IsValid(Owner) || Owner->IsPendingKillPending() || !IsValid(Owner->GetWorld()))
		{
			continue;
		}
		const UWorld* World = Owner->GetWorld();
		if (World->IsEditorWorld() && !World->IsPreviewWorld() && World->Scene
			&& DoesPlatformSupportLumenGI(GetFeatureLevelShaderPlatform(World->Scene->GetFeatureLevel())))
		{
			bHasActiveRMC = true;
			break;
		}
	}
	
	if (bHasActiveRMC)
	{
		ShowLumenNotification();
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FRealtimeMeshEditorModule, RealtimeMeshEditor)
