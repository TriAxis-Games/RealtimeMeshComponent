// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCore.h"
#include "RealtimeMeshGuard.h"
#include "Core/RealtimeMeshKeys.h"
#include "Core/RealtimeMeshDataStream.h"
#include "Async/Async.h"

struct FRealtimeMeshSimpleGeometry;
struct FRealtimeMeshCollisionConfiguration;
struct FRealtimeMeshCollisionInfo;
enum class ERealtimeMeshCollisionUpdateResult : uint8;

namespace RealtimeMesh
{
	struct FRealtimeMeshUpdateContext;

	// KeyFuncs for TSet<TSharedRef<InElementType>> keyed by GetKey_AssumesLocked(). The element
	// type must befriend the specialization, since that accessor is protected.
	template <typename InElementType, typename InKeyType>
	struct TRealtimeMeshRefKeyFuncs : BaseKeyFuncs<TSharedRef<InElementType>, InKeyType, false>
	{
		using ElementInitType = typename BaseKeyFuncs<TSharedRef<InElementType>, InKeyType, false>::ElementInitType;
		using KeyInitType = typename BaseKeyFuncs<TSharedRef<InElementType>, InKeyType, false>::KeyInitType;

		static KeyInitType GetSetKey(ElementInitType Element)
		{
			return Element->GetKey_AssumesLocked();
		}

		static bool Matches(KeyInitType A, KeyInitType B)
		{
			return A == B;
		}

		static uint32 GetKeyHash(KeyInitType Key)
		{
			return GetTypeHash(Key);
		}
	};

	// ReSharper disable CppExpressionWithoutSideEffects
	struct FRealtimeMeshBounds
	{
	private:
		TOptional<FBoxSphereBounds3f> UserSetBounds;
		TOptional<FBoxSphereBounds3f> CalculatedBounds;

	public:
		bool HasUserSetBounds() const { return UserSetBounds.IsSet(); }
		void SetUserSetBounds(const FBoxSphereBounds3f& InBounds) { UserSetBounds = InBounds; }
		void ClearUserSetBounds() { UserSetBounds.Reset(); }

		bool HasComputedBounds() const { return CalculatedBounds.IsSet(); }
		void SetComputedBounds(const FBoxSphereBounds3f& InBounds) { CalculatedBounds = InBounds; }
		void ClearCachedValue() { CalculatedBounds.Reset(); }

		bool HasBounds() const { return UserSetBounds.IsSet() || CalculatedBounds.IsSet(); }
		const FBoxSphereBounds3f& GetBounds() const { check(HasBounds()); return UserSetBounds.IsSet()? UserSetBounds.GetValue() : CalculatedBounds.GetValue(); }

		const FBoxSphereBounds3f& GetComputedBounds() const { check(HasComputedBounds()); return CalculatedBounds.GetValue(); }

		TOptional<FBoxSphereBounds3f> Get() const { return UserSetBounds.IsSet() ? UserSetBounds : CalculatedBounds; }
		
		void Reset()
		{
			UserSetBounds.Reset();
			CalculatedBounds.Reset();
		}

		friend FArchive& operator<<(FArchive& Ar, FRealtimeMeshBounds& Bounds)
		{
			if (Ar.CustomVer(FRealtimeMeshVersion::GUID) >= FRealtimeMeshVersion::DataRestructure)
			{
				Ar << Bounds.UserSetBounds;
				Ar << Bounds.CalculatedBounds;
			}
			else
			{
				FBoxSphereBounds3f TempBounds;
				Ar << TempBounds;
				Bounds.CalculatedBounds = TempBounds;
			}
			return Ar;
		}

	};
	// ReSharper restore CppExpressionWithoutSideEffects


	// Union of the children's set bounds, skipping unset ones. Keep the iteration order and
	// left-folded `+` so the floating-point result stays bit-stable.
	template <typename RangeType, typename ProjectionType>
	TOptional<FBoxSphereBounds3f> AccumulateBounds(const RangeType& Elements, ProjectionType Projection)
	{
		TOptional<FBoxSphereBounds3f> NewBounds;
		for (const auto& Element : Elements)
		{
			const TOptional<FBoxSphereBounds3f> ElementBounds = Projection(Element);
			if (ElementBounds.IsSet())
			{
				if (!NewBounds.IsSet())
				{
					NewBounds = *ElementBounds;
					continue;
				}
				NewBounds = *NewBounds + *ElementBounds;
			}
		}
		return NewBounds;
	}

