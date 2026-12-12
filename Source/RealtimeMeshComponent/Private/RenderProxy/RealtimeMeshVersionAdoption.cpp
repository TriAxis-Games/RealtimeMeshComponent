// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RenderProxy/RealtimeMeshVersionAdoption.h"

#include "Async/Async.h"
#include "Core/RealtimeMeshEngineCompat.h"
#include "Data/RealtimeMeshData.h"
#include "Data/RealtimeMeshShared.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeLock.h"
#include "RealtimeMeshUpdateDiagnostics.h"
#include "RenderDeferredCleanup.h"
#include "RenderingThread.h"
#include "RenderProxy/RealtimeMeshBufferSetProxy.h"
#include "RenderProxy/RealtimeMeshComponentProxy.h"
#include "RenderProxy/RealtimeMeshLODProxy.h"
#include "RenderProxy/RealtimeMeshProxy.h"
#include "RenderProxy/RealtimeMeshSectionProxy.h"
#include "RenderProxy/RealtimeMeshStaticRayTracing.h"
#include "RealtimeMeshRenderHooks.h"
#include "RealtimeMeshComponentModule.h"
#include "HAL/IConsoleManager.h"

namespace RealtimeMesh
{
	namespace
	{
		bool IsEmpty(const FRealtimeMeshProxy& Version)
		{
			return !Version.GetDrawMask().HasAnyFlags();
		}

		// Whether DrawStaticElements produces the same mesh batches from both versions. Published nodes are
		// immutable, so a shared node draws the same; anything else counts as different.
		bool HaveSameStaticDrawPath(const FRealtimeMeshProxy& A, const FRealtimeMeshProxy& B)
		{
			const TArrayView<const int32> LODsA = A.GetActiveStaticLODIndices();
			const TArrayView<const int32> LODsB = B.GetActiveStaticLODIndices();
			if (LODsA.Num() != LODsB.Num())
			{
				return false;
			}
			for (int32 Position = 0; Position < LODsA.Num(); ++Position)
			{
				const int32 LODIndex = LODsA[Position];
				if (LODsB[Position] != LODIndex
					|| A.GetScreenSizeRangeForLOD(LODIndex) != B.GetScreenSizeRangeForLOD(LODIndex)
					|| A.GetLODScreenSize(LODIndex) != B.GetLODScreenSize(LODIndex))
				{
					return false;
				}

				const FRealtimeMeshLODProxy* LODA = A.GetLODs()[LODIndex].Get();
				const FRealtimeMeshLODProxy* LODB = B.GetLODs()[LODIndex].Get();
				if (LODA == LODB)
				{
					continue;
				}
				const TArray<FRealtimeMeshRenderEntry>& EntriesA = LODA->GetStaticRenderEntries();
				const TArray<FRealtimeMeshRenderEntry>& EntriesB = LODB->GetStaticRenderEntries();
				if (EntriesA.Num() != EntriesB.Num())
				{
					return false;
				}
				for (int32 EntryIndex = 0; EntryIndex < EntriesA.Num(); ++EntryIndex)
				{
					const FRealtimeMeshRenderEntry& EntryA = EntriesA[EntryIndex];
					const FRealtimeMeshRenderEntry& EntryB = EntriesB[EntryIndex];
					if (LODA->GetBufferSets()[EntryA.BufferSetIndex].Get() != LODB->GetBufferSets()[EntryB.BufferSetIndex].Get()
						|| LODA->GetSections()[EntryA.SectionIndex].Get() != LODB->GetSections()[EntryB.SectionIndex].Get())
					{
						return false;
					}
				}
			}
			return true;
		}

		struct FRetiredRealtimeMeshVersion final : FDeferredCleanupInterface
		{
			explicit FRetiredRealtimeMeshVersion(TSharedPtr<const FRealtimeMeshProxy>&& InVersion)
				: Version(MoveTemp(InVersion))
			{
			}

			TSharedPtr<const FRealtimeMeshProxy> Version;
		};

