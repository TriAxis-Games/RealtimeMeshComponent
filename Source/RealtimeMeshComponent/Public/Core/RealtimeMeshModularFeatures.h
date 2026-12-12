// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreFwd.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"

namespace RealtimeMesh
{
	/* Registers Type as a modular feature for the lifetime of this object. */
	template<typename Type>
	class TRealtimeMeshModularFeatureRegistration : FNoncopyable
	{
	private:
		Type Interface;
	public:
		TRealtimeMeshModularFeatureRegistration()
		{
			IModularFeatures::Get().RegisterModularFeature(Type::GetModularFeatureName(), &Interface);
		}

		~TRealtimeMeshModularFeatureRegistration()
		{
			IModularFeatures::Get().UnregisterModularFeature(Type::GetModularFeatureName(), &Interface);
		}
	};
}