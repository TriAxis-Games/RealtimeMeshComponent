// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RealtimeMeshUpdateDiagnostics.h"

#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

#include <atomic>

namespace RealtimeMesh::Diagnostics
{
#if RMC_UPDATE_DIAGNOSTICS
	namespace
	{
		std::atomic<uint64> GEventCounts[static_cast<int32>(EUpdatePathEvent::Num)];
		std::atomic<uint64> GGameThreadStreamBytesCopied;
		std::atomic<uint64> GStreamBytesUploaded;
		std::atomic<uint64> GInstanceBufferBytesWritten;
		std::atomic<uint64> GRayTracingInstanceGathers;
		std::atomic<uint64> GRayTracingInstanceGatherCycles;

		uint64 Read(EUpdatePathEvent Event)
		{
			return GEventCounts[static_cast<int32>(Event)].load(std::memory_order_relaxed);
		}
	}

	void CountUpdatePathEvent(EUpdatePathEvent Event)
	{
		GEventCounts[static_cast<int32>(Event)].fetch_add(1, std::memory_order_relaxed);
	}

	namespace
	{
		FCriticalSection GLiveUploadsLock;
		TMap<const void*, FLiveUploadPayload> GLiveUploads;
	}

	void NoteUploadPayload(const void* Upload, const void* Payload, int64 NumBytes)
	{
		FScopeLock Lock(&GLiveUploadsLock);
		if (Payload)
		{
			GLiveUploads.Add(Upload, FLiveUploadPayload{ Payload, NumBytes });
		}
		else
		{
			GLiveUploads.Remove(Upload);
		}
	}

	void NoteStreamBytesUploaded(int64 NumBytes)
	{
		GStreamBytesUploaded.fetch_add(static_cast<uint64>(FMath::Max<int64>(NumBytes, 0)), std::memory_order_relaxed);
	}

	void CountInstanceBufferBytes(uint64 NumBytes)
	{
		GInstanceBufferBytesWritten.fetch_add(NumBytes, std::memory_order_relaxed);
	}

	FScopedRayTracingInstanceGather::FScopedRayTracingInstanceGather()
		: StartCycles(FPlatformTime::Cycles64())
	{
	}

	FScopedRayTracingInstanceGather::~FScopedRayTracingInstanceGather()
	{
		GRayTracingInstanceGathers.fetch_add(1, std::memory_order_relaxed);
		GRayTracingInstanceGatherCycles.fetch_add(FPlatformTime::Cycles64() - StartCycles, std::memory_order_relaxed);
	}

	void NoteStreamCopy(int64 NumBytes)
	{
		if (NumBytes > 0 && IsInGameThread())
		{
			GGameThreadStreamBytesCopied.fetch_add(static_cast<uint64>(NumBytes), std::memory_order_relaxed);
		}
	}

	namespace
	{
		std::atomic<uint64> GCollisionEventCounts[static_cast<int32>(ECollisionEvent::Num)];
		std::atomic<uint64> GCollisionTrianglesExtracted;
		std::atomic<uint64> GCollisionPhaseCycles[static_cast<int32>(ECollisionPhase::Num)];

		uint64 Read(ECollisionEvent Event)
		{
			return GCollisionEventCounts[static_cast<int32>(Event)].load(std::memory_order_relaxed);
		}

		double ReadSeconds(ECollisionPhase Phase)
		{
			return FPlatformTime::ToSeconds64(GCollisionPhaseCycles[static_cast<int32>(Phase)].load(std::memory_order_relaxed));
		}
	}

	void CountCollisionEvent(ECollisionEvent Event, uint64 Count)
	{
		GCollisionEventCounts[static_cast<int32>(Event)].fetch_add(Count, std::memory_order_relaxed);
	}

	void CountTrianglesExtracted(uint64 NumTriangles)
	{
		GCollisionTrianglesExtracted.fetch_add(NumTriangles, std::memory_order_relaxed);
	}

	namespace
	{
		// Nested timers of one phase on one thread (a synchronous cook applies inside the end of frame) count once.
		thread_local int32 GCollisionTimerDepth[static_cast<int32>(ECollisionPhase::Num)];
	}

	FScopedCollisionTimer::FScopedCollisionTimer(ECollisionPhase InPhase)
		: Phase(InPhase)
		, StartCycles(FPlatformTime::Cycles64())
	{
		++GCollisionTimerDepth[static_cast<int32>(Phase)];
	}

	FScopedCollisionTimer::~FScopedCollisionTimer()
	{
		if (--GCollisionTimerDepth[static_cast<int32>(Phase)] == 0)
		{
			GCollisionPhaseCycles[static_cast<int32>(Phase)].fetch_add(FPlatformTime::Cycles64() - StartCycles, std::memory_order_relaxed);
		}
	}
#endif

	FCollisionCounters GetCollisionCounters()
	{
		FCollisionCounters Counters;
#if RMC_UPDATE_DIAGNOSTICS
		Counters.CooksStarted = Read(ECollisionEvent::CookStarted);
		Counters.CooksApplied = Read(ECollisionEvent::CookApplied);
		Counters.CooksDiscarded = Read(ECollisionEvent::CookDiscarded);
		Counters.BufferSetsExtracted = Read(ECollisionEvent::BufferSetExtracted);
		Counters.TrianglesExtracted = GCollisionTrianglesExtracted.load(std::memory_order_relaxed);
		Counters.TriangleMeshesCooked = Read(ECollisionEvent::TriangleMeshCooked);
		Counters.ExtractSeconds = ReadSeconds(ECollisionPhase::Extract);
		Counters.CookSeconds = ReadSeconds(ECollisionPhase::Cook);
		Counters.GameThreadSeconds = ReadSeconds(ECollisionPhase::GameThread);
#endif
		return Counters;
	}

