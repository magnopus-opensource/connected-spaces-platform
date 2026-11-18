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

#include "CSP/Multiplayer/Components/CollisionSpaceComponent.h"
#include "Multiplayer/ComponentSchema.h"

#include "Multiplayer/Script/ComponentBinding/CollisionSpaceComponentScriptInterface.h"

namespace
{

constexpr const float DefaultSphereRadius = 0.5f;
constexpr const float DefaultCapsuleHalfWidth = 0.5f;
constexpr const float DefaultCapsuleHalfHeight = 1.f;

} // namespace

namespace csp::multiplayer
{

using namespace schema;

const auto Schema = ComponentSchema {
    static_cast<ComponentSchema::TypeIdType>(ComponentType::Collision),
    "Collision",
    csp::common::Array<ComponentProperty> {
        {
            static_cast<ComponentProperty::KeyType>(CollisionPropertyKeys::Position),
            "position",
            PlainValue<csp::common::Vector3> { csp::common::Vector3 { 0, 0, 0 } },
        },
        {
            static_cast<ComponentProperty::KeyType>(CollisionPropertyKeys::Rotation),
            "rotation",
            PlainValue<csp::common::Vector4> { csp::common::Vector4 { 0, 0, 0, 1 } },
        },
        {
            static_cast<ComponentProperty::KeyType>(CollisionPropertyKeys::Scale),
            "scale",
            PlainValue<csp::common::Vector3> { csp::common::Vector3 { 1, 1, 1 } },
        },
        {
            static_cast<ComponentProperty::KeyType>(CollisionPropertyKeys::CollisionShape),
            "collisionShape",
            EnumeratedValue<int64_t> {
                static_cast<int64_t>(CollisionShape::Box),
                {
                    SchemaOption<int64_t> { "Box", static_cast<int64_t>(CollisionShape::Box) },
                    SchemaOption<int64_t> { "Mesh", static_cast<int64_t>(CollisionShape::Mesh) },
                    SchemaOption<int64_t> { "Capsule", static_cast<int64_t>(CollisionShape::Capsule) },
                    SchemaOption<int64_t> { "Sphere", static_cast<int64_t>(CollisionShape::Sphere) },
                },
            },
        },
        {
            static_cast<ComponentProperty::KeyType>(CollisionPropertyKeys::CollisionMode),
            "collisionMode",
            EnumeratedValue<int64_t> {
                static_cast<int64_t>(CollisionMode::Collision),
                {
                    SchemaOption<int64_t> { "Collision", static_cast<int64_t>(CollisionMode::Collision) },
                    SchemaOption<int64_t> { "Trigger", static_cast<int64_t>(CollisionMode::Trigger) },
                    SchemaOption<int64_t> { "CollisionDynamic", static_cast<int64_t>(CollisionMode::CollisionDynamic) },
                    SchemaOption<int64_t> { "CollisionKinematic", static_cast<int64_t>(CollisionMode::CollisionKinematic) },
                },
            },
        },
        {
            static_cast<ComponentProperty::KeyType>(CollisionPropertyKeys::CollisionAssetId),
            "collisionAssetId",
            PlainValue<std::string> { "" },
        },
        {
            static_cast<ComponentProperty::KeyType>(CollisionPropertyKeys::AssetCollectionId),
            "assetCollectionId",
            PlainValue<std::string> { "" },
        },
        {
            static_cast<ComponentProperty::KeyType>(CollisionPropertyKeys::ThirdPartyComponentRef),
            "thirdPartyComponentRef",
            PlainValue<std::string> { "" },
            /*.IsScriptable =*/false,
        },
        {
            static_cast<ComponentProperty::KeyType>(CollisionPropertyKeys::IsEnabled),
            "isEnabled",
            PlainValue<bool> { true },
        },
        {
            static_cast<ComponentProperty::KeyType>(CollisionPropertyKeys::Friction),
            "friction",
            PlainValue<float> { 0.5f },
        },
        {
            static_cast<ComponentProperty::KeyType>(CollisionPropertyKeys::Restitution),
            "restitution",
            PlainValue<float> { 0.0f },
        },
        {
            static_cast<ComponentProperty::KeyType>(CollisionPropertyKeys::Mass),
            "mass",
            PlainValue<float> { 1.0f },
        },
    },
    /*.IsScriptable =*/false, // not exposed to scripting historically, so honouring that for now
};

const ComponentSchema& CollisionSpaceComponent::GetSchema() { return Schema; }

CollisionSpaceComponent::CollisionSpaceComponent(csp::common::LogSystem* LogSystem, SpaceEntity* Parent)
    : CollisionSpaceComponent(Schema, LogSystem, Parent)
{
}

std::unique_ptr<CollisionSpaceComponent> CollisionSpaceComponent::TryMake(
    const ComponentSchema& InSchema, csp::common::LogSystem* LogSystem, SpaceEntity* Parent)
{
    if (!IsCompatible(CollisionSpaceComponent::GetSchema(), InSchema))
    {
        return nullptr;
    }

    return std::unique_ptr<CollisionSpaceComponent>(new CollisionSpaceComponent(InSchema, LogSystem, Parent));
}

CollisionSpaceComponent::CollisionSpaceComponent(const ComponentSchema& InSchema, csp::common::LogSystem* LogSystem, SpaceEntity* Parent)
    : ComponentBase(InSchema, LogSystem, Parent)
{
    SetScriptInterface(new CollisionSpaceComponentScriptInterface(this));
}

/* ITransformComponent */

const csp::common::Vector3& CollisionSpaceComponent::GetPosition() const
{
    return GetVector3Property(static_cast<uint32_t>(CollisionPropertyKeys::Position));
}

void CollisionSpaceComponent::SetPosition(const csp::common::Vector3& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(CollisionPropertyKeys::Position), Value);
}

