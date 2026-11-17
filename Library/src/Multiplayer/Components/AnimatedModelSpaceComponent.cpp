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

#include "CSP/Multiplayer/Components/AnimatedModelSpaceComponent.h"
#include "Multiplayer/ComponentSchema.h"
#include "Multiplayer/Script/ComponentBinding/AnimatedModelSpaceComponentScriptInterface.h"

#include <memory>

namespace csp::multiplayer
{

using namespace schema;

const auto Schema = ComponentSchema {
    static_cast<ComponentSchema::TypeIdType>(ComponentType::AnimatedModel),
    "AnimatedModel",
    csp::common::Array<ComponentProperty> {
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::ExternalResourceAssetId),
            "externalResourceAssetId",
            PlainValue<std::string> { "" },
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::ExternalResourceAssetCollectionId),
            "externalResourceAssetCollectionId",
            PlainValue<std::string> { "" },
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::Position),
            "position",
            PlainValue<csp::common::Vector3> { csp::common::Vector3 { 0, 0, 0 } },
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::Rotation),
            "rotation",
            PlainValue<csp::common::Vector4> { csp::common::Vector4 { 0, 0, 0, 1 } },
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::Scale),
            "scale",
            PlainValue<csp::common::Vector3> { csp::common::Vector3 { 1, 1, 1 } },
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::IsLoopPlayback),
            "isLoopPlayback",
            PlainValue<bool> { false },
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::IsPlaying),
            "isPlaying",
            PlainValue<bool> { false },
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::IsVisible),
            "isVisible",
            PlainValue<bool> { true },
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::AnimationIndex),
            "animationIndex",
            PlainValue<int64_t> { static_cast<int64_t>(-1) },
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::IsARVisible),
            "isARVisible",
            PlainValue<bool> { true },
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::ThirdPartyComponentRef),
            "thirdPartyComponentRef",
            PlainValue<std::string> { "" },
            /*.IsScriptable =*/false,
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::IsShadowCaster),
            "isShadowCaster",
            PlainValue<bool> { true },
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::MaterialOverrides),
            "materialOverrides",
            PlainValue<std::unordered_map<std::string, std::string>> {},
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::IsVirtualVisible),
            "isVirtualVisible",
            PlainValue<bool> { true },
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::ShowAsHoldoutInAR),
            "showAsHoldoutInAR",
            PlainValue<bool> { false },
        },
        {
            static_cast<ComponentProperty::KeyType>(AnimatedModelPropertyKeys::ShowAsHoldoutInVirtual),
            "showAsHoldoutInVirtual",
            PlainValue<bool> { false },
        },
    },
};

const ComponentSchema& AnimatedModelSpaceComponent::GetSchema() { return Schema; }

AnimatedModelSpaceComponent::AnimatedModelSpaceComponent(csp::common::LogSystem* LogSystem, SpaceEntity* Parent)
    : AnimatedModelSpaceComponent(Schema, LogSystem, Parent)
{
}

std::unique_ptr<AnimatedModelSpaceComponent> AnimatedModelSpaceComponent::TryMake(
    const ComponentSchema& InSchema, csp::common::LogSystem* LogSystem, SpaceEntity* Parent)
{
    if (!IsCompatible(AnimatedModelSpaceComponent::GetSchema(), InSchema))
    {
        return nullptr;
    }

    return std::unique_ptr<AnimatedModelSpaceComponent>(new AnimatedModelSpaceComponent(InSchema, LogSystem, Parent));
}

AnimatedModelSpaceComponent::AnimatedModelSpaceComponent(const ComponentSchema& InSchema, csp::common::LogSystem* LogSystem, SpaceEntity* Parent)
    : ComponentBase(InSchema, LogSystem, Parent)
{
    SetScriptInterface(new AnimatedModelSpaceComponentScriptInterface(this));
}

/* IExternalResourceComponent */

const csp::common::String& AnimatedModelSpaceComponent::GetExternalResourceAssetId() const
{
    return GetStringProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::ExternalResourceAssetId));
}

void AnimatedModelSpaceComponent::SetExternalResourceAssetId(const csp::common::String& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::ExternalResourceAssetId), Value);
}

const csp::common::String& AnimatedModelSpaceComponent::GetExternalResourceAssetCollectionId() const
{
    return GetStringProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::ExternalResourceAssetCollectionId));
}

void AnimatedModelSpaceComponent::SetExternalResourceAssetCollectionId(const csp::common::String& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::ExternalResourceAssetCollectionId), Value);
}

/* ITransformComponent */

const csp::common::Vector3& AnimatedModelSpaceComponent::GetPosition() const
{
    return GetVector3Property(static_cast<uint32_t>(AnimatedModelPropertyKeys::Position));
}

void AnimatedModelSpaceComponent::SetPosition(const csp::common::Vector3& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::Position), Value);
}

const csp::common::Vector4& AnimatedModelSpaceComponent::GetRotation() const
{
    return GetVector4Property(static_cast<uint32_t>(AnimatedModelPropertyKeys::Rotation));
}

void AnimatedModelSpaceComponent::SetRotation(const csp::common::Vector4& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::Rotation), Value);
}

const csp::common::Vector3& AnimatedModelSpaceComponent::GetScale() const
{
    return GetVector3Property(static_cast<uint32_t>(AnimatedModelPropertyKeys::Scale));
}

