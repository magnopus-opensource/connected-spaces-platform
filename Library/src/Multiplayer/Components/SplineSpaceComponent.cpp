/*
 * Copyright 2023 Magnopus LLC

 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include "CSP/Multiplayer/Components/SplineSpaceComponent.h"
#include "CSP/Common/Systems/Log/LogSystem.h"
#include "CSP/Common/fmt_Formatters.h"
#include "Multiplayer/ComponentSchema.h"

#include "Multiplayer/Script/ComponentBinding/SplineSpaceComponentScriptInterface.h"

#include "tinyspline.h"

namespace csp::multiplayer
{
using namespace schema;

namespace
{
    struct TsSpline
    {
        tsBSpline s = ts_bspline_init();
        ~TsSpline() { ts_bspline_free(&s); }
    };

    struct TsNet
    {
        tsDeBoorNet n = ts_deboornet_init();
        ~TsNet() { ts_deboornet_free(&n); }
    };
}

const auto Schema = ComponentSchema {
    static_cast<ComponentSchema::TypeIdType>(ComponentType::Spline),
    "Spline",
    csp::common::Array<ComponentProperty> {
        {
            static_cast<ComponentProperty::KeyType>(SplinePropertyKeys::Waypoints),
            "waypoints", // not exposed to scripting via an auto-generated property (has a legacy manual getter function)
            PlainValue<float> { 0.f },
            /*.IsScriptable =*/false,
        },
    },
};

const ComponentSchema& SplineSpaceComponent::GetSchema() { return Schema; }

SplineSpaceComponent::SplineSpaceComponent(csp::common::LogSystem* LogSystem, SpaceEntity* Parent)
    : SplineSpaceComponent(Schema, LogSystem, Parent)
{
}

std::unique_ptr<SplineSpaceComponent> SplineSpaceComponent::TryMake(
    const ComponentSchema& InSchema, csp::common::LogSystem* LogSystem, SpaceEntity* Parent)
{
    if (!IsCompatible(SplineSpaceComponent::GetSchema(), InSchema))
    {
        return nullptr;
    }

    return std::unique_ptr<SplineSpaceComponent>(new SplineSpaceComponent(InSchema, LogSystem, Parent));
}

SplineSpaceComponent::SplineSpaceComponent(const ComponentSchema& InSchema, csp::common::LogSystem* LogSystem, SpaceEntity* Parent)
    : ComponentBase(InSchema, LogSystem, Parent)
{
    SetScriptInterface(new SplineSpaceComponentScriptInterface(this));
}

csp::common::Vector3 SplineSpaceComponent::GetLocationAlongSpline(float NormalisedDistance)
{
    csp::common::List<csp::common::Vector3> ListPoints = GetWaypoints();
    if (ListPoints.Size() != 0)
    {
        std::vector<tsReal> InternalPoints;
        InternalPoints.reserve(ListPoints.Size() * 3);

        for (size_t i = 0; i < ListPoints.Size(); ++i)
        {
            InternalPoints.push_back(static_cast<double>(ListPoints[i].X));
            InternalPoints.push_back(static_cast<double>(ListPoints[i].Y));
            InternalPoints.push_back(static_cast<double>(ListPoints[i].Z));
        }

        constexpr size_t Dimension = 3;

        tsStatus Status { };
        TsSpline Spline;

        tsError Err = ts_bspline_interpolate_cubic_natural(InternalPoints.data(), InternalPoints.size() / Dimension, Dimension, &Spline.s, &Status);

        if (Err != TS_SUCCESS)
        {
            if (LogSystem != nullptr)
            {
                LogSystem->LogMsg(csp::common::LogLevel::Error,
                    fmt::format("SplineSpaceComponent::GetLocationAlongSpline spline error: {}", Status.message).c_str());
            }

            return { };
        }

        TsNet Net;
        Err = ts_bspline_eval(&Spline.s, NormalisedDistance, &Net.n, &Status);

        if (Err != TS_SUCCESS)
        {
            if (LogSystem != nullptr)
            {
                LogSystem->LogMsg(csp::common::LogLevel::Error,
                    fmt::format("SplineSpaceComponent::GetLocationAlongSpline spline error: {}", Status.message).c_str());
            }

            return { };
        }

        const tsReal* ptr = ts_deboornet_result_ptr(&Net.n);

        std::vector<tsReal> SplineResult(ptr, ptr + ts_deboornet_dimension(&Net.n));
        return { static_cast<float>(SplineResult[0]), static_cast<float>(SplineResult[1]), static_cast<float>(SplineResult[2]) };
    }
    else
    {
        if (LogSystem != nullptr)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Error, "Waypoints not Set.");
        }

        return { };
    }
};

csp::common::List<csp::common::Vector3> SplineSpaceComponent::GetWaypoints() const
{
    csp::common::List<csp::common::Vector3> returnList;

    const auto& RepVal = GetIntegerProperty(static_cast<uint32_t>(SplinePropertyKeys::Waypoints));

    for (int i = 0; i < RepVal; ++i)
    {
        returnList.Append(GetVector3Property(static_cast<uint32_t>((static_cast<int>(SplinePropertyKeys::Waypoints) + 1) + i)));
    }

    return returnList;
}

void SplineSpaceComponent::SetWaypoints(const csp::common::List<csp::common::Vector3>& Waypoints)
{
    SetPropertyDirect(static_cast<uint32_t>(SplinePropertyKeys::Waypoints), (int64_t)Waypoints.Size());

    for (size_t i = 0; i < Waypoints.Size(); ++i)
    {
        SetPropertyDirect(static_cast<uint32_t>((static_cast<int>(SplinePropertyKeys::Waypoints) + 1) + i), Waypoints[i]);
    }
}
} // namespace csp::multiplayer