const csp::common::Vector4& CollisionSpaceComponent::GetRotation() const
{
    return GetVector4Property(static_cast<uint32_t>(CollisionPropertyKeys::Rotation));
}

void CollisionSpaceComponent::SetRotation(const csp::common::Vector4& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(CollisionPropertyKeys::Rotation), Value);
}

const csp::common::Vector3& CollisionSpaceComponent::GetScale() const
{
    return GetVector3Property(static_cast<uint32_t>(CollisionPropertyKeys::Scale));
}

void CollisionSpaceComponent::SetScale(const csp::common::Vector3& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(CollisionPropertyKeys::Scale), Value);
}

SpaceTransform CollisionSpaceComponent::GetTransform() const
{
    SpaceTransform Transform;
    Transform.Position = GetPosition();
    Transform.Rotation = GetRotation();
    Transform.Scale = GetScale();

    return Transform;
}

void CollisionSpaceComponent::SetTransform(const SpaceTransform& InValue)
{
    SetPosition(InValue.Position);
    SetRotation(InValue.Rotation);
    SetScale(InValue.Scale);
}

CollisionShape CollisionSpaceComponent::GetCollisionShape() const
{
    return static_cast<CollisionShape>(GetIntegerProperty(static_cast<uint32_t>(CollisionPropertyKeys::CollisionShape)));
}

void CollisionSpaceComponent::SetCollisionShape(CollisionShape collisionShape)
{
    SetPropertyDirect(static_cast<uint32_t>(CollisionPropertyKeys::CollisionShape), static_cast<int64_t>(collisionShape));
}

CollisionMode CollisionSpaceComponent::GetCollisionMode() const
{
    return static_cast<CollisionMode>(GetIntegerProperty(static_cast<uint32_t>(CollisionPropertyKeys::CollisionMode)));
}

void CollisionSpaceComponent::SetCollisionMode(CollisionMode collisionMode)
{
    SetPropertyDirect(static_cast<uint32_t>(CollisionPropertyKeys::CollisionMode), static_cast<int64_t>(collisionMode));
}