	// Hull of the children's stream ranges; unset only if Elements is empty.
	template <typename RangeType, typename ProjectionType>
	TOptional<FRealtimeMeshStreamRange> AccumulateStreamRangeHull(const RangeType& Elements, ProjectionType Projection)
	{
		TOptional<FRealtimeMeshStreamRange> NewRange;
		for (const auto& Element : Elements)
		{
			if (!NewRange.IsSet())
			{
				NewRange = Projection(Element);
				continue;
			}
			NewRange = NewRange->Hull(Projection(Element));
		}
		return NewRange;
	}


	// Unused by RMC: nothing raises or consumes these. FRealtimeMeshUpdateCommittedEvent reports what an update changed.
	enum class UE_DEPRECATED(5.8, "Unused by RMC.") ERealtimeMeshChangeType
	{
		Unknown,
		Added,
		Updated,
		Removed
	};

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	using FRealtimeMeshStreamChangedEvent UE_DEPRECATED(5.8, "Unused by RMC.") = TMulticastDelegate<void(const FRealtimeMeshBufferSetKey&, const FRealtimeMeshStreamKey&, ERealtimeMeshChangeType)>;
	using FRealtimeMeshStreamPropertyChangedEvent UE_DEPRECATED(5.8, "Unused by RMC.") = TMulticastDelegate<void(const FRealtimeMeshBufferSetKey&, const FRealtimeMeshStreamKey&)>;

	using FRealtimeMeshSectionChangedEvent UE_DEPRECATED(5.8, "Unused by RMC.") = TMulticastDelegate<void(const FRealtimeMeshSectionKey&, ERealtimeMeshChangeType)>;
	using FRealtimeMeshSectionPropertyChangedEvent UE_DEPRECATED(5.8, "Unused by RMC.") = TMulticastDelegate<void(const FRealtimeMeshSectionKey&)>;

	using FRealtimeMeshSectionGroupChangedEvent UE_DEPRECATED(5.8, "Unused by RMC.") = TMulticastDelegate<void(const FRealtimeMeshBufferSetKey&, ERealtimeMeshChangeType)>;
	using FRealtimeMeshSectionGroupPropertyChangedEvent UE_DEPRECATED(5.8, "Unused by RMC.") = TMulticastDelegate<void(const FRealtimeMeshBufferSetKey&)>;

	using FRealtimeMeshLODChangedEvent UE_DEPRECATED(5.8, "Unused by RMC.") = TMulticastDelegate<void(const FRealtimeMeshLODKey&, ERealtimeMeshChangeType)>;
	using FRealtimeMeshLODPropertyChangedEvent UE_DEPRECATED(5.8, "Unused by RMC.") = TMulticastDelegate<void(const FRealtimeMeshLODKey&)>;

	using FRealtimeMeshPropertyChangedEvent UE_DEPRECATED(5.8, "Unused by RMC.") = TMulticastDelegate<void()>;
	using FRealtimeMeshRenderDataChangedEvent UE_DEPRECATED(5.8, "Unused by RMC.") = TMulticastDelegate<void(bool, int32)>;

	using FRealtimeMeshRequestEndOfFrameUpdateDelegate UE_DEPRECATED(5.8, "Unused by RMC.") = TDelegate<void()>;
	using FRealtimeMeshCollisionUpdateDelegate UE_DEPRECATED(5.8, "Unused by RMC.") = TDelegate<void(const TSharedRef<TPromise<ERealtimeMeshCollisionUpdateResult>>&,
		const TSharedRef<FRealtimeMeshCollisionInfo>&, bool)>;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	DECLARE_MULTICAST_DELEGATE(FRealtimeMeshSimpleEvent);

	/**
	 * Broadcast from FRealtimeMeshUpdateContext::Commit after FinalizeUpdate, with the write lock
	 * held, on the committing thread (not necessarily the game thread). GetState()'s dirty trees
	 * describe what the batch touched. Subscribers must copy what they need and return quickly:
	 * no mesh edits, no blocking.
	 */
	DECLARE_MULTICAST_DELEGATE_OneParam(FRealtimeMeshUpdateCommittedEvent, FRealtimeMeshUpdateContext&);

	class FRealtimeMeshRayTracingState;

