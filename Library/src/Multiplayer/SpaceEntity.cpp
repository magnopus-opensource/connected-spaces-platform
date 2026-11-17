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
#include "CSP/Multiplayer/SpaceEntity.h"
#include "CSP/Common/Interfaces/IRealtimeEngine.h"
#include "CSP/Common/StringFormat.h"
#include "CSP/Common/Systems/Log/LogSystem.h"
#include "CSP/Common/fmt_Formatters.h"
#include "CSP/Multiplayer/Components/AIChatbotComponent.h"
#include "CSP/Multiplayer/Components/AnimatedModelSpaceComponent.h"
#include "CSP/Multiplayer/Components/AttachmentSpaceComponent.h"
#include "CSP/Multiplayer/Components/AudioSpaceComponent.h"
#include "CSP/Multiplayer/Components/AvatarSpaceComponent.h"
#include "CSP/Multiplayer/Components/ButtonSpaceComponent.h"
#include "CSP/Multiplayer/Components/CinematicCameraSpaceComponent.h"
#include "CSP/Multiplayer/Components/CollisionSpaceComponent.h"
#include "CSP/Multiplayer/Components/CodeSpaceComponent.h"
#include "CSP/Multiplayer/Components/ConversationSpaceComponent.h"
#include "CSP/Multiplayer/Components/CustomSpaceComponent.h"
#include "CSP/Multiplayer/Components/ECommerceSpaceComponent.h"
#include "CSP/Multiplayer/Components/ExternalLinkSpaceComponent.h"
#include "CSP/Multiplayer/Components/FiducialMarkerSpaceComponent.h"
#include "CSP/Multiplayer/Components/FogSpaceComponent.h"
#include "CSP/Multiplayer/Components/GaussianSplatSpaceComponent.h"
#include "CSP/Multiplayer/Components/HotspotSpaceComponent.h"
#include "CSP/Multiplayer/Components/ImageSpaceComponent.h"
#include "CSP/Multiplayer/Components/LightSpaceComponent.h"
#include "CSP/Multiplayer/Components/PortalSpaceComponent.h"
#include "CSP/Multiplayer/Components/ReflectionSpaceComponent.h"
#include "CSP/Multiplayer/Components/ScreenSharingSpaceComponent.h"
#include "CSP/Multiplayer/Components/ScriptSpaceComponent.h"
#include "CSP/Multiplayer/Components/SplineSpaceComponent.h"
#include "CSP/Multiplayer/Components/StaticModelSpaceComponent.h"
#include "CSP/Multiplayer/Components/TextSpaceComponent.h"
#include "CSP/Multiplayer/Components/VideoPlayerSpaceComponent.h"
#include "CSP/Multiplayer/MultiPlayerConnection.h"
#include "CSP/Multiplayer/OfflineRealtimeEngine.h"
#include "CSP/Multiplayer/OnlineRealtimeEngine.h"
#include "CSP/Multiplayer/Script/EntityScript.h"
#include "Multiplayer/ComponentSchemaRegistry.h"
#include "Multiplayer/MCS/MCSTypes.h"
#include "Multiplayer/MCSComponentPacker.h"
#include "Multiplayer/PatchUtils.h"
#include "Multiplayer/RealtimeEngineUtils.h"
#include "Multiplayer/Script/EntityScriptBinding.h"
#include "Multiplayer/Script/EntityScriptInterface.h"
#include "Multiplayer/SpaceEntityKeys.h"
#include "Multiplayer/SpaceEntityStatePatcher.h"
#include "RealtimeEngineUtils.h"
#include "signalrclient/signalr_value.h"

#include <chrono>
#include <glm/gtc/quaternion.hpp>
#include <set>
#include <thread>

using namespace std::chrono;

// Queue pending script property updates
// #define CSP_ENTITY_SCRIPT_UPDATE_DEFERRED