	FCollisionCounters FCollisionCounters::operator-(const FCollisionCounters& Other) const
	{
		FCollisionCounters Result;
		Result.CooksStarted = CooksStarted - Other.CooksStarted;
		Result.CooksApplied = CooksApplied - Other.CooksApplied;
		Result.CooksDiscarded = CooksDiscarded - Other.CooksDiscarded;
		Result.BufferSetsExtracted = BufferSetsExtracted - Other.BufferSetsExtracted;
		Result.TrianglesExtracted = TrianglesExtracted - Other.TrianglesExtracted;
		Result.TriangleMeshesCooked = TriangleMeshesCooked - Other.TriangleMeshesCooked;
		Result.ExtractSeconds = ExtractSeconds - Other.ExtractSeconds;
		Result.CookSeconds = CookSeconds - Other.CookSeconds;
		Result.GameThreadSeconds = GameThreadSeconds - Other.GameThreadSeconds;
		return Result;
	}

	FString FCollisionCounters::ToString() const
	{
		return FString::Printf(TEXT("cooks started %llu, applied %llu, discarded %llu; buffer sets extracted %llu (%llu triangles), triangle meshes cooked %llu; extract %.2f ms, cook %.2f ms, game thread %.2f ms"),
			CooksStarted, CooksApplied, CooksDiscarded, BufferSetsExtracted, TrianglesExtracted, TriangleMeshesCooked,
			ExtractSeconds * 1000.0, CookSeconds * 1000.0, GameThreadSeconds * 1000.0);
	}

	TArray<FLiveUploadPayload> GetLiveUploadPayloads()
	{
		TArray<FLiveUploadPayload> Result;
#if RMC_UPDATE_DIAGNOSTICS
		FScopeLock Lock(&GLiveUploadsLock);
		GLiveUploads.GenerateValueArray(Result);
#endif
		return Result;
	}

	FUpdatePathCounters GetUpdatePathCounters()
	{
		FUpdatePathCounters Counters;
#if RMC_UPDATE_DIAGNOSTICS
		Counters.SceneProxiesCreated = Read(EUpdatePathEvent::SceneProxyCreated);
		Counters.StaticElementGathers = Read(EUpdatePathEvent::StaticElementsGathered);
		Counters.VersionsPublished = Read(EUpdatePathEvent::VersionPublished);
		Counters.InPlaceUpdatesApplied = Read(EUpdatePathEvent::InPlaceUpdateApplied);
		Counters.VersionsAdopted = Read(EUpdatePathEvent::VersionAdopted);
		Counters.RecreateRequests = Read(EUpdatePathEvent::RecreateRequested);
		Counters.GameThreadStreamBytesCopied = GGameThreadStreamBytesCopied.load(std::memory_order_relaxed);
		Counters.InstanceBufferWrites = Read(EUpdatePathEvent::InstanceBufferWritten);
		Counters.InstanceBufferBytesWritten = GInstanceBufferBytesWritten.load(std::memory_order_relaxed);
		Counters.StreamBytesUploaded = GStreamBytesUploaded.load(std::memory_order_relaxed);
		Counters.RayTracingInstanceGathers = GRayTracingInstanceGathers.load(std::memory_order_relaxed);
		Counters.RayTracingInstanceGatherCycles = GRayTracingInstanceGatherCycles.load(std::memory_order_relaxed);
#endif
		return Counters;
	}

	FUpdatePathCounters FUpdatePathCounters::operator-(const FUpdatePathCounters& Other) const
	{
		FUpdatePathCounters Result;
		Result.SceneProxiesCreated = SceneProxiesCreated - Other.SceneProxiesCreated;
		Result.StaticElementGathers = StaticElementGathers - Other.StaticElementGathers;
		Result.VersionsPublished = VersionsPublished - Other.VersionsPublished;
		Result.InPlaceUpdatesApplied = InPlaceUpdatesApplied - Other.InPlaceUpdatesApplied;
		Result.VersionsAdopted = VersionsAdopted - Other.VersionsAdopted;
		Result.RecreateRequests = RecreateRequests - Other.RecreateRequests;
		Result.GameThreadStreamBytesCopied = GameThreadStreamBytesCopied - Other.GameThreadStreamBytesCopied;
		Result.InstanceBufferWrites = InstanceBufferWrites - Other.InstanceBufferWrites;
		Result.InstanceBufferBytesWritten = InstanceBufferBytesWritten - Other.InstanceBufferBytesWritten;
		Result.StreamBytesUploaded = StreamBytesUploaded - Other.StreamBytesUploaded;
		Result.RayTracingInstanceGathers = RayTracingInstanceGathers - Other.RayTracingInstanceGathers;
		Result.RayTracingInstanceGatherCycles = RayTracingInstanceGatherCycles - Other.RayTracingInstanceGatherCycles;
		return Result;
	}

	FString FUpdatePathCounters::ToString() const
	{
		return FString::Printf(TEXT("scene proxies created %llu, static element gathers %llu, versions published %llu, in-place updates %llu, versions adopted %llu, recreate requests %llu, game-thread stream bytes copied %llu, instance buffer writes %llu (%llu bytes), stream bytes uploaded %llu, ray tracing instance gathers %llu (%.3f ms)"),
			SceneProxiesCreated, StaticElementGathers, VersionsPublished, InPlaceUpdatesApplied, VersionsAdopted, RecreateRequests, GameThreadStreamBytesCopied, InstanceBufferWrites,
			InstanceBufferBytesWritten, StreamBytesUploaded, RayTracingInstanceGathers, FPlatformTime::ToMilliseconds64(RayTracingInstanceGatherCycles));
	}
}