		// Render thread only: the innermost FScopedDeferPublishNotification.
		SceneProxyRegistry::FScopedDeferPublishNotification* GDeferPublishNotification = nullptr;

		void NotifyGameThread(TWeakPtr<const FRealtimeMesh> MeshWeak, bool bRecreateSceneProxies)
		{
			Diagnostics::CountUpdatePathEvent(bRecreateSceneProxies ? Diagnostics::EUpdatePathEvent::RecreateRequested : Diagnostics::EUpdatePathEvent::VersionAdopted);
			SceneProxyRegistry::FPublishNotification Notification;
			Notification.bPending = true;
			Notification.bRecreateSceneProxies = bRecreateSceneProxies;
			if (IsInRenderingThread() && GDeferPublishNotification)
			{
				GDeferPublishNotification->Notification.bPending = true;
				GDeferPublishNotification->Notification.bRecreateSceneProxies |= bRecreateSceneProxies;
				return;
			}
			AsyncTask(ENamedThreads::GameThread, [MeshWeak = MoveTemp(MeshWeak), Notification]()
			{
				Notification.Broadcast(MeshWeak);
			});
		}

		// Locked rather than render-thread only: a scene proxy that was never removed from its scene unregisters
		// from its destructor, which the renderer can run on a task thread.
		FCriticalSection GRegistryLock;
		TMap<const FRealtimeMeshContext*, TArray<FRealtimeMeshComponentSceneProxy*, TInlineAllocator<2>>> GRegistry;
		// The registered scene proxies that may wait for something the end-of-frame check looks at, so that check costs
		// nothing per frame for the others.
		TSet<FRealtimeMeshComponentSceneProxy*> GEndOfFrameCheck;
		FDelegateHandle GEndFrameHandle;

		const FRealtimeMeshContext* GetRegistryKey(const FRealtimeMeshComponentSceneProxy& SceneProxy)
		{
			// Every version of a mesh shares the mesh's context, and a scene proxy pins its version, so the
			// context outlives the registration.
			return &SceneProxy.GetRealtimeMeshProxy()->GetContext().Get();
		}
	}

	namespace
	{
		FAutoConsoleCommand GLogRayTracingPathsCommand(
			TEXT("r.RealtimeMesh.RayTracing.ListSceneProxies"),
			TEXT("Logs every Realtime Mesh scene proxy's ray tracing path (static, or dynamic and why)."),
			FConsoleCommandDelegate::CreateStatic(&SceneProxyRegistry::LogRayTracingPaths));
	}

	const TCHAR* LexToString(ERealtimeMeshVersionSwitch Switch)
	{
		switch (Switch)
		{
		case ERealtimeMeshVersionSwitch::BetweenFrames: return TEXT("BetweenFrames");
		case ERealtimeMeshVersionSwitch::AtStaticMeshRegather: return TEXT("AtStaticMeshRegather");
		case ERealtimeMeshVersionSwitch::InitialVersion: return TEXT("InitialVersion");
		case ERealtimeMeshVersionSwitch::NaniteResources: return TEXT("NaniteResources");
		case ERealtimeMeshVersionSwitch::DistanceField: return TEXT("DistanceField");
		case ERealtimeMeshVersionSwitch::CardRepresentation: return TEXT("CardRepresentation");
		case ERealtimeMeshVersionSwitch::CrossesEmpty: return TEXT("CrossesEmpty");
		case ERealtimeMeshVersionSwitch::VelocityStreams: return TEXT("VelocityStreams");
		case ERealtimeMeshVersionSwitch::StaticRayTracing: return TEXT("StaticRayTracing");
		case ERealtimeMeshVersionSwitch::StaticDrawPathWithLumenCards: return TEXT("StaticDrawPathWithLumenCards");
		case ERealtimeMeshVersionSwitch::MaterialRelevance: return TEXT("MaterialRelevance");
		}
		return TEXT("Unknown");
	}