namespace csp::multiplayer
{
namespace
{
csp::common::String CanonicalizeTag(const csp::common::String& InTag)
{
    return InTag.Trim().ToLower();
}

csp::common::Map<csp::common::String, csp::common::ReplicatedValue> BuildTagMap(const csp::common::Array<csp::common::String>& InTags)
{
    csp::common::Map<csp::common::String, csp::common::ReplicatedValue> TagMap;
    for (size_t Index = 0; Index < InTags.Size(); ++Index)
    {
        const csp::common::String CanonicalTag = CanonicalizeTag(InTags[Index]);
        if (!CanonicalTag.IsEmpty())
        {
            TagMap[CanonicalTag] = csp::common::ReplicatedValue(true);
        }
    }
    return TagMap;
}

csp::common::Array<csp::common::String> BuildTagArray(const csp::common::Map<csp::common::String, csp::common::ReplicatedValue>& TagMap)
{
    const auto* Keys = TagMap.Keys();
    std::set<csp::common::String> SortedTags;
    for (size_t Index = 0; Index < Keys->Size(); ++Index)
    {
        SortedTags.insert(Keys->operator[](Index));
    }
    delete Keys;

    csp::common::Array<csp::common::String> Tags(SortedTags.size());
    size_t Index = 0;
    for (const auto& Tag : SortedTags)
    {
        Tags[Index++] = Tag;
    }
    return Tags;
}
}

using namespace schema;

glm::mat4 computeParentMat4(const SpaceTransform& ParentSpaceTransform)
{
    glm::mat4 ParentTranslate = glm::translate(
        glm::mat4(1.0f), glm::vec3(ParentSpaceTransform.Position.X, ParentSpaceTransform.Position.Y, ParentSpaceTransform.Position.Z));
    glm::quat ParentOrientation { ParentSpaceTransform.Rotation.W, ParentSpaceTransform.Rotation.X, ParentSpaceTransform.Rotation.Y,
        ParentSpaceTransform.Rotation.Z };

    glm::mat4 ParentRotation(ParentOrientation);
    glm::mat4 ParentScale
        = glm::scale(glm::mat4(1.0f), glm::vec3(ParentSpaceTransform.Scale.X, ParentSpaceTransform.Scale.Y, ParentSpaceTransform.Scale.Z));
    glm::mat4 ParentTransform = ParentTranslate * ParentRotation * ParentScale;
    return ParentTransform;
}

inline uint32_t CheckedUInt64ToUint32(uint64_t Value)
{
    assert(Value <= UINT32_MAX);
    uint32_t ValueAsUInt32 = static_cast<uint32_t>(Value);
    return ValueAsUInt32;
}

SpaceEntity::SpaceEntity()
    : EntitySystem(nullptr)
    , Type(SpaceEntityType::Avatar)
    , Id(0)
    , IsTransferable(true)
    , IsPersistent(true)
    , IsOwnedByLocalClient(false)
    , OwnerId(0)
    , ParentId(nullptr)
    , Transform { { 0, 0, 0 }, { 0, 0, 0, 1 }, { 1, 1, 1 } }
    , ThirdPartyRef("")
    , Tags()
    , SelectedId(0)
    , Parent(nullptr)
    , EntityLock(LockType::None)
    , NextComponentId(COMPONENT_KEY_START_COMPONENTS)
    , Script(this, nullptr, nullptr, nullptr)
    , ScriptInterface(std::make_unique<EntityScriptInterface>(this))
    , LogSystem(nullptr)
    , StatePatcher(nullptr)
{
}

SpaceEntity::SpaceEntity(csp::common::IRealtimeEngine* InEntitySystem, csp::common::IJSScriptRunner& ScriptRunner, csp::common::LogSystem* LogSystem)
    : EntitySystem(InEntitySystem)
    , Type(SpaceEntityType::Avatar)
    , Id(0)
    , IsTransferable(true)
    , IsPersistent(true)
    , IsOwnedByLocalClient(false)
    , OwnerId(0)
    , ParentId(nullptr)
    , Transform { { 0, 0, 0 }, { 0, 0, 0, 1 }, { 1, 1, 1 } }
    , ThirdPartyRef("")
    , Tags()
    , SelectedId(0)
    , Parent(nullptr)
    , EntityLock(LockType::None)
    , NextComponentId(COMPONENT_KEY_START_COMPONENTS)
    , Script(this, InEntitySystem, &ScriptRunner, LogSystem)
    , ScriptInterface(std::make_unique<EntityScriptInterface>(this))
    , LogSystem(LogSystem)
    , StatePatcher(nullptr)
{
    if (EntitySystem == nullptr)
    {
        if (LogSystem)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Warning, "Constructing a SpaceEntity with a null EntitySystem. This is generally inadvisable");
        }
    }
    else
    {
        // This is how we branch between doing deferred patch logic or just direct sets. The engine tells us if it uses a patch model or not, by
        // either returning a patcher, or not.
        StatePatcher = std::unique_ptr<SpaceEntityStatePatcher>(EntitySystem->MakeStatePatcher(*this));

        if (StatePatcher)
        {
            StatePatcher->RegisterProperties(CreateReplicatedProperties());
        }
    }
}

SpaceEntity::SpaceEntity(csp::common::IRealtimeEngine* EntitySystem, const ComponentSchemaRegistry& Registry,
    csp::common::IJSScriptRunner& ScriptRunner, csp::common::LogSystem* LogSystem, SpaceEntityType Type, uint64_t Id, const csp::common::String& Name,
    const csp::multiplayer::SpaceTransform& Transform, uint64_t OwnerId, csp::common::Optional<uint64_t> ParentId, bool IsTransferable,
    bool IsPersistent, bool IsLocal)
    : SpaceEntity(EntitySystem, ScriptRunner, LogSystem)
{
    this->SchemaRegistry = &Registry;
    this->Id = Id;
    this->Type = Type;
    this->Name = Name;
    this->Transform = Transform;
    this->OwnerId = OwnerId;
    this->IsTransferable = IsTransferable;
    this->IsPersistent = IsPersistent;
    this->IsOwnedByLocalClient = IsLocal;
    this->ParentId = ParentId;
}

SpaceEntity::~SpaceEntity() { }

uint64_t SpaceEntity::GetId() const { return Id; }

uint64_t SpaceEntity::GetOwnerId() const { return OwnerId; }

const csp::common::String& SpaceEntity::GetName() const { return Name; }

bool SpaceEntity::SetName(const csp::common::String& Value)
{
    return SetProperty(*this, Name, Value, SpaceEntityComponentKey::Name, UPDATE_FLAGS_NAME, LogSystem);
}

const SpaceTransform& SpaceEntity::GetTransform() const { return Transform; }

SpaceTransform SpaceEntity::GetGlobalTransform() const
{
    if (Parent != nullptr)
    {
        SpaceTransform GlobalTransform;
        GlobalTransform.Position = GetGlobalPosition();
        GlobalTransform.Rotation = GetGlobalRotation();
        GlobalTransform.Scale = GetGlobalScale();
        return GlobalTransform;
    }
    return Transform;
}

const csp::common::Vector3& SpaceEntity::GetPosition() const { return Transform.Position; }

csp::common::Vector3 SpaceEntity::GetGlobalPosition() const
{
    if (Parent != nullptr)
    {
        glm::mat4 ParentTransform = computeParentMat4(Parent->GetGlobalTransform());

        glm::vec3 GlobalEntityPosition = ParentTransform * glm::vec4(Transform.Position.X, Transform.Position.Y, Transform.Position.Z, 1.0f);

        return { GlobalEntityPosition.x, GlobalEntityPosition.y, GlobalEntityPosition.z };
    }
    else
        return Transform.Position;
}

bool SpaceEntity::SetPosition(const csp::common::Vector3& Value)
{
    return SetProperty(*this, Transform.Position, Value, SpaceEntityComponentKey::Position, UPDATE_FLAGS_POSITION, LogSystem);
}

const csp::common::Vector4& SpaceEntity::GetRotation() const { return Transform.Rotation; }

