// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/RealtimeMeshDataStream.h"

namespace RealtimeMesh::Diagnostics
{
	/**
	 * Running totals of what mesh updates cost, since startup and for every mesh. Measure an operation by
	 * subtracting a snapshot taken before it from one taken after. All zero when RMC_UPDATE_DIAGNOSTICS is 0.
	 */
	struct REALTIMEMESHCOMPONENT_API FUpdatePathCounters
	{
		// Every RMC scene proxy constructed (the regular and the instanced one; the Nanite proxy isn't counted).
		uint64 SceneProxiesCreated = 0;
		// DrawStaticElements calls: the renderer gathering a scene proxy's static mesh batches.
		uint64 StaticElementGathers = 0;
		// Versions cloned, changed and published on the render thread.
		uint64 VersionsPublished = 0;
		// Batches of in-place stream writes applied to the current version without publishing.
		uint64 InPlaceUpdatesApplied = 0;
		// Publishes that every live scene proxy of the mesh took on the render thread, without being recreated.
		uint64 VersionsAdopted = 0;
		// Publishes that asked the game thread to recreate the mesh's scene proxies.
		uint64 RecreateRequests = 0;
		// Bytes copied between whole streams (copy construction or assignment) on the game thread.
		uint64 GameThreadStreamBytesCopied = 0;
		// Writes into instanced scene proxies' instance buffers for GPU Scene, whole or of changed instances only.
		uint64 InstanceBufferWrites = 0;
		// Bytes written into instanced scene proxies' instance buffers (transforms, custom data, random values, bounds).
		uint64 InstanceBufferBytesWritten = 0;
		// Stream bytes sent from the CPU to GPU buffers: initial data of new buffers and in-place writes.
		uint64 StreamBytesUploaded = 0;
		// GetDynamicRayTracingInstances calls on RMC's scene proxies, and the time spent in them (summed over threads).
		uint64 RayTracingInstanceGathers = 0;
		uint64 RayTracingInstanceGatherCycles = 0;

		FUpdatePathCounters operator-(const FUpdatePathCounters& Other) const;
		FString ToString() const;
	};

	REALTIMEMESHCOMPONENT_API FUpdatePathCounters GetUpdatePathCounters();

#if RMC_UPDATE_DIAGNOSTICS
	void NoteStreamBytesUploaded(int64 NumBytes);
#else
	inline void NoteStreamBytesUploaded(int64) { }
#endif

	enum class EUpdatePathEvent : uint8
	{
		SceneProxyCreated,
		StaticElementsGathered,
		VersionPublished,
		InPlaceUpdateApplied,
		VersionAdopted,
		RecreateRequested,
		InstanceBufferWritten,
		Num
	};

#if RMC_UPDATE_DIAGNOSTICS
	/** Counts one GetDynamicRayTracingInstances call and the time it took, from construction to destruction. */
	struct FScopedRayTracingInstanceGather
	{
		FScopedRayTracingInstanceGather();
		~FScopedRayTracingInstanceGather();
	private:
		uint64 StartCycles;
	};
#else
	struct FScopedRayTracingInstanceGather
	{
		// User-provided, so a local of this type is not an unreferenced variable to MSVC (C4101).
		FScopedRayTracingInstanceGather() { }
	};
#endif

#if RMC_UPDATE_DIAGNOSTICS
	void CountUpdatePathEvent(EUpdatePathEvent Event);
	void CountInstanceBufferBytes(uint64 NumBytes);
#else
	inline void CountUpdatePathEvent(EUpdatePathEvent) { }
	inline void CountInstanceBufferBytes(uint64) { }
#endif

	/** The stream data a live upload to the render thread holds. */
	struct FLiveUploadPayload
	{
		const void* Payload = nullptr;
		int64 NumBytes = 0;
	};

	/** The payloads of every upload alive now, for telling copies from data shared with the mesh's CPU copy. Empty when RMC_UPDATE_DIAGNOSTICS is 0. */
	REALTIMEMESHCOMPONENT_API TArray<FLiveUploadPayload> GetLiveUploadPayloads();

#if RMC_UPDATE_DIAGNOSTICS
	/** Records what Upload holds; a null Payload means it holds nothing (released or destroyed). */
	void NoteUploadPayload(const void* Upload, const void* Payload, int64 NumBytes);
#else
	inline void NoteUploadPayload(const void*, const void*, int64) { }
#endif

	/**
	 * Running totals of what managed mesh collision updates cost, for every mesh. Measure an operation by subtracting a
	 * snapshot taken before it from one taken after. All zero when RMC_UPDATE_DIAGNOSTICS is 0.
	 */
	struct REALTIMEMESHCOMPONENT_API FCollisionCounters
	{
		// Collision rebuilds started (one per body setup the end of a frame asked for).
		uint64 CooksStarted = 0;
		// Rebuilds whose result became the mesh's body setup.
		uint64 CooksApplied = 0;
		// Rebuilds that ended without being applied: dropped for a newer applied one, or the mesh was gone (before or
		// after they ran).
		uint64 CooksDiscarded = 0;
		// Buffer sets whose collision geometry was read out of their streams.
		uint64 BufferSetsExtracted = 0;
		// Triangles read out of buffer set streams.
		uint64 TrianglesExtracted = 0;
		// Triangle meshes cooked into Chaos geometry (buffer sets and custom meshes).
		uint64 TriangleMeshesCooked = 0;
		// Time reading buffer set geometry, cooking triangle meshes, and spent on the game thread for collision
		// (starting rebuilds, applying results; with synchronous cooking also the extraction and cook).
		double ExtractSeconds = 0.0;
		double CookSeconds = 0.0;
		double GameThreadSeconds = 0.0;

		FCollisionCounters operator-(const FCollisionCounters& Other) const;
		FString ToString() const;
	};

	REALTIMEMESHCOMPONENT_API FCollisionCounters GetCollisionCounters();

	/** ReadLock and WriteLock calls on any mesh guard made by the calling thread since it started. Zero when RMC_UPDATE_DIAGNOSTICS is 0. */
	REALTIMEMESHCOMPONENT_API uint64 GetThreadGuardLockCount();

	enum class ECollisionEvent : uint8
	{
		CookStarted,
		CookApplied,
		CookDiscarded,
		BufferSetExtracted,
		TriangleMeshCooked,
		Num
	};

	enum class ECollisionPhase : uint8
	{
		Extract,
		Cook,
		GameThread,
		Num
	};

#if RMC_UPDATE_DIAGNOSTICS
	void CountCollisionEvent(ECollisionEvent Event, uint64 Count = 1);
	void CountTrianglesExtracted(uint64 NumTriangles);

	/** Adds the time from construction to destruction to a collision phase. */
	struct FScopedCollisionTimer
	{
		explicit FScopedCollisionTimer(ECollisionPhase InPhase);
		~FScopedCollisionTimer();
	private:
		ECollisionPhase Phase;
		uint64 StartCycles;
	};
#else
	inline void CountCollisionEvent(ECollisionEvent, uint64 = 1) { }
	inline void CountTrianglesExtracted(uint64) { }
	struct FScopedCollisionTimer
	{
		explicit FScopedCollisionTimer(ECollisionPhase) { }
	};
#endif
}