	ERealtimeMeshVersionSwitch GetVersionSwitch(const FRealtimeMeshProxy& Current, const FRealtimeMeshProxy& Next, const FRealtimeMeshSceneProxyFacts* SceneProxy)
	{
		return GetVersionSwitch(Current, Next, SceneProxy, [&Next]() { return PlanStaticRayTracing(Next); });
	}

	ERealtimeMeshVersionSwitch GetVersionSwitch(const FRealtimeMeshProxy& Current, const FRealtimeMeshProxy& Next, const FRealtimeMeshSceneProxyFacts* SceneProxy,
		TFunctionRef<FRealtimeMeshStaticRayTracingPlan()> PlanNext)
	{
		if (&Current == &Next)
		{
			return ERealtimeMeshVersionSwitch::BetweenFrames;
		}

		// Nothing draws the empty version a render proxy starts with: CreateSceneProxy makes no scene proxy for it,
		// and the first publish has the components create theirs.
		if (Current.IsInitialVersion() || Next.IsInitialVersion())
		{
			return ERealtimeMeshVersionSwitch::InitialVersion;
		}

		// The component picks the scene proxy type by whether the version has Nanite resources, and a Nanite
		// scene proxy takes its resources (and their streaming registration) once, when it's created.
		if (Current.HasNaniteResources_RT() || Next.HasNaniteResources_RT() || Current.HasNaniteResources_GT() || Next.HasNaniteResources_GT())
		{
			return ERealtimeMeshVersionSwitch::NaniteResources;
		}

		// The renderer reads the distance field and Lumen cards when it adds the primitive (the distance field
		// scene and Lumen mesh cards keep what they read), and the scene proxy derives
		// bSupportsDistanceFieldRepresentation and its Lumen visibility from them in its constructor.
		if (Current.GetDistanceFieldData() != Next.GetDistanceFieldData())
		{
			return ERealtimeMeshVersionSwitch::DistanceField;
		}
		if (Current.GetCardRepresentation() != Next.GetCardRepresentation())
		{
			return ERealtimeMeshVersionSwitch::CardRepresentation;
		}

		// Conservative: a primitive with nothing to draw and one with something differ in what the renderer
		// derived when it was added (static relevance, mesh batches, ray tracing instances).
		if (IsEmpty(Current) != IsEmpty(Next))
		{
			return ERealtimeMeshVersionSwitch::CrossesEmpty;
		}

		// Materials aren't part of a version: they come from the component, and changing them recreates the
		// scene proxy (the engine does it for SetMaterial, URealtimeMesh::SetupMaterialSlot does it for slots). Which
		// slots the sections use is, and is checked against the scene proxy below.

		if (!SceneProxy)
		{
			return ERealtimeMeshVersionSwitch::BetweenFrames;
		}

		// bAlwaysHasVelocity is set in the constructor, and the scene decides whether the primitive writes
		// velocity when it adds it.
		if (VersionHasVelocityStreams(Next) != SceneProxy->bHasVelocityStreams)
		{
			return ERealtimeMeshVersionSwitch::VelocityStreams;
		}

		// The material relevance (opaque, masked, translucent, ...) is fixed in the constructor and decides which
		// passes the scene gathers the primitive for, shadow depths among them. A section whose slot has no material
		// draws with the default material, whose relevance has to be in it.
		if (!SceneProxy->bMaterialRelevanceCoversDefaultMaterial && VersionUsesMaterialSlotsFrom(Next, SceneProxy->NumMaterialSlots))
		{
			return ERealtimeMeshVersionSwitch::MaterialRelevance;
		}

		// A static ray tracing relevant scene proxy has its geometries cached by the scene: on 5.5-5.7 once, when it's
		// added (FPrimitiveSceneInfo::StaticRayTracingGeometries); on 5.8 at every re-cache, but its geometry group, which
		// every geometry has to be in, is fixed then too, and a group holds one geometry per LOD. So a version whose
		// geometries differ, or that can't be ray traced statically, needs a new scene proxy. Below, a static draw path
		// change regathers the static mesh batches, and the scene re-caches the ray tracing state with them (the mesh
		// commands come from those batches on 5.5-5.6, from the materials the scene proxy gives on 5.7-5.8).
		if (SceneProxy->bStaticRayTracingRelevant && !KeepsStaticRayTracing(SceneProxy->StaticRayTracingGeometries, PlanNext()))
		{
			return ERealtimeMeshVersionSwitch::StaticRayTracing;
		}

		// The scene keeps the mesh batches DrawStaticElements returned (vertex factory and index buffer pointers
		// included), the draw commands cached from them and Lumen's card captures. RequestStaticMeshUpdate only
		// re-caches the draw commands from those same batches. A transform update gathers them again when the
		// scene proxy has cleared bStaticElementsAlwaysUseProxyPrimitiveUniformBuffer: the scene removes the
		// batches, calls OnTransformChanged and gathers new ones afterwards, so the switch happens there. Lumen
		// keeps the surface cache it captured from the old batches until the primitive is added again.
		if (SceneProxy->bStaticElementsGathered && !HaveSameStaticDrawPath(Current, Next))
		{
			return Current.HasCardRepresentation() ? ERealtimeMeshVersionSwitch::StaticDrawPathWithLumenCards : ERealtimeMeshVersionSwitch::AtStaticMeshRegather;
		}

		return ERealtimeMeshVersionSwitch::BetweenFrames;
	}