csp::common::Vector4 SpaceEntity::GetGlobalRotation() const
{
    if (Parent != nullptr)
    {
        csp::common::Vector4 GlobalRotation = Parent->GetGlobalRotation();
        glm::quat Orientation { Transform.Rotation.W, Transform.Rotation.X, Transform.Rotation.Y, Transform.Rotation.Z };
        glm::quat GlobalOrientation(GlobalRotation.W, GlobalRotation.X, GlobalRotation.Y, GlobalRotation.Z);

        glm::quat FinalOrientation = GlobalOrientation * Orientation;
        return csp::common::Vector4 { FinalOrientation.x, FinalOrientation.y, FinalOrientation.z, FinalOrientation.w };
    }
    else
        return Transform.Rotation;
}

bool SpaceEntity::SetRotation(const csp::common::Vector4& Value)
{
    return SetProperty(*this, Transform.Rotation, Value, SpaceEntityComponentKey::Rotation, UPDATE_FLAGS_ROTATION, LogSystem);
}

const csp::common::Vector3& SpaceEntity::GetScale() const { return Transform.Scale; }

csp::common::Vector3 SpaceEntity::GetGlobalScale() const
{
    if (Parent != nullptr)
        return Parent->GetGlobalScale() * Transform.Scale;
    return Transform.Scale;
}

bool SpaceEntity::SetScale(const csp::common::Vector3& Value)
{
    return SetProperty(*this, Transform.Scale, Value, SpaceEntityComponentKey::Scale, UPDATE_FLAGS_SCALE, LogSystem);
}

bool SpaceEntity::GetIsTransient() const { return !IsPersistent; }

const csp::common::String& SpaceEntity::GetThirdPartyRef() const { return ThirdPartyRef; }

bool SpaceEntity::SetThirdPartyRef(const csp::common::String& InThirdPartyRef)
{
    return SetProperty(*this, ThirdPartyRef, InThirdPartyRef, SpaceEntityComponentKey::ThirdPartyRef, UPDATE_FLAGS_THIRD_PARTY_REF, LogSystem);
}

csp::common::Array<csp::common::String> SpaceEntity::GetTags() const { return BuildTagArray(Tags); }

bool SpaceEntity::SetTags(const csp::common::Array<csp::common::String>& InTags)
{
    const auto CanonicalTags = BuildTagMap(InTags);
    return SetProperty(*this, Tags, CanonicalTags, SpaceEntityComponentKey::Tags, UPDATE_FLAGS_TAGS, LogSystem);
}

bool SpaceEntity::HasTag(const csp::common::String& InTag) const
{
    const csp::common::String CanonicalTag = CanonicalizeTag(InTag);
    return !CanonicalTag.IsEmpty() && Tags.HasKey(CanonicalTag);
}

bool SpaceEntity::AddTag(const csp::common::String& InTag)
{
    const csp::common::String CanonicalTag = CanonicalizeTag(InTag);
    if (CanonicalTag.IsEmpty())
    {
        return false;
    }

    auto UpdatedTags = Tags;
    UpdatedTags[CanonicalTag] = csp::common::ReplicatedValue(true);
    return SetProperty(*this, Tags, UpdatedTags, SpaceEntityComponentKey::Tags, UPDATE_FLAGS_TAGS, LogSystem);
}

bool SpaceEntity::RemoveTag(const csp::common::String& InTag)
{
    const csp::common::String CanonicalTag = CanonicalizeTag(InTag);
    if (CanonicalTag.IsEmpty() || !Tags.HasKey(CanonicalTag))
    {
        return false;
    }

    auto UpdatedTags = Tags;
    UpdatedTags.Remove(CanonicalTag);
    return SetProperty(*this, Tags, UpdatedTags, SpaceEntityComponentKey::Tags, UPDATE_FLAGS_TAGS, LogSystem);
}

SpaceEntityType SpaceEntity::GetEntityType() const { return Type; }

void SpaceEntity::SetParentId(uint64_t InParentId)
{
    // No lock, parents may always be changed. (Seems odd)
    return StatePatcher != nullptr ? StatePatcher->SetNewParentId(InParentId) : SetParentIdDirect(InParentId, true);
}

void SpaceEntity::RemoveParentEntity()
{
    if (ParentId.HasValue())
    {
        // Need to send a full optional containing an empty optional to mean "There's a new ID, but it's to no-parent"
        StatePatcher != nullptr ? StatePatcher->SetNewParentId(csp::common::Optional<uint64_t> { csp::common::Optional<uint64_t> {} })
                                : SetParentIdDirect({}, true);
    }
}

csp::common::Optional<uint64_t> SpaceEntity::GetParentId() const { return ParentId; }

bool SpaceEntity::GetIsTransferable() const { return IsTransferable; }

bool SpaceEntity::GetIsPersistent() const { return IsPersistent; }

bool SpaceEntity::IsLocal() const { return IsOwnedByLocalClient; }

void SpaceEntity::SetLocal(bool InIsLocal)
{
    if (IsOwnedByLocalClient == InIsLocal)
    {
        return;
    }

    if (InIsLocal && LogSystem != nullptr)
    {
        LogSystem->LogMsg(csp::common::LogLevel::Warning,
            "SetLocal(true) on an existing replicated entity may suppress outbound patches and cause client divergence.");
    }

    IsOwnedByLocalClient = InIsLocal;
}

SpaceEntity* SpaceEntity::GetParentEntity() const { return Parent; }

void SpaceEntity::CreateChildEntity(const csp::common::String& InName, const SpaceTransform& InSpaceTransform, EntityCreatedCallback Callback)
{
    EntitySystem->CreateEntity(InName, InSpaceTransform, GetId(), Callback);
}

