// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Runtime/Launch/Resources/Version.h"
#include "StaticMeshResources.h"
#include "Core/RealtimeMeshCoreFwd.h"

DECLARE_STATS_GROUP(TEXT("RealtimeMesh"), STATGROUP_RealtimeMesh, STATCAT_Advanced);

namespace RealtimeMesh
{
	// Custom version for runtime mesh serialization
	namespace FRealtimeMeshVersion
	{
		enum Type
		{
			Initial = 0,
			StreamsNowHoldEntireKey = 1,
			DataRestructure = 2,
			CollisionUpdateFlowRestructure = 3,
			StreamKeySizeChanged = 4,
			RemovedNamedStreamElements = 5,
			SimpleMeshStoresCollisionConfig = 6,
			ImprovingDataTypes = 7,
			SimpleMeshStoresCustomComplexCollision = 8,
			DistanceFieldAndCardRepresentationSupport = 9,
			SupportOptionalDataSerialization = 10,
			CollisionOverhaul = 11,
			DrawTypeMovedToSectionGroup = 12,
			ActorSupportsOptionalConstructionDefer = 13,
			SectionGroupComputeWritable = 14,
			SerializeSectionKeyBufferSlotAndStreamType = 15,
			SerializeSectionGroupKeySlotIndex = 16,
			SerializeCollisionMeshName = 17,
			BufferSetRayTracingOptOut = 18,
			BufferSetCPUWritable = 19,

			// -----<new versions can be added above this line>-------------------------------------------------
			VersionPlusOne,
			LatestVersion = VersionPlusOne - 1
		};

		const static FGuid GUID = FGuid(0xAF3DD80C, 0x4C114B25, 0x9C7A9515, 0x5062D6E9);
	}



	/** Deleter function for TSharedPtrs that only allows the object to be destructed on the render thread. */
	template <typename Type>
	struct FRealtimeMeshRenderThreadDeleter
	{
		void operator()(Type* Object) const
		{
			if (IsInRenderingThread())
			{
				delete Object;
			}
			else
			{
				ENQUEUE_RENDER_COMMAND(FRealtimeMeshProxyDeleterCommand)(
					[Object](FRHICommandListImmediate& RHICmdList)
					{
						delete static_cast<Type*>(Object);
					}
				);
			}
		}
	};

	/**
	 * TSharedPtr deleter for FRenderResources shared across COW snapshots. Calls ReleaseResource
	 * and deletes on the render thread; only the last reference knows release is safe.
	 */
	template <typename Type>
	struct FRealtimeMeshRenderResourceDeleter
	{
		void operator()(Type* Object) const
		{
			auto ReleaseAndDelete = [Object]()
			{
				if (Object && Object->IsInitialized())
				{
					Object->ReleaseResource();
				}
				delete Object;
			};

			if (IsInRenderingThread())
			{
				ReleaseAndDelete();
			}
			else
			{
				ENQUEUE_RENDER_COMMAND(FRealtimeMeshRenderResourceDeleterCommand)(
					[ReleaseAndDelete = MoveTemp(ReleaseAndDelete)](FRHICommandListImmediate& RHICmdList) mutable
					{
						ReleaseAndDelete();
					}
				);
			}
		}
	};

	/**
	 * Copy-on-write pointer for nodes in the COW snapshot tree. Reads are const-only; Write()
	 * clones via T::Clone() (must return TSharedRef<T>) if any other holder, typically a
	 * published snapshot, shares the object. Tracking which slots were cloned in a batch is
	 * the owning collection's job.
	 */
	template <typename T>
	class TCowPtr
	{
	public:
		TCowPtr() = default;
		TCowPtr(std::nullptr_t) {}
		TCowPtr(const TSharedPtr<T>& InPtr) : Ptr(InPtr) {}
		TCowPtr(TSharedPtr<T>&& InPtr) : Ptr(MoveTemp(InPtr)) {}
		TCowPtr(const TSharedRef<T>& InRef) : Ptr(InRef) {}

		bool IsValid() const { return Ptr.IsValid(); }
		explicit operator bool() const { return IsValid(); }

		const T& Read() const { check(IsValid()); return *Ptr; }
		const T* operator->() const { return Ptr.Get(); }
		const T& operator*() const { check(IsValid()); return *Ptr; }
		const T* Get() const { return Ptr.Get(); }

		// Clones first if shared, so the mutation never leaks into a published snapshot.
		T& Write()
		{
			check(IsValid());
			if (Ptr.GetSharedReferenceCount() > 1)
			{
				Ptr = TSharedPtr<T>(Ptr->Clone());
			}
			return *Ptr;
		}

		// True if Write() would not clone right now.
		bool IsUnique() const { return Ptr.IsValid() && Ptr.IsUnique(); }

		// Mutable access that never clones; the slot must already be unique. Unlike Write(),
		// it can't clone-and-rebind if another holder appeared after an IsUnique() check, so a
		// concurrent game-thread reader never sees the pointer swapped.
		T* GetUniqueUnchecked()
		{
			check(IsUnique());
			return Ptr.Get();
		}