	bool VersionHasVelocityStreams(const FRealtimeMeshProxy& Version)
	{
#if RMC_ENGINE_HAS_DEFORMATION_MOTION_VECTORS
		for (const TCowPtr<FRealtimeMeshLODProxy>& LOD : Version.GetLODs())
		{
			if (!LOD.IsValid())
			{
				continue;
			}
			for (const TCowPtr<FRealtimeMeshBufferSetProxy>& BufferSet : LOD->GetBufferSets())
			{
				if (BufferSet.IsValid() && BufferSet->GetStream(FRealtimeMeshStreams::PositionPrev).IsValid())
				{
					return true;
				}
			}
		}
#endif
		return false;
	}

	bool VersionUsesMaterialSlotsFrom(const FRealtimeMeshProxy& Version, int32 NumMaterialSlots)
	{
		for (const TCowPtr<FRealtimeMeshLODProxy>& LOD : Version.GetLODs())
		{
			if (!LOD.IsValid())
			{
				continue;
			}
			for (const TCowPtr<FRealtimeMeshSectionProxy>& Section : LOD->GetSections())
			{
				const int32 Slot = Section.IsValid() ? Section->GetMaterialSlot() : 0;
				if (Slot < 0 || Slot >= NumMaterialSlots)
				{
					return true;
				}
			}
		}
		return false;
	}

	void RetireVersion(TSharedPtr<const FRealtimeMeshProxy>&& Version)
	{
		// Deleted on the game thread once the renderer has finished the frame in flight, the same deferral the
		// engine uses for primitive scene infos; the version itself is then deleted on the render thread.
		if (Version.IsValid())
		{
			BeginCleanup(new FRetiredRealtimeMeshVersion(MoveTemp(Version)));
		}
	}

	namespace SceneProxyRegistry
	{
		void Register(FRealtimeMeshComponentSceneProxy& SceneProxy)
		{
			check(IsInRenderingThread());
			{
				FScopeLock Lock(&GRegistryLock);
				GRegistry.FindOrAdd(GetRegistryKey(SceneProxy)).AddUnique(&SceneProxy);
				// EnableStaticRayTracing may have left it waiting for its geometry to settle.
				if (SceneProxy.WaitsForEndOfFrameCheck_RenderThread())
				{
					GEndOfFrameCheck.Add(&SceneProxy);
				}
				if (!GEndFrameHandle.IsValid())
				{
					GEndFrameHandle = FCoreDelegates::OnEndFrameRT.AddStatic(&OnEndFrame_RenderThread);
				}
			}

			// Versions published between the scene proxy's construction on the game thread and now didn't reach it.
			if (const FRealtimeMeshPtr Mesh = SceneProxy.GetRealtimeMeshProxy()->GetContext()->GetOwner())
			{
				const FRealtimeMeshProxyPtr Latest = Mesh->GetRenderProxy(false);
				if (Latest.IsValid() && Latest != SceneProxy.GetRealtimeMeshProxy())
				{
					const ERealtimeMeshVersionSwitch Switch = SceneProxy.OfferVersion_RenderThread(Latest.ToSharedRef());
					if (NeedsRecreate(Switch) || Switch == ERealtimeMeshVersionSwitch::AtStaticMeshRegather)
					{
						NotifyGameThread(Mesh, NeedsRecreate(Switch));
					}
				}
			}
		}