void SpaceEntity::CreateLocalChildEntity(const csp::common::String& InName, const SpaceTransform& InSpaceTransform, EntityCreatedCallback Callback)
{
    if (EntitySystem == nullptr)
    {
        Callback(nullptr);
        return;
    }

    if (EntitySystem->GetRealtimeEngineType() == csp::common::RealtimeEngineType::Online)
    {
        static_cast<csp::multiplayer::OnlineRealtimeEngine*>(EntitySystem)->CreateLocalEntity(InName, InSpaceTransform, GetId(), Callback);
        return;
    }

    EntitySystem->CreateEntity(InName, InSpaceTransform, GetId(), Callback);
}

const csp::common::List<SpaceEntity*>* SpaceEntity::GetChildEntities() const { return &ChildEntities; }

void SpaceEntity::Destroy(CallbackHandler Callback)
{
    if (EntitySystem)
    {
        EntitySystem->DestroyEntity(this, Callback);
    }
}

void SpaceEntity::SetUpdateCallback(UpdateCallback Callback) { EntityUpdateCallback = Callback; }

void SpaceEntity::SetDestroyCallback(DestroyCallback Callback) { EntityDestroyCallback = Callback; }

void SpaceEntity::SetPatchSentCallback(CallbackHandler Callback)
{
    if (StatePatcher == nullptr)
    {
        if (LogSystem)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Warning,
                "Attempting to register a patch callback to a SpaceEntity without a StatePatcher. This is an operation that should only be performed "
                "in an online context. Taking no action.");
        }
        return;
    }

    StatePatcher->SetPatchSentCallback(Callback);
}

const csp::common::Map<uint16_t, ComponentBase*>* SpaceEntity::GetComponents() const { return &Components; }

ComponentBase* SpaceEntity::GetComponent(uint16_t Key)
{
    std::scoped_lock ScopedComponentsLock { ComponentsLock };
    if (Components.HasKey(Key))
    {
        return Components[Key];
    }
    else
    {
        return nullptr;
    }
}

ComponentBase* SpaceEntity::AddComponent(ComponentType AddType) { return AddComponentByTypeId(static_cast<uint64_t>(AddType)); }

ComponentBase* SpaceEntity::AddComponentByTypeId(uint64_t TypeId)
{
    // Ensure we can modify the entity. The criteria for this can be found on the specific RealtimeEngine::IsEntityModifiable overloads.
    ModifiableStatus Modifiable = IsModifiable();
    if (Modifiable != ModifiableStatus::Modifiable)
    {
        if (LogSystem != nullptr)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Warning,
                fmt::format("Failed to add component: {0}, skipping update. Entity name: {1}",
                    RealtimeEngineUtils::ModifiableStatusToString(Modifiable), GetName())
                    .c_str());
        }

        return nullptr;
    }

    std::scoped_lock ScopedComponentsLock { ComponentsLock };

    // Only allow one script component
    if (ToComponentType(TypeId) == ComponentType::ScriptData)
    {
        ComponentBase* ScriptComponent = FindFirstComponentOfType(ComponentType::ScriptData);

        if (ScriptComponent)
        {
            if (LogSystem != nullptr)
            {
                LogSystem->LogMsg(csp::common::LogLevel::Warning, "AddComponent: Script Component already exists on this entity.");
            }

            // Return the existing script component
            return ScriptComponent;
        }
    }

    auto ComponentId = GenerateComponentId();
    auto* Component = InstantiateComponent(ComponentId, TypeId);

    // If Component is null, component has not been instantiated, so is skipped.
    // This has historically been the case if a new Component type/class is added in a new version of the library,
    // and an older client receives it. With dynamic schema-based components, this is more likely to happen.
    if (Component != nullptr)
    {
        // Either add the component to the patch, or just directly insert it.
        StatePatcher != nullptr
            ? StatePatcher->SetDirtyComponent(ComponentId, SpaceEntityStatePatcher::DirtyComponent { Component, ComponentUpdateType::Add })
            : AddComponentDirect(ComponentId, Component, true);

        Component->OnCreated();
    }

    return Component;
}

bool SpaceEntity::UpdateComponent(ComponentBase* Component)
{
    // You'd think there would be an IsModifiable check here, but component property updates are notification only as far as SpaceEntity is concerned,
    // as the data is set directly on components. This is done in ComponentBase.h instead. Seems confused and inconsistent to me.

    return StatePatcher != nullptr
        ? StatePatcher->SetDirtyComponent(Component->GetId(), SpaceEntityStatePatcher::DirtyComponent { Component, ComponentUpdateType::Update })
        : UpdateComponentDirect(Component->GetId(), Component, true);
}

bool SpaceEntity::RemoveComponent(uint16_t Key)
{
    // Ensure we can modify the entity. The criteria for this can be found on the specific RealtimeEngine::IsEntityModifiable overloads.
    ModifiableStatus Modifiable = IsModifiable();
    if (Modifiable != ModifiableStatus::Modifiable)
    {
        if (LogSystem != nullptr)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Warning,
                fmt::format("Failed to remove component: {0}, skipping update. Entity name: {1}",
                    RealtimeEngineUtils::ModifiableStatusToString(Modifiable), GetName())
                    .c_str());
        }

        return false;
    }

    return StatePatcher != nullptr ? StatePatcher->RemoveDirtyComponent(Key, *GetComponents()) : RemoveComponentDirect(Key, true);
}

void SpaceEntity::RemoveAsChildFromParent()
{
    // Pretty naff way to do this, entity heirarchy must be fragile. Wouldn't be hard to redesign and make solid.
    if (Parent != nullptr)
    {
        Parent->ChildEntities.RemoveItem(this);
        Parent = nullptr;
    }
}

void SpaceEntity::RemoveParentFromChildEntity(size_t Index)
{
    if (Index < ChildEntities.Size())
    {
        ChildEntities[Index]->RemoveParentEntity();
        ChildEntities[Index]->Parent = nullptr;
    }
}

void SpaceEntity::RemoveParentId() { ParentId = nullptr; }

