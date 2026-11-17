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

#include "CSP/Multiplayer/Components/StaticModelSpaceComponent.h"
#include "Multiplayer/ComponentSchema.h"
#include "Multiplayer/Script/ComponentBinding/StaticModelSpaceComponentScriptInterface.h"

#include <memory>

namespace csp::multiplayer
{

using namespace schema;

const auto Schema = ComponentSchema {
    static_cast<ComponentSchema::TypeIdType>(ComponentType::StaticModel),
    "StaticModel",
    csp::common::Array<ComponentProperty> {
        {
            static_cast<ComponentProperty::KeyType>(StaticModelPropertyKeys::ExternalResourceAssetId),
            "externalResourceAssetId",
            PlainValue<std::string> { "" },
        },
        {
            static_cast<ComponentProperty::KeyType>(StaticModelPropertyKeys::ExternalResourceAssetCollectionId),
            "externalResourceAssetCollectionId",
            PlainValue<std::string> { "" },
        },
        {
            static_cast<ComponentProperty::KeyType>(StaticModelPropertyKeys::Position),
            "position",
            PlainValue<csp::common::Vector3> { csp::common::Vector3::Zero() },
        },
        {
            static_cast<ComponentProperty::KeyType>(StaticModelPropertyKeys::Rotation),
            "rotation",
            PlainValue<csp::common::Vector4> { csp::common::Vector4::Identity() },
        },
        {
            static_cast<ComponentProperty::KeyType>(StaticModelPropertyKeys::Scale),
            "scale",
            PlainValue<csp::common::Vector3> { csp::common::Vector3::One() },
        },
        {
            static_cast<ComponentProperty::KeyType>(StaticModelPropertyKeys::IsVisible),
            "isVisible",
            PlainValue<bool> { true },
        },
        {
            static_cast<ComponentProperty::KeyType>(StaticModelPropertyKeys::IsARVisible),
            "isARVisible",
            PlainValue<bool> { true },
        },
        {
            static_cast<ComponentProperty::KeyType>(StaticModelPropertyKeys::ThirdPartyComponentRef),
            "thirdPartyComponentRef",
            PlainValue<std::string> { "" },
            /*.IsScriptable =*/false,
        },
        {
            static_cast<ComponentProperty::KeyType>(StaticModelPropertyKeys::IsShadowCaster),
            "isShadowCaster",
            PlainValue<bool> { true },
        },
        {
            static_cast<ComponentProperty::KeyType>(StaticModelPropertyKeys::MaterialOverrides),
            "materialOverrides",
            PlainValue<std::unordered_map<std::string, std::string>> {},
        },
        {
            static_cast<ComponentProperty::KeyType>(StaticModelPropertyKeys::IsVirtualVisible),
            "isVirtualVisible",
            PlainValue<bool> { true },
        },
        {
            static_cast<ComponentProperty::KeyType>(StaticModelPropertyKeys::ShowAsHoldoutInAR),
            "showAsHoldoutInAR",
            PlainValue<bool> { false },
        },
        {
            static_cast<ComponentProperty::KeyType>(StaticModelPropertyKeys::ShowAsHoldoutInVirtual),
            "showAsHoldoutInVirtual",
            PlainValue<bool> { false },
        },
    },
};

const ComponentSchema& StaticModelSpaceComponent::GetSchema() { return Schema; }

StaticModelSpaceComponent::StaticModelSpaceComponent(csp::common::LogSystem* LogSystem, SpaceEntity* Parent)
    : StaticModelSpaceComponent(Schema, LogSystem, Parent)
{
}

std::unique_ptr<StaticModelSpaceComponent> StaticModelSpaceComponent::TryMake(
    const ComponentSchema& InSchema, csp::common::LogSystem* LogSystem, SpaceEntity* Parent)
{
    if (!IsCompatible(StaticModelSpaceComponent::GetSchema(), InSchema))
    {
        return nullptr;
    }

    return std::unique_ptr<StaticModelSpaceComponent>(new StaticModelSpaceComponent(InSchema, LogSystem, Parent));
}

StaticModelSpaceComponent::StaticModelSpaceComponent(const ComponentSchema& InSchema, csp::common::LogSystem* LogSystem, SpaceEntity* Parent)
    : ComponentBase(InSchema, LogSystem, Parent)
{
    SetScriptInterface(new StaticModelSpaceComponentScriptInterface(this));
}

/* IExternalResourceComponent */

const csp::common::String& StaticModelSpaceComponent::GetExternalResourceAssetId() const
{
    return GetStringProperty(static_cast<uint32_t>(StaticModelPropertyKeys::ExternalResourceAssetId));
}

void StaticModelSpaceComponent::SetExternalResourceAssetId(const csp::common::String& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(StaticModelPropertyKeys::ExternalResourceAssetId), Value);
}