		void Unregister(FRealtimeMeshComponentSceneProxy& SceneProxy)
		{
			FScopeLock Lock(&GRegistryLock);
			GEndOfFrameCheck.Remove(&SceneProxy);
			const FRealtimeMeshContext* Key = GetRegistryKey(SceneProxy);
			if (auto* SceneProxies = GRegistry.Find(Key))
			{
				SceneProxies->Remove(&SceneProxy);
				if (SceneProxies->IsEmpty())
				{
					GRegistry.Remove(Key);
				}
			}
		}

		void Shutdown()
		{
			if (GEndFrameHandle.IsValid())
			{
				FlushRenderingCommands();
				FCoreDelegates::OnEndFrameRT.Remove(GEndFrameHandle);
				GEndFrameHandle.Reset();
			}
		}

		void AddToEndOfFrameCheck(FRealtimeMeshComponentSceneProxy& SceneProxy)
		{
			check(IsInRenderingThread());
			FScopeLock Lock(&GRegistryLock);
			GEndOfFrameCheck.Add(&SceneProxy);
		}

		namespace
		{
			// Under GRegistryLock. The static mesh regather check runs when Frame (a render frame) is set.
			int32 CheckWaitingSceneProxies(TOptional<uint64> Frame, uint64 Now, int32 MaxRecreates)
			{
				int32 NumRecreates = 0;
				for (auto It = GEndOfFrameCheck.CreateIterator(); It; ++It)
				{
					FRealtimeMeshComponentSceneProxy* SceneProxy = *It;
					if (Frame.IsSet())
					{
						SceneProxy->RecreateIfStaticMeshRegatherOverdue_RenderThread(*Frame, MaxFramesWaitingForStaticMeshRegather);
					}
					if (MaxRecreates <= 0 || NumRecreates < MaxRecreates)
					{
						NumRecreates += SceneProxy->RecreateIfStaticRayTracingSettled_RenderThread(Now) ? 1 : 0;
					}
					if (!SceneProxy->WaitsForEndOfFrameCheck_RenderThread())
					{
						It.RemoveCurrent();
					}
				}
				return NumRecreates;
			}
		}

		void OnEndFrame_RenderThread()
		{
			check(IsInRenderingThread());
			AdvanceStaticRayTracingSettleClock();
			FScopeLock Lock(&GRegistryLock);
			CheckWaitingSceneProxies(GFrameCounterRenderThread, GetStaticRayTracingSettleClock(), GetStaticRayTracingRecreatesPerFrame());
		}

		int32 RecreateSettledSceneProxies(uint64 Now, int32 MaxRecreates)
		{
			check(IsInRenderingThread());
			FScopeLock Lock(&GRegistryLock);
			return CheckWaitingSceneProxies(NullOpt, Now, MaxRecreates);
		}

		int32 NumInEndOfFrameCheck()
		{
			FScopeLock Lock(&GRegistryLock);
			return GEndOfFrameCheck.Num();
		}