void SpaceEntity::ApplyLocalPatch(bool InvokeUpdateCallback, bool AllowSelfMessaging)
{
    if (StatePatcher == nullptr)
    {
        if (LogSystem)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Warning,
                "Attempting to apply a patch to a SpaceEntity without a StatePatcher. This is an operation that should only be performed in "
                "an online context. Taking no action.");
        }
        return;
    }

    /// If we're sending patches to ourselves, don't apply local patches, as we'll be directly deserialising the data instead.
    if (!AllowSelfMessaging)
    {
        auto [UpdateFlags, ComponentUpdates] = StatePatcher->ApplyLocalPatch();

        if (InvokeUpdateCallback && EntityUpdateCallback != nullptr)
        {
            EntityUpdateCallback(this, UpdateFlags, ComponentUpdates);
        }
    }
}

void SpaceEntity::ApplyLocalPropertyPatch()
{
    if (StatePatcher == nullptr)
    {
        return;
    }

    auto [UpdateFlags, ComponentUpdates] = StatePatcher->ApplyLocalPropertyPatch();

    if (EntityUpdateCallback != nullptr)
    {
        EntityUpdateCallback(this, UpdateFlags, ComponentUpdates);
    }
}

SpaceEntity::UpdateCallback SpaceEntity::GetEntityUpdateCallback() { return EntityUpdateCallback; }

SpaceEntity::DestroyCallback SpaceEntity::GetEntityDestroyCallback() { return EntityDestroyCallback; }

SpaceEntity* SpaceEntity::GetParent() { return Parent; }

void SpaceEntity::SetParent(SpaceEntity* InParent) { Parent = InParent; }

uint16_t SpaceEntity::GenerateComponentId()
{
    auto NextId = NextComponentId;

    // We want to also account for dirty components. If we're in a context that has them (online, patching), account for them, otherwise we can just
    // use an empty container (ie, ignore it)
    const auto& DirtyComponents
        = StatePatcher != nullptr ? StatePatcher->GetDirtyComponents() : std::unordered_map<uint16_t, SpaceEntityStatePatcher::DirtyComponent> {};

    for (;;)
    {
        if (!Components.HasKey(NextId) && !(DirtyComponents.count(NextId) > 0))
        {
            NextComponentId = NextId + 1;

            return NextId;
        }

        ++NextId;

        if (NextId == COMPONENT_KEY_END_COMPONENTS)
        {
            NextId = COMPONENT_KEY_START_COMPONENTS;
        }
    }
}

template <typename T> static ComponentBase* TryMakeOrDefault(const ComponentSchema* Schema, csp::common::LogSystem* LogSystem, SpaceEntity* Parent)
{
    if (Schema != nullptr)
    {
        if (auto Component = T::TryMake(*Schema, LogSystem, Parent))
        {
            return Component.release();
        }
    }

    return new T(LogSystem, Parent);
}

ComponentBase* SpaceEntity::InstantiateComponent(uint16_t InstantiateId, uint64_t TypeId)
{
    const auto* Schema = SchemaRegistry != nullptr ? SchemaRegistry->Find(TypeId) : nullptr;

    if (!IsLegacyComponentTypeId(TypeId))
    {
        if (Schema == nullptr)
        {
            if (LogSystem != nullptr)
            {
                LogSystem->LogMsg(csp::common::LogLevel::Warning, fmt::format("Unknown Component TypeId: {}", TypeId).c_str());
            }
            return nullptr;
        }

        auto* Component = new ComponentBase(*Schema, LogSystem, this);
        Component->Id = InstantiateId;
        return Component;
    }

    ComponentBase* Component;
    const auto InstantiateType = static_cast<ComponentType>(TypeId);

    switch (InstantiateType)
    {
    case ComponentType::StaticModel:
        Component = TryMakeOrDefault<StaticModelSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::AnimatedModel:
        Component = TryMakeOrDefault<AnimatedModelSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::VideoPlayer:
        Component = TryMakeOrDefault<VideoPlayerSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Image:
        Component = TryMakeOrDefault<ImageSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::ExternalLink:
        Component = TryMakeOrDefault<ExternalLinkSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::AvatarData:
        Component = TryMakeOrDefault<AvatarSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Light:
        Component = TryMakeOrDefault<LightSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::ScriptData:
        Component = TryMakeOrDefault<ScriptSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Code:
        Component = TryMakeOrDefault<CodeSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Button:
        Component = TryMakeOrDefault<ButtonSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Custom:
        Component = TryMakeOrDefault<CustomSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Portal:
        Component = TryMakeOrDefault<PortalSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Conversation:
        Component = TryMakeOrDefault<ConversationSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Audio:
        Component = TryMakeOrDefault<AudioSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Spline:
        Component = TryMakeOrDefault<SplineSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Collision:
        Component = TryMakeOrDefault<CollisionSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Reflection:
        Component = TryMakeOrDefault<ReflectionSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Fog:
        Component = TryMakeOrDefault<FogSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::ECommerce:
        Component = TryMakeOrDefault<ECommerceSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::CinematicCamera:
        Component = TryMakeOrDefault<CinematicCameraSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::FiducialMarker:
        Component = TryMakeOrDefault<FiducialMarkerSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::GaussianSplat:
        Component = TryMakeOrDefault<GaussianSplatSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Text:
        Component = TryMakeOrDefault<TextSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Hotspot:
        Component = TryMakeOrDefault<HotspotSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::ScreenSharing:
        Component = TryMakeOrDefault<ScreenSharingSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::AIChatbot:
        Component = TryMakeOrDefault<AIChatbotSpaceComponent>(Schema, LogSystem, this);
        break;
    case ComponentType::Attachment:
        Component = TryMakeOrDefault<AttachmentSpaceComponent>(Schema, LogSystem, this);
        break;
    default:
    {
        if (LogSystem != nullptr)
        {
            LogSystem->LogMsg(
                csp::common::LogLevel::Warning, fmt::format("Unknown Component type of value: {}", static_cast<uint32_t>(InstantiateType)).c_str());
        }
        return nullptr;
    }
    }

    Component->Id = InstantiateId;

    return Component;
}