		void Reset() { Ptr.Reset(); }

		TSharedPtr<const T> ToSharedPtrConst() const { return Ptr; }

		bool operator==(const TCowPtr& Other) const { return Ptr == Other.Ptr; }
		bool operator!=(const TCowPtr& Other) const { return Ptr != Other.Ptr; }

	private:
		TSharedPtr<T> Ptr;
	};


#define CREATE_RMC_PTR_TYPES(TypeName) \
	using TypeName##Ref = TSharedRef<TypeName, ESPMode::ThreadSafe>; \
	using TypeName##Ptr = TSharedPtr<TypeName, ESPMode::ThreadSafe>; \
	using TypeName##WeakPtr = TWeakPtr<TypeName, ESPMode::ThreadSafe>; \
	using TypeName##ConstRef = TSharedRef<const TypeName, ESPMode::ThreadSafe>; \
	using TypeName##ConstPtr = TSharedPtr<const TypeName, ESPMode::ThreadSafe>; \
	using TypeName##ConstWeakPtr = TWeakPtr<const TypeName, ESPMode::ThreadSafe>;

	struct FRealtimeMeshGPUUpdateBuilder;

	struct FRealtimeMeshStream;

	struct FRealtimeMeshUpdateState;
	CREATE_RMC_PTR_TYPES(FRealtimeMeshUpdateState);
	
	class FRealtimeMeshVertexFactory;
	CREATE_RMC_PTR_TYPES(FRealtimeMeshVertexFactory);

	class FRealtimeMeshBufferSetProxy;
	CREATE_RMC_PTR_TYPES(FRealtimeMeshBufferSetProxy);

	class FRealtimeMeshSectionProxy;
	CREATE_RMC_PTR_TYPES(FRealtimeMeshSectionProxy);

	class FRealtimeMeshLODProxy;
	CREATE_RMC_PTR_TYPES(FRealtimeMeshLODProxy);

	class FRealtimeMeshProxy;
	CREATE_RMC_PTR_TYPES(FRealtimeMeshProxy);

	class FRealtimeMeshContext;
	CREATE_RMC_PTR_TYPES(FRealtimeMeshContext);

	class FRealtimeMeshBufferSet;
	CREATE_RMC_PTR_TYPES(FRealtimeMeshBufferSet);

	class FRealtimeMeshSection;
	CREATE_RMC_PTR_TYPES(FRealtimeMeshSection);

	class FRealtimeMeshLOD;
	CREATE_RMC_PTR_TYPES(FRealtimeMeshLOD);

	class FRealtimeMesh;
	CREATE_RMC_PTR_TYPES(FRealtimeMesh);

#undef CREATE_RMC_PTR_TYPES

	// Old SectionGroup names of the buffer set types.
	using FRealtimeMeshSectionGroupProxy UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetProxy.") = FRealtimeMeshBufferSetProxy;
	using FRealtimeMeshSectionGroupProxyRef UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetProxyRef.") = FRealtimeMeshBufferSetProxyRef;
	using FRealtimeMeshSectionGroupProxyPtr UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetProxyPtr.") = FRealtimeMeshBufferSetProxyPtr;
	using FRealtimeMeshSectionGroupProxyWeakPtr UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetProxyWeakPtr.") = FRealtimeMeshBufferSetProxyWeakPtr;
	using FRealtimeMeshSectionGroupProxyConstRef UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetProxyConstRef.") = FRealtimeMeshBufferSetProxyConstRef;
	using FRealtimeMeshSectionGroupProxyConstPtr UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetProxyConstPtr.") = FRealtimeMeshBufferSetProxyConstPtr;
	using FRealtimeMeshSectionGroupProxyConstWeakPtr UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetProxyConstWeakPtr.") = FRealtimeMeshBufferSetProxyConstWeakPtr;

	using FRealtimeMeshSectionGroup UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSet.") = FRealtimeMeshBufferSet;
	using FRealtimeMeshSectionGroupRef UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetRef.") = FRealtimeMeshBufferSetRef;
	using FRealtimeMeshSectionGroupPtr UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetPtr.") = FRealtimeMeshBufferSetPtr;
	using FRealtimeMeshSectionGroupWeakPtr UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetWeakPtr.") = FRealtimeMeshBufferSetWeakPtr;
	using FRealtimeMeshSectionGroupConstRef UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetConstRef.") = FRealtimeMeshBufferSetConstRef;
	using FRealtimeMeshSectionGroupConstPtr UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetConstPtr.") = FRealtimeMeshBufferSetConstPtr;
	using FRealtimeMeshSectionGroupConstWeakPtr UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetConstWeakPtr.") = FRealtimeMeshBufferSetConstWeakPtr;

	class FRealtimeMeshGPUBuffer;
}


class URealtimeMesh;
class URealtimeMeshComponent;