		void LogRayTracingPaths()
		{
			ENQUEUE_RENDER_COMMAND(RMC_LogRayTracingPaths)([](FRHICommandListImmediate&)
			{
				TArray<FString> Lines;
				int32 NumStatic = 0;
				{
					// Described under the lock: a scene proxy that was never removed from its scene unregisters from its
					// destructor on a task thread, so its pointer is only safe while the lock is held. Logged after.
					FScopeLock Lock(&GRegistryLock);
					for (const auto& Entry : GRegistry)
					{
						for (const FRealtimeMeshComponentSceneProxy* SceneProxy : Entry.Value)
						{
#if RHI_RAYTRACING
							NumStatic += SceneProxy->IsRayTracingStaticRelevant() ? 1 : 0;
#endif
							Lines.Add(FString::Printf(TEXT("%s (mesh %s): %s"), *SceneProxy->GetOwnerName().ToString(),
								*SceneProxy->GetRealtimeMeshProxy()->GetContext()->GetMeshName().ToString(), *SceneProxy->DescribeRayTracingPath_RenderThread()));
						}
					}
				}
				for (const FString& Line : Lines)
				{
					UE_LOG(LogRealtimeMesh, Display, TEXT("%s"), *Line);
				}
				UE_LOG(LogRealtimeMesh, Display, TEXT("%d Realtime Mesh scene proxies, %d of them static ray tracing relevant (Nanite scene proxies aren't listed)."), Lines.Num(), NumStatic);
			});
		}

		int32 NumRegistered(const FRealtimeMeshContext& Context)
		{
			FScopeLock Lock(&GRegistryLock);
			const auto* SceneProxies = GRegistry.Find(&Context);
			return SceneProxies ? SceneProxies->Num() : 0;
		}

		void OnVersionPublished(const FRealtimeMesh& Mesh, const FRealtimeMeshProxy& Previous, const TSharedRef<const FRealtimeMeshProxy>& Next)
		{
			check(IsInRenderingThread());

			// Before the scene proxies are offered Next: one recreated for it decides its ray tracing path from this.
			Next->GetContext()->GetRayTracingState().OnVersionPublished(Previous, *Next, GetStaticRayTracingSettleClock());

			bool bRecreate = NeedsRecreate(GetVersionSwitch(Previous, *Next, nullptr));
			{
				FScopeLock Lock(&GRegistryLock);
				if (auto* SceneProxies = GRegistry.Find(&Next->GetContext().Get()))
				{
					for (FRealtimeMeshComponentSceneProxy* SceneProxy : *SceneProxies)
					{
						bRecreate |= NeedsRecreate(SceneProxy->OfferVersion_RenderThread(Next));
					}
				}
			}
			NotifyGameThread(Mesh.AsWeak(), bRecreate);
		}
	}

	void SceneProxyRegistry::FPublishNotification::Broadcast(const TWeakPtr<const FRealtimeMesh>& MeshWeak) const
	{
		check(IsInGameThread());
		const auto Mesh = MeshWeak.Pin();
		if (!bPending || !Mesh.IsValid())
		{
			return;
		}
		if (bRecreateSceneProxies)
		{
			Mesh->GetContext()->OnRenderProxyRequiresUpdate().Broadcast();
		}
		else
		{
			Mesh->GetContext()->OnRenderProxyAdopted().Broadcast();
		}
	}

	SceneProxyRegistry::FScopedDeferPublishNotification::FScopedDeferPublishNotification()
		: Outer(GDeferPublishNotification)
	{
		check(IsInRenderingThread());
		GDeferPublishNotification = this;
	}

	SceneProxyRegistry::FScopedDeferPublishNotification::~FScopedDeferPublishNotification()
	{
		check(GDeferPublishNotification == this);
		GDeferPublishNotification = Outer;
	}

	void ForEachRealtimeMeshSceneProxy_RenderThread(const FRealtimeMeshContext& Context, TFunctionRef<void(const FPrimitiveSceneProxy& SceneProxy)> Func)
	{
		check(IsInRenderingThread());
		FScopeLock Lock(&GRegistryLock);
		if (const auto* SceneProxies = GRegistry.Find(&Context))
		{
			for (const FRealtimeMeshComponentSceneProxy* SceneProxy : *SceneProxies)
			{
				Func(*SceneProxy);
			}
		}
	}
}