EntityScript& SpaceEntity::GetScript() { return Script; }

bool SpaceEntity::IsSelected() const { return SelectedId != 0; }

uint64_t SpaceEntity::GetSelectingClientID() const { return SelectedId; }

bool SpaceEntity::Select()
{
    std::scoped_lock EntitiesLocker(EntityMutexLock);
    return InternalSetSelectionStateOfEntity(true);
}

bool SpaceEntity::Deselect()
{
    std::scoped_lock EntitiesLocker(EntityMutexLock);
    return InternalSetSelectionStateOfEntity(false);
}

ModifiableStatus SpaceEntity::IsModifiable() const
{
    if (EntitySystem == nullptr)
    {
        // Return true here so entities that arent attached to the entity system can be modified.
        // This is currently used for testing.
        return ModifiableStatus::Modifiable;
    }

    return EntitySystem->IsEntityModifiable(this);
}

bool SpaceEntity::Lock()
{
    if (IsLocked())
    {
        if (LogSystem != nullptr)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Error, "Entity is already locked.");
        }
        return false;
    }

    return SetProperty(
        *this, EntityLock, static_cast<int64_t>(LockType::UserAgnostic), SpaceEntityComponentKey::LockType, UPDATE_FLAGS_LOCK_TYPE, LogSystem);
}

bool SpaceEntity::Unlock()
{
    if (IsLocked() == false)
    {
        if (LogSystem != nullptr)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Error, "Entity is not currently locked.");
        }
        return false;
    }

    // We don't call "SetProperty" here, because the internal IsModifiable check will always fail due to the entity being locked.
    if (StatePatcher)
    {
        return StatePatcher->SetDirtyProperty(SpaceEntityComponentKey::LockType, EntityLock, static_cast<int64_t>(LockType::None));
    }
    else
    {
        SetPropertyDirect(EntityLock, LockType::None, UPDATE_FLAGS_LOCK_TYPE, true);
        return true;
    }
}

csp::multiplayer::LockType SpaceEntity::GetLockType() const { return EntityLock; }

bool SpaceEntity::IsLocked() const { return EntityLock != LockType::None; }

void SpaceEntity::QueueUpdate()
{
    if (EntitySystem)
    {
        if (EntitySystem->GetRealtimeEngineType() == csp::common::RealtimeEngineType::Online)
        {
            static_cast<csp::multiplayer::OnlineRealtimeEngine*>(EntitySystem)->QueueEntityUpdate(this);
        }
    }
}

bool SpaceEntity::InternalSetSelectionStateOfEntity(const bool SelectedState)
{
    // Selection is local-only: we do not replicate it or persist it with the
    // entity. A previous design replicated SelectedClientId via the state
    // patcher, which latched ghost selection state on the server and caused
    // code components to spuriously activate when an entity was "selected"
    // by no visible UI action. Every client now tracks its own selection.
    uint64_t LocalClientId = (EntitySystem->GetRealtimeEngineType() == csp::common::RealtimeEngineType::Online)
        ? static_cast<csp::multiplayer::OnlineRealtimeEngine*>(EntitySystem)->GetMultiplayerConnectionInstance()->GetClientId()
        : csp::multiplayer::OfflineRealtimeEngine::LocalClientId();

    if (SelectedState)
    {
        if (!IsSelected())
        {
            bool Added = EntitySystem->AddEntityToSelectedEntities(this);
            if (Added)
            {
                SetPropertyDirect(SelectedId, LocalClientId, UPDATE_FLAGS_SELECTION_ID, true);
                return true;
            }
        }
        return false;
    }

    if (LocalClientId == GetSelectingClientID())
    {
        if (IsSelected())
        {
            bool Removed = EntitySystem->RemoveEntityFromSelectedEntities(this);
            if (Removed)
            {
                SetPropertyDirect(SelectedId, 0, UPDATE_FLAGS_SELECTION_ID, true);
                return true;
            }
        }

        return false;
    }

    return false;
}

std::chrono::milliseconds SpaceEntity::GetTimeOfLastPatch() { return StatePatcher != nullptr ? StatePatcher->GetTimeOfLastPatch() : 0ms; }

// Not dirtyable because it is a mandatory type in ObjectMessage. It's sent no matter what.
// It may still be nicer to make this in-pattern and do loopbacks like the dirtyable props, but no formal need.
void SpaceEntity::SetOwnerId(uint64_t InOwnerId) { OwnerId = InOwnerId; }

void SpaceEntity::SetParentIdDirect(csp::common::Optional<uint64_t> Value, bool CallNotifyingCallback)
{
    ParentId = Value;
    EntitySystem->ResolveEntityHierarchy(this);

    if (EntityUpdateCallback && CallNotifyingCallback)
    {
        csp::common::Array<ComponentUpdateInfo> Empty;
        EntityUpdateCallback(this, UPDATE_FLAGS_PARENT, Empty);
    }
}

bool SpaceEntity::AddComponentDirect(uint16_t ComponentKey, ComponentBase* Component, bool CallNotifyingCallback)
{
    std::scoped_lock ComponentsLocker(ComponentsLock);
    Components[ComponentKey] = Component;

    if (CallNotifyingCallback && EntityUpdateCallback)
    {
        csp::common::Array<ComponentUpdateInfo> UpdateInfo(1);
        UpdateInfo[0] = ComponentUpdateInfo { ComponentKey, ComponentUpdateType::Add };
        EntityUpdateCallback(this, UPDATE_FLAGS_COMPONENTS, UpdateInfo);
    }

    return true;
}