const csp::common::String& StaticModelSpaceComponent::GetExternalResourceAssetCollectionId() const
{
    return GetStringProperty(static_cast<uint32_t>(StaticModelPropertyKeys::ExternalResourceAssetCollectionId));
}

void StaticModelSpaceComponent::SetExternalResourceAssetCollectionId(const csp::common::String& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(StaticModelPropertyKeys::ExternalResourceAssetCollectionId), Value);
}

csp::common::Map<csp::common::String, csp::common::String> StaticModelSpaceComponent::GetMaterialOverrides() const
{
    // Convert replicated values map to string values
    common::Map<common::String, common::ReplicatedValue> ReplicatedOverrides
        = GetStringMapProperty(static_cast<uint32_t>(StaticModelPropertyKeys::MaterialOverrides));

    csp::common::Map<csp::common::String, csp::common::String> Overrides;

    std::unique_ptr<common::Array<common::String>> Keys(const_cast<common::Array<common::String>*>(ReplicatedOverrides.Keys()));

    for (size_t i = 0; i < Keys->Size(); ++i)
    {
        const auto& CurrentKey = (*Keys)[i];
        Overrides[CurrentKey] = ReplicatedOverrides[CurrentKey].GetString();
    }

    return Overrides;
}

void StaticModelSpaceComponent::AddMaterialOverride(const csp::common::String& ModelPath, const csp::common::String& MaterialId)
{
    common::Map<common::String, common::ReplicatedValue> ReplicatedOverrides
        = GetStringMapProperty(static_cast<uint32_t>(StaticModelPropertyKeys::MaterialOverrides));

    ReplicatedOverrides[ModelPath] = MaterialId;

    SetPropertyDirect(static_cast<uint32_t>(StaticModelPropertyKeys::MaterialOverrides), ReplicatedOverrides);
}

void StaticModelSpaceComponent::RemoveMaterialOverride(const csp::common::String& ModelPath)
{
    auto ReplicatedOverrides = GetStringMapProperty(static_cast<uint32_t>(StaticModelPropertyKeys::MaterialOverrides));
    ReplicatedOverrides.Remove(ModelPath);

    SetPropertyDirect(static_cast<uint32_t>(StaticModelPropertyKeys::MaterialOverrides), ReplicatedOverrides);
}

/* ITransformComponent */

const csp::common::Vector3& StaticModelSpaceComponent::GetPosition() const
{
    return GetVector3Property(static_cast<uint32_t>(StaticModelPropertyKeys::Position));
}

void StaticModelSpaceComponent::SetPosition(const csp::common::Vector3& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(StaticModelPropertyKeys::Position), Value);
}

const csp::common::Vector4& StaticModelSpaceComponent::GetRotation() const
{
    return GetVector4Property(static_cast<uint32_t>(StaticModelPropertyKeys::Rotation));
}

void StaticModelSpaceComponent::SetRotation(const csp::common::Vector4& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(StaticModelPropertyKeys::Rotation), Value);
}