	/**
	 * Per-mesh shared state: lock, name, weak back-pointers to the UObject and render proxy, and
	 * mesh-level events. Not meant to be subclassed; type-specific construction lives on FRealtimeMesh.
	 */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshContext : public TSharedFromThis<FRealtimeMeshContext>
	{
		mutable FRealtimeMeshGuard Guard;
		FName MeshName;

		TWeakObjectPtr<URealtimeMesh> OwningMesh;
		FRealtimeMeshWeakPtr Owner;
		FRealtimeMeshProxyWeakPtr Proxy;

		FRealtimeMeshSimpleEvent OnRenderProxyRequiresUpdateEvent;
		FRealtimeMeshSimpleEvent OnRenderProxyAdoptedEvent;
		FRealtimeMeshSimpleEvent OnBoundsChangedEvent;
		FRealtimeMeshUpdateCommittedEvent OnUpdateCommittedEvent;

		TUniquePtr<FRealtimeMeshRayTracingState> RayTracingState;

	public:
		~FRealtimeMeshContext();

		FRealtimeMeshContext();

		/** Ray tracing state shared by every version of the mesh. Defined in the render proxy's private code. */
		FRealtimeMeshRayTracingState& GetRayTracingState() const { return *RayTracingState; }

		void SetOwnerMesh(URealtimeMesh* InOwningMesh, const FRealtimeMeshRef& InOwner);
		UE_DEPRECATED(5.8, "Unused: the render proxy belongs to FRealtimeMesh. Use FRealtimeMesh::GetRenderProxy.")
		void SetProxy(const FRealtimeMeshProxyRef& InProxy) { Proxy = InProxy; }

		FRealtimeMeshGuard& GetGuard() const { return Guard; }
		FName GetMeshName() const { return MeshName; }
		void SetMeshName(FName InName) { MeshName = InName; }

		URealtimeMesh* GetOwningMesh() const { return OwningMesh.Get(); }
		FRealtimeMeshPtr GetOwner() const { return Owner.Pin(); }
		UE_DEPRECATED(5.8, "Null unless SetProxy was called: the render proxy belongs to FRealtimeMesh. Use FRealtimeMesh::GetRenderProxy.")
		FRealtimeMeshProxyPtr GetProxy() const { return Proxy.Pin(); }

		/** The feature level the mesh's render resources are made for: always GMaxRHIFeatureLevel. */
		ERHIFeatureLevel::Type GetFeatureLevel() const;

		bool WantsStreamOnGPU(const FRealtimeMeshStreamKey& StreamKey) const
		{
			const FRealtimeMeshStreamSchema* Schema = FRealtimeMeshStreamSchema::Find(StreamKey);
			return Schema && Schema->bBoundOnGPU;
		}


		/** Game thread: a published version needs the mesh's scene proxies recreated. */
		FRealtimeMeshSimpleEvent& OnRenderProxyRequiresUpdate() { return OnRenderProxyRequiresUpdateEvent; }
		/**
		 * Game thread: no scene proxy of the mesh needs recreating for a published version; each takes it between
		 * frames or at its static mesh regather, which the components start by sending their transforms.
		 */
		FRealtimeMeshSimpleEvent& OnRenderProxyAdopted() { return OnRenderProxyAdoptedEvent; }
		FRealtimeMeshSimpleEvent& OnBoundsChanged() { return OnBoundsChangedEvent; }
		FRealtimeMeshUpdateCommittedEvent& OnUpdateCommitted() { return OnUpdateCommittedEvent; }


		// Factory conveniences so children can call Context->CreateX(K) without pinning the owner.
		FRealtimeMeshSectionRef     CreateSection(const FRealtimeMeshSectionKey& InKey) const;
		FRealtimeMeshBufferSetRef   CreateBufferSet(const FRealtimeMeshBufferSetKey& InKey) const;
		FRealtimeMeshLODRef         CreateLOD(const FRealtimeMeshLODKey& InKey) const;
		FRealtimeMeshUpdateStateRef CreateUpdateState() const;

		FRealtimeMeshSectionProxyRef     CreateSectionProxy(const FRealtimeMeshSectionKey& InKey) const;
		FRealtimeMeshBufferSetProxyRef   CreateBufferSetProxy(const FRealtimeMeshBufferSetKey& InKey) const;
		FRealtimeMeshLODProxyRef         CreateLODProxy(const FRealtimeMeshLODKey& InKey) const;
		FRealtimeMeshVertexFactoryRef    CreateVertexFactory() const;

		UE_DEPRECATED(5.8, "Use CreateBufferSet.")
		FRealtimeMeshBufferSetRef CreateSectionGroup(const FRealtimeMeshBufferSetKey& InKey) const { return CreateBufferSet(InKey); }
		UE_DEPRECATED(5.8, "Use CreateBufferSetProxy.")
		FRealtimeMeshBufferSetProxyRef CreateSectionGroupProxy(const FRealtimeMeshBufferSetKey& InKey) const { return CreateBufferSetProxy(InKey); }

	};
}