void AnimatedModelSpaceComponent::SetScale(const csp::common::Vector3& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::Scale), Value);
}

SpaceTransform AnimatedModelSpaceComponent::GetTransform() const
{
    SpaceTransform Transform;
    Transform.Position = GetPosition();
    Transform.Rotation = GetRotation();
    Transform.Scale = GetScale();

    return Transform;
}

void AnimatedModelSpaceComponent::SetTransform(const SpaceTransform& InValue)
{
    SetPosition(InValue.Position);
    SetRotation(InValue.Rotation);
    SetScale(InValue.Scale);
}

bool AnimatedModelSpaceComponent::GetIsLoopPlayback() const
{
    return GetBooleanProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::IsLoopPlayback));
}

void AnimatedModelSpaceComponent::SetIsLoopPlayback(bool Value)
{
    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::IsLoopPlayback), Value);
}

bool AnimatedModelSpaceComponent::GetIsPlaying() const { return GetBooleanProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::IsPlaying)); }

void AnimatedModelSpaceComponent::SetIsPlaying(bool Value) { SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::IsPlaying), Value); }

int64_t AnimatedModelSpaceComponent::GetAnimationIndex() const
{
    return GetIntegerProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::AnimationIndex));
}

void AnimatedModelSpaceComponent::SetAnimationIndex(int64_t Value)
{
    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::AnimationIndex), Value);
}

csp::common::Map<csp::common::String, csp::common::String> AnimatedModelSpaceComponent::GetMaterialOverrides() const
{
    // Convert replicated values map to string values
    common::Map<common::String, common::ReplicatedValue> ReplicatedOverrides
        = GetStringMapProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::MaterialOverrides));

    csp::common::Map<common::String, common::String> Overrides;

    std::unique_ptr<common::Array<common::String>> Keys(const_cast<common::Array<common::String>*>(ReplicatedOverrides.Keys()));

    for (size_t i = 0; i < Keys->Size(); ++i)
    {
        const auto& CurrentKey = (*Keys)[i];
        Overrides[CurrentKey] = ReplicatedOverrides[CurrentKey].GetString();
    }

    return Overrides;
}

void AnimatedModelSpaceComponent::AddMaterialOverride(const csp::common::String& ModelPath, const csp::common::String& MaterialId)
{
    auto ReplicatedOverrides = GetStringMapProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::MaterialOverrides));
    ReplicatedOverrides[ModelPath] = MaterialId;

    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::MaterialOverrides), ReplicatedOverrides);
}

void AnimatedModelSpaceComponent::RemoveMaterialOverride(const csp::common::String& ModelPath)
{
    auto ReplicatedOverrides = GetStringMapProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::MaterialOverrides));
    ReplicatedOverrides.Remove(ModelPath);

    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::MaterialOverrides), ReplicatedOverrides);
}

/* IVisibleComponent */

bool AnimatedModelSpaceComponent::GetIsVisible() const { return GetBooleanProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::IsVisible)); }

void AnimatedModelSpaceComponent::SetIsVisible(bool Value) { SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::IsVisible), Value); }

bool AnimatedModelSpaceComponent::GetIsARVisible() const { return GetBooleanProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::IsARVisible)); }

void AnimatedModelSpaceComponent::SetIsARVisible(bool Value)
{
    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::IsARVisible), Value);
}

bool AnimatedModelSpaceComponent::GetIsVirtualVisible() const
{
    return GetBooleanProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::IsVirtualVisible));
}

void AnimatedModelSpaceComponent::SetIsVirtualVisible(bool Value)
{
    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::IsVirtualVisible), Value);
}

/* IThirdPartyRefComponent */

const csp::common::String& AnimatedModelSpaceComponent::GetThirdPartyComponentRef() const
{
    return GetStringProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::ThirdPartyComponentRef));
}

void AnimatedModelSpaceComponent::SetThirdPartyComponentRef(const csp::common::String& InValue)
{
    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::ThirdPartyComponentRef), InValue);
}

/* IShadowCasterComponent */

bool AnimatedModelSpaceComponent::GetIsShadowCaster() const
{
    return GetBooleanProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::IsShadowCaster));
}

void AnimatedModelSpaceComponent::SetIsShadowCaster(bool Value)
{
    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::IsShadowCaster), Value);
}

/* IRenderBehaviourComponent */

bool AnimatedModelSpaceComponent::GetShowAsHoldoutInAR() const
{
    return GetBooleanProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::ShowAsHoldoutInAR));
}

void AnimatedModelSpaceComponent::SetShowAsHoldoutInAR(bool Value)
{
    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::ShowAsHoldoutInAR), Value);
}

bool AnimatedModelSpaceComponent::GetShowAsHoldoutInVirtual() const
{
    return GetBooleanProperty(static_cast<uint32_t>(AnimatedModelPropertyKeys::ShowAsHoldoutInVirtual));
}

void AnimatedModelSpaceComponent::SetShowAsHoldoutInVirtual(bool Value)
{
    SetPropertyDirect(static_cast<uint32_t>(AnimatedModelPropertyKeys::ShowAsHoldoutInVirtual), Value);
}

} // namespace csp::multiplayer
