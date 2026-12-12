// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RenderProxy/RealtimeMeshInstanceSceneData.h"

#include "RenderingThread.h"
#include "SceneManagement.h"
#include "UnrealEngine.h"
#include "Misc/ScopeLock.h"
#include "RealtimeMeshUpdateDiagnostics.h"

namespace RealtimeMesh
{
	FRealtimeMeshInstanceSceneData::FRealtimeMeshInstanceSceneData(FRealtimeMeshInstanceRenderData&& InInstances, const FRealtimeMeshInstanceDrawSettings& InSettings,
		const FMatrix& InPrimitiveLocalToWorld)
		: Instances(MoveTemp(InInstances))
		, Settings(InSettings)
		, PrimitiveLocalToWorld(InPrimitiveLocalToWorld)
		, PrevPrimitiveLocalToWorld(InPrimitiveLocalToWorld)
	{
		WriteBuffers();
	}

	void FRealtimeMeshInstanceSceneData::SetInstances_RenderThread(FRealtimeMeshInstanceRenderData&& InInstances)
	{
		check(IsInRenderingThread());
		Instances = MoveTemp(InInstances);
		PrevPrimitiveLocalToWorld = PrimitiveLocalToWorld;
		WriteBuffers();
	}

	void FRealtimeMeshInstanceSceneData::SetPrimitiveTransform_RenderThread(const FMatrix& NewPrimitiveLocalToWorld)
	{
		if (!PrimitiveLocalToWorld.Equals(NewPrimitiveLocalToWorld, 0.0))
		{
			PrevPrimitiveLocalToWorld = PrimitiveLocalToWorld;
			PrimitiveLocalToWorld = NewPrimitiveLocalToWorld;
			WriteBuffers();
		}
	}

	void FRealtimeMeshInstanceSceneData::WriteBuffers()
	{
		Diagnostics::CountUpdatePathEvent(Diagnostics::EUpdatePathEvent::InstanceBufferWritten);
		bInstanceToWorldTransformsValid = false;

		const int32 NumInstances = Instances.Num();
		const bool bHasPrevTransforms = HasPrevTransforms();

		FInstanceSceneDataBuffers::FAccessTag AccessTag(PointerHash(this));
		FInstanceSceneDataBuffers::FWriteView View = Buffers.BeginWriteAccess(AccessTag);
		Buffers.SetPrimitiveLocalToWorld(PrimitiveLocalToWorld, AccessTag);

		View.Flags = FInstanceDataFlags();
		View.Flags.bHasPerInstanceCustomData = Instances.NumCustomDataFloats > 0;
		View.Flags.bHasPerInstanceDynamicData = bHasPrevTransforms;
		View.Flags.bHasPerInstanceRandom = true;

		View.InstanceLocalBounds.Reset();
		View.InstanceLocalBounds.Add(FRenderBounds(Instances.MeshLocalBounds.GetBox()));

		View.InstanceToPrimitiveRelative.SetNumUninitialized(NumInstances);
		for (int32 Index = 0; Index < NumInstances; ++Index)
		{
			View.InstanceToPrimitiveRelative[Index] = Buffers.ComputeInstanceToPrimitiveRelative(Instances.InstanceToPrimitive[Index], AccessTag);
		}

		View.PrevInstanceToPrimitiveRelative.Reset();
		if (bHasPrevTransforms)
		{
			const FRenderTransform PrevPrimitiveToRelativeWorld = GetPrevPrimitiveToRelativeWorld(AccessTag);
			View.PrevInstanceToPrimitiveRelative.SetNumUninitialized(NumInstances);
			for (int32 Index = 0; Index < NumInstances; ++Index)
			{
				View.PrevInstanceToPrimitiveRelative[Index] = MakePrevInstanceToPrimitiveRelative(Index, PrevPrimitiveToRelativeWorld);
			}
		}

		View.NumCustomDataFloats = View.Flags.bHasPerInstanceCustomData ? Instances.NumCustomDataFloats : 0;
		View.InstanceCustomData.Reset();
		if (View.Flags.bHasPerInstanceCustomData)
		{
			View.InstanceCustomData = Instances.CustomData;
		}

		View.InstanceRandomIDs = Instances.RandomIDs;

		Diagnostics::CountInstanceBufferBytes(View.InstanceLocalBounds.Num() * sizeof(FRenderBounds)
			+ (View.InstanceToPrimitiveRelative.Num() + View.PrevInstanceToPrimitiveRelative.Num()) * sizeof(FRenderTransform)
			+ (View.InstanceCustomData.Num() + View.InstanceRandomIDs.Num()) * sizeof(float));

		Buffers.EndWriteAccess(AccessTag);
		Buffers.ValidateData();
	}

