// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RealtimeMeshCore.h"

#include "RealtimeMesh.h"
#include "Data/RealtimeMeshBufferSet.h"
#include "Data/RealtimeMeshLOD.h"
#include "Data/RealtimeMeshSection.h"
#include "Data/RealtimeMeshData.h"
#include "Core/RealtimeMeshKeys.h"
#include "Data/RealtimeMeshUpdateBuilder.h"
#include "RenderProxy/RealtimeMeshLODProxy.h"
#include "RenderProxy/RealtimeMeshProxy.h"
#include "RenderProxy/RealtimeMeshBufferSetProxy.h"
#include "RenderProxy/RealtimeMeshSectionProxy.h"
#include "RenderProxy/RealtimeMeshVertexFactory.h"
#include "RenderProxy/RealtimeMeshStaticRayTracing.h"
#include <atomic>


enum class ERealtimeMeshStreamType_OLD
{
	Unknown,
	Vertex,
	Index,
};
static_assert(sizeof(ERealtimeMeshStreamType_OLD) == 4);

int32 RealtimeMesh::AllocateUniqueKeySlot()
{
	// Starts at a random point, so a key saved with a mesh in another run is unlikely to come up again.
	static std::atomic<uint32> Next(GetTypeHash(FGuid::NewGuid()));
	const uint32 Offset = Next.fetch_add(1, std::memory_order_relaxed) & ((1u << 30) - 1);
	return static_cast<int32>(0x80000000u | Offset);
}

namespace
{
	// Exports against the value itself, so no field is left out as equal to its default.
	template <typename KeyType>
	void ExportEveryField(const KeyType& Key, FString& ValueStr, UObject* Parent, int32 PortFlags, UObject* ExportRootScope)
	{
		KeyType::StaticStruct()->ExportText(ValueStr, &Key, &Key, Parent, PortFlags, ExportRootScope, /*bAllowNativeOverride*/ false);
	}
}

bool FRealtimeMeshLODKey::ExportTextItem(FString& ValueStr, const FRealtimeMeshLODKey& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const
{
	ExportEveryField(*this, ValueStr, Parent, PortFlags, ExportRootScope);
	return true;
}

bool FRealtimeMeshBufferSetKey::ExportTextItem(FString& ValueStr, const FRealtimeMeshBufferSetKey& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const
{
	ExportEveryField(*this, ValueStr, Parent, PortFlags, ExportRootScope);
	return true;
}

bool FRealtimeMeshSectionKey::ExportTextItem(FString& ValueStr, const FRealtimeMeshSectionKey& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const
{
	ExportEveryField(*this, ValueStr, Parent, PortFlags, ExportRootScope);
	return true;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshStreamKey& Key)
{
	Ar << Key.StreamName;

	if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) < RealtimeMesh::FRealtimeMeshVersion::StreamKeySizeChanged)
	{
		check(Ar.IsLoading());
		ERealtimeMeshStreamType_OLD OldKey;
		Ar << OldKey;
		Key.StreamType = static_cast<ERealtimeMeshStreamType>(OldKey);
	}
	else
	{
		Ar << Key.StreamType;		
	}
	
	return Ar;
}

namespace RealtimeMesh
{
	FRealtimeMeshContext::FRealtimeMeshContext()
		: RayTracingState(MakeUnique<FRealtimeMeshRayTracingState>())
	{
	}

	FRealtimeMeshContext::~FRealtimeMeshContext() = default;

	void FRealtimeMeshContext::SetOwnerMesh(URealtimeMesh* InOwningMesh, const FRealtimeMeshRef& InOwner)
	{
		OwningMesh = InOwningMesh;
		Owner = InOwner;
	}

	ERHIFeatureLevel::Type FRealtimeMeshContext::GetFeatureLevel() const
	{
		// One set of render resources serves every scene the mesh is drawn in, whatever their feature levels.
		return GMaxRHIFeatureLevel;
	}

	FRealtimeMeshSectionRef FRealtimeMeshContext::CreateSection(const FRealtimeMeshSectionKey& InKey) const
	{
		const auto Mesh = Owner.Pin();
		check(Mesh.IsValid());
		return Mesh->CreateSection(InKey);
	}

	FRealtimeMeshBufferSetRef FRealtimeMeshContext::CreateBufferSet(const FRealtimeMeshBufferSetKey& InKey) const
	{
		const auto Mesh = Owner.Pin();
		check(Mesh.IsValid());
		return Mesh->CreateBufferSet(InKey);
	}

	FRealtimeMeshLODRef FRealtimeMeshContext::CreateLOD(const FRealtimeMeshLODKey& InKey) const
	{
		const auto Mesh = Owner.Pin();
		check(Mesh.IsValid());
		return Mesh->CreateLOD(InKey);
	}

	FRealtimeMeshUpdateStateRef FRealtimeMeshContext::CreateUpdateState() const
	{
		const auto Mesh = Owner.Pin();
		check(Mesh.IsValid());
		return Mesh->CreateUpdateState();
	}

	// Leaves only customize data-side types, so render-thread proxies are constructed directly.
	FRealtimeMeshSectionProxyRef FRealtimeMeshContext::CreateSectionProxy(const FRealtimeMeshSectionKey& InKey) const
	{
		return MakeShareable(new FRealtimeMeshSectionProxy(ConstCastSharedRef<FRealtimeMeshContext>(this->AsShared()), InKey),
		                     FRealtimeMeshRenderThreadDeleter<FRealtimeMeshSectionProxy>());
	}

	FRealtimeMeshBufferSetProxyRef FRealtimeMeshContext::CreateBufferSetProxy(const FRealtimeMeshBufferSetKey& InKey) const
	{
		return MakeShareable(new FRealtimeMeshBufferSetProxy(ConstCastSharedRef<FRealtimeMeshContext>(this->AsShared()), InKey),
		                     FRealtimeMeshRenderThreadDeleter<FRealtimeMeshBufferSetProxy>());
	}

	FRealtimeMeshLODProxyRef FRealtimeMeshContext::CreateLODProxy(const FRealtimeMeshLODKey& InKey) const
	{
		return MakeShareable(new FRealtimeMeshLODProxy(ConstCastSharedRef<FRealtimeMeshContext>(this->AsShared()), InKey),
		                     FRealtimeMeshRenderThreadDeleter<FRealtimeMeshLODProxy>());
	}

	FRealtimeMeshVertexFactoryRef FRealtimeMeshContext::CreateVertexFactory() const
	{
		return MakeShareable(new FRealtimeMeshLocalVertexFactory(GetFeatureLevel()),
		                     FRealtimeMeshRenderResourceDeleter<FRealtimeMeshLocalVertexFactory>());
	}
}