const csp::common::String& CollisionSpaceComponent::GetCollisionAssetId() const
{
    return GetStringProperty(static_cast<uint32_t>(CollisionPropertyKeys::CollisionAssetId));
}

void CollisionSpaceComponent::SetCollisionAssetId(const csp::common::String& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(CollisionPropertyKeys::CollisionAssetId), Value);
}

const csp::common::String& CollisionSpaceComponent::GetAssetCollectionId() const
{
    return GetStringProperty(static_cast<uint32_t>(CollisionPropertyKeys::AssetCollectionId));
}

void CollisionSpaceComponent::SetAssetCollectionId(const csp::common::String& Value)
{
    SetPropertyDirect(static_cast<uint32_t>(CollisionPropertyKeys::AssetCollectionId), Value);
}

float CollisionSpaceComponent::GetFriction() const
{
    return GetFloatProperty(static_cast<uint32_t>(CollisionPropertyKeys::Friction));
}

void CollisionSpaceComponent::SetFriction(float Value)
{
    SetPropertyDirect(static_cast<uint32_t>(CollisionPropertyKeys::Friction), Value);
}

float CollisionSpaceComponent::GetRestitution() const
{
    return GetFloatProperty(static_cast<uint32_t>(CollisionPropertyKeys::Restitution));
}

void CollisionSpaceComponent::SetRestitution(float Value)
{
    SetPropertyDirect(static_cast<uint32_t>(CollisionPropertyKeys::Restitution), Value);
}

float CollisionSpaceComponent::GetMass() const
{
    return GetFloatProperty(static_cast<uint32_t>(CollisionPropertyKeys::Mass));
}

void CollisionSpaceComponent::SetMass(float Value)
{
    SetPropertyDirect(static_cast<uint32_t>(CollisionPropertyKeys::Mass), Value);
}

const csp::common::Vector3 CollisionSpaceComponent::GetUnscaledBoundingBoxMin() { return csp::common::Vector3(-0.5f, -0.5f, -0.5f); }

const csp::common::Vector3 CollisionSpaceComponent::GetUnscaledBoundingBoxMax() { return csp::common::Vector3(0.5f, 0.5f, 0.5f); }

const csp::common::Vector3 CollisionSpaceComponent::GetScaledBoundingBoxMin()
{
    return csp::common::Vector3(-0.5f * GetScale().X, -0.5f * GetScale().Y, -0.5f * GetScale().Z);
}

const csp::common::Vector3 CollisionSpaceComponent::GetScaledBoundingBoxMax()
{
    return csp::common::Vector3(0.5f * GetScale().X, 0.5f * GetScale().Y, 0.5f * GetScale().Z);
}

float CollisionSpaceComponent::GetDefaultSphereRadius() { return DefaultSphereRadius; }

float CollisionSpaceComponent::GetDefaultCapsuleHalfWidth() { return DefaultCapsuleHalfWidth; }

float CollisionSpaceComponent::GetDefaultCapsuleHalfHeight() { return DefaultCapsuleHalfHeight; }

const csp::common::String& CollisionSpaceComponent::GetThirdPartyComponentRef() const
{
    return GetStringProperty(static_cast<uint32_t>(CollisionPropertyKeys::ThirdPartyComponentRef));
}

void CollisionSpaceComponent::SetThirdPartyComponentRef(const csp::common::String& InValue)
{
    SetPropertyDirect(static_cast<uint32_t>(CollisionPropertyKeys::ThirdPartyComponentRef), InValue);
}

bool CollisionSpaceComponent::GetIsEnabled() const { return GetBooleanProperty(static_cast<uint32_t>(CollisionPropertyKeys::IsEnabled)); }

void CollisionSpaceComponent::SetIsEnabled(bool Value) { SetPropertyDirect(static_cast<uint32_t>(CollisionPropertyKeys::IsEnabled), Value); }

} // namespace csp::multiplayer