	FRenderTransform FRealtimeMeshInstanceSceneData::GetPrevPrimitiveToRelativeWorld(FInstanceSceneDataBuffers::FAccessTag AccessTag) const
	{
		return FDFMatrix::MakeToRelativeWorldMatrix(FVector3f(Buffers.GetPrimitiveWorldSpaceOffset(AccessTag)), PrevPrimitiveLocalToWorld).M;
	}

	FRenderTransform FRealtimeMeshInstanceSceneData::MakePrevInstanceToPrimitiveRelative(int32 InstanceIndex, const FRenderTransform& PrevPrimitiveToRelativeWorld) const
	{
		// Relative to where the component was then (as ISM's are), so moving the component shows motion too.
		FRenderTransform PrevInstanceToRelativeWorld = FRenderTransform(Instances.PrevInstanceToPrimitive[InstanceIndex]) * PrevPrimitiveToRelativeWorld;
		PrevInstanceToRelativeWorld.Orthogonalize();
		return PrevInstanceToRelativeWorld;
	}

	void FRealtimeMeshInstanceSceneData::UpdateInstances_RenderThread(FRealtimeMeshInstanceRenderDataUpdate&& Update)
	{
		check(IsInRenderingThread());
		const int32 OldNum = Instances.Num();
		const int32 NewNum = Update.NumInstances;
		const int32 NumFloats = Instances.NumCustomDataFloats;
		const bool bHasPrevTransforms = HasPrevTransforms();
		check(NewNum >= OldNum && Instances.RandomIDs.Num() + Update.AddedRandomIDs.Num() == NewNum);

		Instances.InstanceToPrimitive.SetNumUninitialized(NewNum);
		if (bHasPrevTransforms)
		{
			Instances.PrevInstanceToPrimitive.SetNumUninitialized(NewNum);
		}
		Instances.CustomData.SetNumUninitialized(NewNum * NumFloats);
		Instances.RandomIDs.Append(Update.AddedRandomIDs);

		int32 Source = 0;
		for (const TPair<int32, int32>& Range : Update.TransformRanges)
		{
			check(Range.Key >= 0 && Range.Key + Range.Value <= NewNum);
			FMemory::Memcpy(&Instances.InstanceToPrimitive[Range.Key], &Update.InstanceToPrimitive[Source], Range.Value * sizeof(FMatrix44f));
			if (bHasPrevTransforms)
			{
				FMemory::Memcpy(&Instances.PrevInstanceToPrimitive[Range.Key], &Update.PrevInstanceToPrimitive[Source], Range.Value * sizeof(FMatrix44f));
			}
			Source += Range.Value;
		}
		Source = 0;
		for (const TPair<int32, int32>& Range : Update.CustomDataRanges)
		{
			check(Range.Key >= 0 && Range.Key + Range.Value <= NewNum);
			FMemory::Memcpy(&Instances.CustomData[Range.Key * NumFloats], &Update.CustomData[Source * NumFloats], Range.Value * NumFloats * sizeof(float));
			Source += Range.Value;
		}

		Diagnostics::CountUpdatePathEvent(Diagnostics::EUpdatePathEvent::InstanceBufferWritten);
		bInstanceToWorldTransformsValid = false;

		FInstanceSceneDataBuffers::FAccessTag AccessTag(PointerHash(this));
		FInstanceSceneDataBuffers::FWriteView View = Buffers.BeginWriteAccess(AccessTag);
		uint64 NumBytes = 0;

		View.InstanceToPrimitiveRelative.SetNumUninitialized(NewNum);
		for (const TPair<int32, int32>& Range : Update.TransformRanges)
		{
			for (int32 Index = Range.Key; Index < Range.Key + Range.Value; ++Index)
			{
				View.InstanceToPrimitiveRelative[Index] = Buffers.ComputeInstanceToPrimitiveRelative(Instances.InstanceToPrimitive[Index], AccessTag);
			}
			NumBytes += Range.Value * sizeof(FRenderTransform);
		}

		if (bHasPrevTransforms)
		{
			View.PrevInstanceToPrimitiveRelative.SetNumUninitialized(NewNum);
			if (!PrevPrimitiveLocalToWorld.Equals(PrimitiveLocalToWorld, 0.0))
			{
				// As SetInstances_RenderThread: an edit ends the motion the primitive's last move gave every instance.
				PrevPrimitiveLocalToWorld = PrimitiveLocalToWorld;
				const FRenderTransform PrevPrimitiveToRelativeWorld = GetPrevPrimitiveToRelativeWorld(AccessTag);
				for (int32 Index = 0; Index < NewNum; ++Index)
				{
					View.PrevInstanceToPrimitiveRelative[Index] = MakePrevInstanceToPrimitiveRelative(Index, PrevPrimitiveToRelativeWorld);
				}
				NumBytes += NewNum * sizeof(FRenderTransform);
			}
			else
			{
				const FRenderTransform PrevPrimitiveToRelativeWorld = GetPrevPrimitiveToRelativeWorld(AccessTag);
				for (const TPair<int32, int32>& Range : Update.TransformRanges)
				{
					for (int32 Index = Range.Key; Index < Range.Key + Range.Value; ++Index)
					{
						View.PrevInstanceToPrimitiveRelative[Index] = MakePrevInstanceToPrimitiveRelative(Index, PrevPrimitiveToRelativeWorld);
					}
					NumBytes += Range.Value * sizeof(FRenderTransform);
				}
			}
		}

		if (View.Flags.bHasPerInstanceCustomData)
		{
			View.InstanceCustomData.SetNumUninitialized(NewNum * NumFloats);
			for (const TPair<int32, int32>& Range : Update.CustomDataRanges)
			{
				FMemory::Memcpy(&View.InstanceCustomData[Range.Key * NumFloats], &Instances.CustomData[Range.Key * NumFloats], Range.Value * NumFloats * sizeof(float));
				NumBytes += Range.Value * NumFloats * sizeof(float);
			}
		}

		View.InstanceRandomIDs.Append(Update.AddedRandomIDs);
		NumBytes += Update.AddedRandomIDs.Num() * sizeof(float);
		Diagnostics::CountInstanceBufferBytes(NumBytes);

		Buffers.EndWriteAccess(AccessTag);
		Buffers.ValidateData();
	}

