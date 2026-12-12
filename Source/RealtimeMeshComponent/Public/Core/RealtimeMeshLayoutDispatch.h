// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCoreFwd.h"
#include "RealtimeMeshDataStream.h"
#include "Containers/ArrayView.h"

namespace RealtimeMesh
{
	/**
	 * Typed dispatch over a runtime stream layout: calls the lambda with a TArrayView of
	 * whichever of Ts matches the stream's layout, so its loop runs on native types with no
	 * per-row dispatch. Returns false if no type matched (callers can fall back to a
	 * converting path).
	 *
	 * Example:
	 *
	 *   FBox3f Box(ForceInit);
	 *   TLayoutDispatch<FVector3f, FVector3d>::Visit(*Position,
	 *       [&Box](auto View)
	 *       {
	 *           using T = typename decltype(View)::ElementType;
	 *           for (int32 i = 0; i < View.Num(); ++i)
	 *           {
	 *               Box += FVector3f(View[i]);
	 *           }
	 *       });
	 */
	template <typename... Ts>
	struct TLayoutDispatch
	{
		template <typename FnType>
		static bool Visit(const FRealtimeMeshStream& Stream, FnType&& Fn)
		{
			return VisitImpl<FnType, Ts...>(Stream, Forward<FnType>(Fn));
		}

		template <typename FnType>
		static bool VisitMutable(FRealtimeMeshStream& Stream, FnType&& Fn)
		{
			return VisitImplMutable<FnType, Ts...>(Stream, Forward<FnType>(Fn));
		}

	private:
		template <typename FnType, typename First, typename... Rest>
		static bool VisitImpl(const FRealtimeMeshStream& Stream, FnType&& Fn)
		{
			if (Stream.GetLayout() == GetRealtimeMeshBufferLayout<First>())
			{
				const auto View = MakeArrayView(
					reinterpret_cast<const First*>(Stream.GetData()),
					Stream.Num());
				Fn(View);
				return true;
			}
			if constexpr (sizeof...(Rest) > 0)
			{
				return VisitImpl<FnType, Rest...>(Stream, Forward<FnType>(Fn));
			}
			else
			{
				return false;
			}
		}

		template <typename FnType, typename First, typename... Rest>
		static bool VisitImplMutable(FRealtimeMeshStream& Stream, FnType&& Fn)
		{
			if (Stream.GetLayout() == GetRealtimeMeshBufferLayout<First>())
			{
				const auto View = MakeArrayView(
					reinterpret_cast<First*>(Stream.GetData()),
					Stream.Num());
				Fn(View);
				return true;
			}
			if constexpr (sizeof...(Rest) > 0)
			{
				return VisitImplMutable<FnType, Rest...>(Stream, Forward<FnType>(Fn));
			}
			else
			{
				return false;
			}
		}
	};

	/**
	 * Like TLayoutDispatch but matches element type only, ignoring elements per row. The lambda
	 * gets a flat view of Num() * NumElements values (e.g. uint16 matches both scalar uint16 and
	 * TIndex3<uint16> index streams).
	 */
	template <typename... Ts>
	struct TElementDispatch
	{
		template <typename FnType>
		static bool Visit(const FRealtimeMeshStream& Stream, FnType&& Fn)
		{
			return VisitImpl<FnType, Ts...>(Stream, Forward<FnType>(Fn));
		}

		template <typename FnType>
		static bool VisitMutable(FRealtimeMeshStream& Stream, FnType&& Fn)
		{
			return VisitImplMutable<FnType, Ts...>(Stream, Forward<FnType>(Fn));
		}

	private:
		template <typename FnType, typename First, typename... Rest>
		static bool VisitImpl(const FRealtimeMeshStream& Stream, FnType&& Fn)
		{
			if (Stream.GetLayout().GetElementType() == GetRealtimeMeshDataElementType<First>())
			{
				const int32 TotalElems = Stream.Num() * Stream.GetLayout().GetNumElements();
				const auto View = MakeArrayView(reinterpret_cast<const First*>(Stream.GetData()), TotalElems);
				Fn(View);
				return true;
			}
			if constexpr (sizeof...(Rest) > 0)
			{
				return VisitImpl<FnType, Rest...>(Stream, Forward<FnType>(Fn));
			}
			else
			{
				return false;
			}
		}

		template <typename FnType, typename First, typename... Rest>
		static bool VisitImplMutable(FRealtimeMeshStream& Stream, FnType&& Fn)
		{
			if (Stream.GetLayout().GetElementType() == GetRealtimeMeshDataElementType<First>())
			{
				const int32 TotalElems = Stream.Num() * Stream.GetLayout().GetNumElements();
				const auto View = MakeArrayView(reinterpret_cast<First*>(Stream.GetData()), TotalElems);
				Fn(View);
				return true;
			}
			if constexpr (sizeof...(Rest) > 0)
			{
				return VisitImplMutable<FnType, Rest...>(Stream, Forward<FnType>(Fn));
			}
			else
			{
				return false;
			}
		}
	};
}