const csp::common::Vector3& StaticModelSpaceComponent::GetScale() const
{
    return GetVector3Property(static_cast<uint32_t>(StaticModelPropertyKeys::Scale));
}

void StaticModelSpaceComponent::SetScale(const csp::common::Vector3& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(StaticModelPropertyKeys::Scale), Value);
}

SpaceTransform StaticModelSpaceComponent::GetTransform() const
{
    SpaceTransform Transform;
    Transform.Position = GetPosition();
    Transform.Rotation = GetRotation();
    Transform.Scale = GetScale();

    return Transform;
}

void StaticModelSpaceComponent::SetTransform(const SpaceTransform& InValue)
{
    SetPosition(InValue.Position);
    SetRotation(InValue.Rotation);
    SetScale(InValue.Scale);
}

/* IVisibleComponent */

bool StaticModelSpaceComponent::GetIsVisible() const { return GetBooleanProperty(static_cast<uint32_t>(StaticModelPropertyKeys::IsVisible)); }

void StaticModelSpaceComponent::SetIsVisible(bool InValue) { SetPropertyDirect(static_cast<uint32_t>(StaticModelPropertyKeys::IsVisible), InValue); }

bool StaticModelSpaceComponent::GetIsARVisible() const { return GetBooleanProperty(static_cast<uint32_t>(StaticModelPropertyKeys::IsARVisible)); }

void StaticModelSpaceComponent::SetIsARVisible(bool InValue)
{
    SetPropertyDirect(static_cast<uint32_t>(StaticModelPropertyKeys::IsARVisible), InValue);
}

bool StaticModelSpaceComponent::GetIsVirtualVisible() const
{
    return GetBooleanProperty(static_cast<uint32_t>(StaticModelPropertyKeys::IsVirtualVisible));
}

void StaticModelSpaceComponent::SetIsVirtualVisible(bool InValue)
{
    SetPropertyDirect(static_cast<uint32_t>(StaticModelPropertyKeys::IsVirtualVisible), InValue);
}

const csp::common::String& StaticModelSpaceComponent::GetThirdPartyComponentRef() const
{
    return GetStringProperty(static_cast<uint32_t>(StaticModelPropertyKeys::ThirdPartyComponentRef));
}

void StaticModelSpaceComponent::SetThirdPartyComponentRef(const csp::common::String& InValue)
{
    SetPropertyDirect(static_cast<uint32_t>(StaticModelPropertyKeys::ThirdPartyComponentRef), InValue);
}

bool StaticModelSpaceComponent::GetIsShadowCaster() const
{
    return GetBooleanProperty(static_cast<uint32_t>(StaticModelPropertyKeys::IsShadowCaster));
}

void StaticModelSpaceComponent::SetIsShadowCaster(bool Value)
{
    SetPropertyDirect(static_cast<uint32_t>(StaticModelPropertyKeys::IsShadowCaster), Value);
}

/* IRenderBehaviourComponent */

bool StaticModelSpaceComponent::GetShowAsHoldoutInAR() const
{
    return GetBooleanProperty(static_cast<uint32_t>(StaticModelPropertyKeys::ShowAsHoldoutInAR));
}

void StaticModelSpaceComponent::SetShowAsHoldoutInAR(bool InValue)
{
    SetPropertyDirect(static_cast<uint32_t>(StaticModelPropertyKeys::ShowAsHoldoutInAR), InValue);
}

bool StaticModelSpaceComponent::GetShowAsHoldoutInVirtual() const
{
    return GetBooleanProperty(static_cast<uint32_t>(StaticModelPropertyKeys::ShowAsHoldoutInVirtual));
}

void StaticModelSpaceComponent::SetShowAsHoldoutInVirtual(bool InValue)
{
    SetPropertyDirect(static_cast<uint32_t>(StaticModelPropertyKeys::ShowAsHoldoutInVirtual), InValue);
}

} // namespace csp::multiplayer