	void FRealtimeMeshInstanceSceneData::SetMeshLocalBounds_RenderThread(const FBoxSphereBounds& NewMeshLocalBounds)
	{
		check(IsInRenderingThread());
		Instances.MeshLocalBounds = NewMeshLocalBounds;

		FInstanceSceneDataBuffers::FAccessTag AccessTag(PointerHash(this));
		FInstanceSceneDataBuffers::FWriteView View = Buffers.BeginWriteAccess(AccessTag);
		View.InstanceLocalBounds.Reset();
		View.InstanceLocalBounds.Add(FRenderBounds(Instances.MeshLocalBounds.GetBox()));
		Diagnostics::CountInstanceBufferBytes(sizeof(FRenderBounds));
		Buffers.EndWriteAccess(AccessTag);
	}

	bool FRealtimeMeshInstanceSceneData::GetInstanceDrawDistanceMinMax(FVector2f& OutDistanceMinMax) const
	{
		if (Settings.EndCullDistance > 0.0f)
		{
			OutDistanceMinMax = FVector2f(Settings.MinDrawDistance, Settings.EndCullDistance);
			return true;
		}
		OutDistanceMinMax = FVector2f(0.0f);
		return false;
	}

	bool FRealtimeMeshInstanceSceneData::GetInstancingFadeOutParams(FVector2f& OutInstancingFadeOutParams) const
	{
		if (Settings.StartCullDistance <= 0.0f)
		{
			return false;
		}

		// Same parameters as ISM: fade = 1 - saturate((Distance - X) * Y).
		const float ViewDistanceScale = GetCachedScalabilityCVars().ViewDistanceScale;
		const float StartDistance = Settings.StartCullDistance * ViewDistanceScale;
		const float EndDistance = Settings.EndCullDistance * ViewDistanceScale;
		OutInstancingFadeOutParams = FVector2f(StartDistance, 0.0f);
		if (EndDistance > 0.0f)
		{
			OutInstancingFadeOutParams.Y = EndDistance > StartDistance ? 1.0f / (EndDistance - StartDistance) : 1.0f;
		}
		return true;
	}

	TConstArrayView<FMatrix> FRealtimeMeshInstanceSceneData::GetInstanceToWorldTransforms() const
	{
		FScopeLock Lock(&InstanceToWorldTransformsLock);
		if (!bInstanceToWorldTransformsValid)
		{
			InstanceToWorldTransforms.SetNumUninitialized(Instances.Num());
			for (int32 Index = 0; Index < Instances.Num(); ++Index)
			{
				InstanceToWorldTransforms[Index] = FMatrix(Instances.InstanceToPrimitive[Index]) * PrimitiveLocalToWorld;
			}
			bInstanceToWorldTransformsValid = true;
		}
		return InstanceToWorldTransforms;
	}

	SIZE_T FRealtimeMeshInstanceSceneData::GetAllocatedSize() const
	{
		return Instances.InstanceToPrimitive.GetAllocatedSize() + Instances.PrevInstanceToPrimitive.GetAllocatedSize()
			+ Instances.CustomData.GetAllocatedSize() + Instances.RandomIDs.GetAllocatedSize()
			+ InstanceToWorldTransforms.GetAllocatedSize();
	}
}