bool SpaceEntity::UpdateComponentDirect(uint16_t ComponentKey, ComponentBase* Component, bool CallNotifyingCallback)
{
    std::scoped_lock ComponentsLocker(ComponentsLock); // Still lock, friendly to the pattern, and to scripting updates

    // You're probably wondering why this sets no data? It's a bit of an unfortunate break from the pattern this one. Think of this more as a
    // "NotifySomethingAboutComponentHasChanged", as the actual property updates happen on the component itself.
    if (CallNotifyingCallback)
    {
        if (EntityUpdateCallback)
        {
            csp::common::Array<ComponentUpdateInfo> UpdateInfo(1);
            UpdateInfo[0] = ComponentUpdateInfo { ComponentKey, ComponentUpdateType::Update };
            EntityUpdateCallback(this, UPDATE_FLAGS_COMPONENTS, UpdateInfo);
        }

        // Todo, rename so it is known this is about script properties
        OnPropertyChanged(Component, ComponentKey);
    }

    return true;
}

bool SpaceEntity::RemoveComponentDirect(uint16_t ComponentKey, bool CallNotifyingCallback)
{
    std::scoped_lock ComponentsLocker(ComponentsLock);

    if (Components.HasKey(ComponentKey))
    {
        Components[ComponentKey]->OnRemove();
        Components.Remove(ComponentKey);

        if (CallNotifyingCallback && EntityUpdateCallback)
        {
            csp::common::Array<ComponentUpdateInfo> UpdateInfo(1);
            UpdateInfo[0] = ComponentUpdateInfo { ComponentKey, ComponentUpdateType::Delete };
            EntityUpdateCallback(this, UPDATE_FLAGS_COMPONENTS, UpdateInfo);
        }
        return true;
    }
    else
    {
        if (LogSystem != nullptr)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Error, "DestroyComponent: Key Does Not Exist");
        }
        return false;
    }
}

ComponentBase* SpaceEntity::FindFirstComponentOfType(ComponentType FindType) const
{
    ComponentBase* LocatedComponent = nullptr;

    for (const std::pair<const uint16_t, ComponentBase*>& Component : Components.GetUnderlying())
    {

        if (Component.second->GetComponentType() == FindType)
        {
            LocatedComponent = Component.second;
            break;
        }
    }

    // If we're in an online context, we also want to check any pending (dirty) components
    if (LocatedComponent == nullptr && StatePatcher != nullptr)
    {
        // Not interested in deletes, as they're going away anyhow.
        LocatedComponent = StatePatcher->GetFirstPendingComponentOfType(FindType, { ComponentUpdateType::Add, ComponentUpdateType::Update });
    }

    return LocatedComponent;
}

void SpaceEntity::AddChildEntity(SpaceEntity* ChildEntity) { ChildEntities.Append(ChildEntity); }

void SpaceEntity::ResolveParentChildRelationship()
{
    // Entity has been re-parented
    if (ParentId.HasValue())
    {
        // Entity was previously parented to another object, so cleanup
        if (Parent != nullptr)
        {
            Parent->ChildEntities.RemoveItem(this);
        }

        // Set our new parent
        Parent = EntitySystem->FindSpaceEntityById(*ParentId);

        if (EntitySystem->GetRealtimeEngineType() == csp::common::RealtimeEngineType::Online)
        {
            if (Parent == nullptr)
            {
                // For the OnlineRealtimeSystem, it's possible for parents to exist within the PendingAdds array,
                // so we also need to check here.
                auto* OnlineRealtimeEngine = static_cast<csp::multiplayer::OnlineRealtimeEngine*>(EntitySystem);

                // Parent may not have been added yet
                // so check pending entities
                for (const auto& PendingParent : *OnlineRealtimeEngine->GetPendingAdds())
                {
                    if (PendingParent->Id == *ParentId)
                    {
                        Parent = PendingParent;
                        break;
                    }
                }
            }
        }

        if (Parent != nullptr)
        {
            Parent->ChildEntities.Append(this);
        }
        else
        {
            if (LogSystem != nullptr)
            {
                LogSystem->LogMsg(csp::common::LogLevel::Error,
                    fmt::format("SpaceEntity unable to find parent for entity: {}. Please report if this issue is encountered.", GetId()).c_str());
            }
            return;
        }
    }
    else
    {
        if (Parent != nullptr)
        {
            Parent->ChildEntities.RemoveItem(this);
            Parent = nullptr;
        }
    }
}

const std::unique_ptr<SpaceEntityStatePatcher>& SpaceEntity::GetStatePatcher() const { return StatePatcher; }

std::unique_ptr<SpaceEntityStatePatcher>& SpaceEntity::GetStatePatcher() { return StatePatcher; }

void SpaceEntity::AddComponentFromItemComponentData(uint16_t ComponentId, const mcs::ItemComponentData& ComponentData)
{
    auto ComponentDataMap = std::get<std::map<uint16_t, mcs::ItemComponentData>>(ComponentData.GetValue());
    const auto TypeId = std::get<uint64_t>(ComponentDataMap[COMPONENT_KEY_COMPONENTTYPE].GetValue());

    if (TypeId != static_cast<uint64_t>(ComponentType::Invalid))
    {
        auto* Component = InstantiateComponent(ComponentId, TypeId);

        // if Component == nullptr component has not been instantiated, so is skipped.
        if (Component != nullptr)
        {
            for (const auto& PatchComponentPair : ComponentDataMap)
            {
                if (PatchComponentPair.first == COMPONENT_KEY_COMPONENTTYPE)
                {
                    // We don't store the type inside our component properties
                    continue;
                }

                csp::common::ReplicatedValue Property = ToReplicatedValue(PatchComponentPair.second);

                Component->Properties[PatchComponentPair.first] = Property;
                Component->OnCreated();
            }
            std::scoped_lock ComponentsLocker(ComponentsLock);
            Components[ComponentId] = Component;
        }
    }
}

ComponentUpdateInfo SpaceEntity::AddComponentFromItemComponentDataPatch(uint16_t ComponentId, const mcs::ItemComponentData& ComponentData)
{
    auto ComponentDataMap = std::get<std::map<uint16_t, mcs::ItemComponentData>>(ComponentData.GetValue());
    const auto PatchComponentType = std::get<uint64_t>(ComponentDataMap[COMPONENT_KEY_COMPONENTTYPE].GetValue());

    auto UpdateType = ComponentUpdateType::Update;

    if (!Components.HasKey(ComponentId))
    {
        UpdateType = ComponentUpdateType::Add;
    }
    else if (Components[ComponentId]->GetTypeId() != PatchComponentType)
    {
        UpdateType = ComponentUpdateType::Delete;
    }

    std::scoped_lock ComponentsLocker(ComponentsLock);

    switch (UpdateType)
    {
    case ComponentUpdateType::Update:
    {
        auto* Component = Components[ComponentId];

        for (const auto& PatchComponentPair : ComponentDataMap)
        {
            if (PatchComponentPair.first == COMPONENT_KEY_COMPONENTTYPE)
            {
                // We don't store the type inside our component properties
                continue;
            }

            csp::common::ReplicatedValue Property = ToReplicatedValue(PatchComponentPair.second);

            // UpdateComponentDirect(false);
            Component->SetPropertyFromPatch(PatchComponentPair.first, Property);
        }

        break;
    }
    case ComponentUpdateType::Add:
    {
        auto* Component = InstantiateComponent(ComponentId, PatchComponentType);
        // if Component != nullptr component has not been Instantiate, so is skipped.
        if (Component != nullptr)
        {
            for (const auto& PatchComponentPair : ComponentDataMap)
            {
                if (PatchComponentPair.first == COMPONENT_KEY_COMPONENTTYPE)
                {
                    // We don't store the type inside our component properties
                    continue;
                }

                csp::common::ReplicatedValue Property = ToReplicatedValue(PatchComponentPair.second);

                // UpdateComponentDirect(false);?
                Component->SetPropertyFromPatch(PatchComponentPair.first, Property);
            }

            AddComponentDirect(ComponentId, Component, false);
            Component->OnCreated();
        }
        break;
    }
    case ComponentUpdateType::Delete:
        RemoveComponentDirect(ComponentId);
        break;
    default:
        assert(false && "Unknown component update type!");
        break;
    }

    ComponentUpdateInfo UpdateInfo;
    UpdateInfo.ComponentId = ComponentId;
    UpdateInfo.UpdateType = UpdateType;
    return UpdateInfo;
}

csp::common::Array<EntityProperty> SpaceEntity::CreateReplicatedProperties()
{
    /* clang-format off */
    return { 
        { 
            SpaceEntityComponentKey::Name, UPDATE_FLAGS_NAME, 
            [&Name = Name]() { return csp::common::ReplicatedValue { Name }; },
            [this](const csp::common::ReplicatedValue& Value) { SetPropertyDirect(Name, Value.GetString(), UPDATE_FLAGS_NAME); } 
        },
        {
            SpaceEntityComponentKey::Position, UPDATE_FLAGS_POSITION,
            [&Position = Transform.Position]() { return csp::common::ReplicatedValue { Position }; },
            [this](const csp::common::ReplicatedValue& Value) { SetPropertyDirect(Transform.Position, Value.GetVector3(), UPDATE_FLAGS_POSITION); }
        },
        { 
            SpaceEntityComponentKey::Rotation, UPDATE_FLAGS_ROTATION,
            [&Rotation = Transform.Rotation]() { return csp::common::ReplicatedValue { Rotation }; },
            [this](const csp::common::ReplicatedValue& Value) { SetPropertyDirect(Transform.Rotation, Value.GetVector4(), UPDATE_FLAGS_ROTATION); }
        },
        {
            SpaceEntityComponentKey::Scale, UPDATE_FLAGS_SCALE,
            [&Scale = Transform.Scale]() { return csp::common::ReplicatedValue { Scale }; },
            [this](const csp::common::ReplicatedValue& Value) { SetPropertyDirect(Transform.Scale, Value.GetVector3(), UPDATE_FLAGS_SCALE); }
        },
        // SelectedClientId is intentionally not bound — selection is a purely
        // local property, never replicated or persisted. See Select/Deselect.
        {
            SpaceEntityComponentKey::ThirdPartyRef, UPDATE_FLAGS_THIRD_PARTY_REF,
            [&ThirdPartyRef = ThirdPartyRef]() { return csp::common::ReplicatedValue { ThirdPartyRef }; },
            [this](const csp::common::ReplicatedValue& Value) { SetPropertyDirect(ThirdPartyRef, Value.GetString(), UPDATE_FLAGS_THIRD_PARTY_REF); }
        },
        {
            SpaceEntityComponentKey::LockType, UPDATE_FLAGS_LOCK_TYPE,
            [&EntityLock = EntityLock]() { return csp::common::ReplicatedValue { static_cast<int64_t>(EntityLock) }; },
            [this](const csp::common::ReplicatedValue& Value) { SetPropertyDirect(EntityLock, static_cast<LockType>(Value.GetInt()), UPDATE_FLAGS_LOCK_TYPE); }
        },
        {
            SpaceEntityComponentKey::Tags, UPDATE_FLAGS_TAGS,
            [this]() { return csp::common::ReplicatedValue { Tags }; },
            [this](const csp::common::ReplicatedValue& Value) { SetPropertyDirect(Tags, Value.GetStringMap(), UPDATE_FLAGS_TAGS); }
        }

    };
    /* clang-format on */
}

csp::multiplayer::EntityScriptInterface* SpaceEntity::GetScriptInterface() { return ScriptInterface.get(); }

void SpaceEntity::ClaimScriptOwnership()
{
    if (EntitySystem->GetRealtimeEngineType() == csp::common::RealtimeEngineType::Online)
    {
        auto* OnlineRealtimeEngine = static_cast<csp::multiplayer::OnlineRealtimeEngine*>(EntitySystem);
        OnlineRealtimeEngine->ClaimScriptOwnership(this);
    }
}

void SpaceEntity::OnPropertyChanged(ComponentBase* DirtyComponent, int32_t PropertyKey)
{
    Script.OnPropertyChanged(DirtyComponent->GetId(), PropertyKey);
}

} // namespace csp::multiplayer
