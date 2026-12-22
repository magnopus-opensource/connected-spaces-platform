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
#include "CSP/Multiplayer/OnlineRealtimeEngine.h"

#include "CSP/CSPFoundation.h" //Not great for modularity, wants removed

#include "CSP/Common/List.h"
#include "CSP/Common/LoginState.h"
#include "CSP/Common/StringFormat.h"
#include "CSP/Common/Systems/Log/LogSystem.h"
#include "CSP/Common/fmt_Formatters.h"
#include "CSP/Multiplayer/Components/AvatarSpaceComponent.h"
#include "CSP/Multiplayer/Components/ScriptSpaceComponent.h"
#include "CSP/Multiplayer/ContinuationUtils.h"
#include "CSP/Multiplayer/MultiPlayerConnection.h"
#include "CSP/Multiplayer/NetworkEventBus.h"
#include "CSP/Multiplayer/Script/EntityScript.h"
#include "CSP/Multiplayer/Script/EntityScriptMessages.h"
#include "CSP/Multiplayer/Script/ScriptSystem.h"
#include "CSP/Multiplayer/SpaceEntity.h"
#include "Common/Convert.h"
#include "Events/EventListener.h"
#include "Events/EventSystem.h"
#include "MCS/MCSTypes.h"
#include "Multiplayer/ComponentSchemaRegistry.h"
#include "Multiplayer/Election/ScopeLeadershipManager.h"
#include "Multiplayer/MCSComponentPacker.h"
#include "Multiplayer/MultiplayerConstants.h"
#include "Multiplayer/RealtimeEngineUtils.h"
#include "Multiplayer/Script/EntityScriptBinding.h"
#include "Multiplayer/SignalR/ISignalRConnection.h"
#include "Multiplayer/SignalR/SignalRClient.h"
#include "Multiplayer/SpaceEntityStatePatcher.h"
#include "RealtimeEngineUtils.h"
#include "SignalRSerializer.h"
#ifdef CSP_WASM
#include "Multiplayer/SignalR/EmscriptenSignalRClient/EmscriptenSignalRClient.h"
#else
#include "Multiplayer/SignalR/POCOSignalRClient/POCOSignalRClient.h"
#endif

#include <algorithm>
#include <chrono>
#include <exception>
#include <fmt/format.h>
#include <iostream>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <utility>

using namespace std::chrono_literals;

namespace
{

const csp::common::String SequenceTypeName = "EntityHierarchy";

uint64_t ParseGenerateObjectIDsResult(const signalr::value& Result, csp::common::LogSystem& LogSystem)
{
    uint64_t EntityId = 0;

    if (Result.is_array())
    {
        const std::vector<signalr::value>& Ids = Result.as_array();

        // GenerateObjectIds can in theory create multiple Ids at once,
        // but we just assume one for now
        for (const signalr::value& IdValue : Ids)
        {
            if (IdValue.is_uinteger())
            {
                LogSystem.LogMsg(csp::common::LogLevel::Verbose, fmt::format("Entity Id={}", IdValue.as_uinteger()).c_str());
                EntityId = IdValue.as_uinteger();
                break;
            }

            assert(false && "Unsupported Entity Id type!");
        }
    }
    else
    {
        LogSystem.LogMsg(csp::common::LogLevel::Verbose, "Recieved an ID result not formatted as an array");
    }

    return EntityId;
}
} // namespace

template class csp::common::List<csp::multiplayer::SpaceEntity*>;

namespace csp::multiplayer
{

using namespace schema;

constexpr const char* RemoteRunScriptMessage = "RemoteRunScriptMessage";
constexpr uint64_t ENTITY_PAGE_LIMIT = 100;

class SpaceEntityEventHandler : public csp::events::EventListener
{
public:
    SpaceEntityEventHandler(OnlineRealtimeEngine* EntitySystem);

    void OnEvent(const csp::events::Event& InEvent) override;

private:
    OnlineRealtimeEngine* EntitySystem;
};

SpaceEntityEventHandler::SpaceEntityEventHandler(OnlineRealtimeEngine* EntitySystem)
    : EntitySystem(EntitySystem)
{
}

void SpaceEntityEventHandler::OnEvent(const csp::events::Event& InEvent)
{
    if (InEvent.GetId() == csp::events::FOUNDATION_TICK_EVENT_ID && EntitySystem->GetMultiplayerConnectionInstance() != nullptr
        && EntitySystem->GetMultiplayerConnectionInstance()->IsConnected())
    {
        EntitySystem->TickEntities();
    }
}

std::map<uint64_t, signalr::value> GetEntityTransformComponents(const SpaceEntity* InEntity)
{
    const SpaceTransform Transform(InEntity->GetTransform());
    const std::vector<signalr::value> Position { Transform.Position.X, Transform.Position.Y, Transform.Position.Z };
    const std::vector<signalr::value> Rotation { Transform.Rotation.X, Transform.Rotation.Y, Transform.Rotation.Z, Transform.Rotation.W };
    const std::vector<signalr::value> Scale { Transform.Scale.X, Transform.Scale.Y, Transform.Scale.Z };

    std::map<uint64_t, signalr::value> Components { {
                                                        ENTITY_POSITION,
                                                        std::vector<signalr::value> {
                                                            static_cast<uint64_t>(mcs::ItemComponentDataType::NULLABLE_FLOAT_ARRAY),
                                                            std::vector { signalr::value(Position) },
                                                        },
                                                    },
        {
            ENTITY_ROTATION,
            std::vector<signalr::value> {
                static_cast<uint64_t>(mcs::ItemComponentDataType::NULLABLE_FLOAT_ARRAY),
                std::vector { signalr::value(Rotation) },
            },
        },
        {
            ENTITY_SCALE,
            std::vector<signalr::value> {
                static_cast<uint64_t>(mcs::ItemComponentDataType::NULLABLE_FLOAT_ARRAY),
                std::vector { signalr::value(Scale) },
            },
        } };

    return Components;
}

class DirtyComponent;

using namespace std::chrono;

OnlineRealtimeEngine::OnlineRealtimeEngine()
    : ScriptSystem(nullptr)
    , EntitiesLock(new std::recursive_mutex)
    , MultiplayerConnectionInst(nullptr)
    , LogSystem(nullptr)
    , ScriptBinding(nullptr)
    , EventHandler(nullptr)
    , TickEntitiesLock(new std::recursive_mutex)
    , PendingAdds(nullptr)
    , PendingRemoves(nullptr)
    , PendingOutgoingUpdateUniqueSet(nullptr)
    , PendingIncomingUpdates(nullptr)
    , EnableEntityTick(false)
    , LastTickTime(std::chrono::system_clock::now())
    , EntityPatchRate(90)
    , NetworkEventBus(nullptr)
{
}

OnlineRealtimeEngine::OnlineRealtimeEngine(
    MultiplayerConnection& InMultiplayerConnection, csp::common::LogSystem& LogSystem, csp::multiplayer::NetworkEventBus& NetworkEventBus)
    : OnlineRealtimeEngine(InMultiplayerConnection, LogSystem, NetworkEventBus, csp::common::Array<ComponentSchema> { })
{
}

OnlineRealtimeEngine::OnlineRealtimeEngine(MultiplayerConnection& InMultiplayerConnection, csp::common::LogSystem& LogSystem,
    csp::multiplayer::NetworkEventBus& NetworkEventBus, const csp::common::List<csp::common::String>& JsonSchemas)
    : OnlineRealtimeEngine(InMultiplayerConnection, LogSystem, NetworkEventBus, ComponentSchemasFromJson(JsonSchemas, LogSystem))
{
}

OnlineRealtimeEngine::OnlineRealtimeEngine(MultiplayerConnection& InMultiplayerConnection, csp::common::LogSystem& LogSystem,
    csp::multiplayer::NetworkEventBus& NetworkEventBus, const csp::common::Array<ComponentSchema>& AdditionalComponents)
    : ScriptSystem(ScriptSystem::MakeInitialised(LogSystem))
    , EntitiesLock(new std::recursive_mutex)
    , MultiplayerConnectionInst(&InMultiplayerConnection)
    , LogSystem(&LogSystem)
    , EventHandler(new SpaceEntityEventHandler(this))
    , TickEntitiesLock(new std::recursive_mutex)
    , PendingAdds(new (std::deque<csp::multiplayer::SpaceEntity*>))
    , PendingRemoves(new (std::deque<csp::multiplayer::SpaceEntity*>))
    , PendingOutgoingUpdateUniqueSet(new (std::set<csp::multiplayer::SpaceEntity*>))
    , PendingIncomingUpdates(new (PatchMessageQueue))
    , EnableEntityTick(false)
    , LastTickTime(std::chrono::system_clock::now())
    , EntityPatchRate(90)
    , NetworkEventBus(&NetworkEventBus)
    , ComponentRegistry { std::make_unique<ComponentSchemaRegistry>(*this->LogSystem, AdditionalComponents) }
{
    ScriptBinding = std::unique_ptr<EntityScriptBinding>(
        EntityScriptBinding::BindEntitySystem(this, *ComponentRegistry, *this->LogSystem, *this->ScriptSystem));

    csp::events::EventSystem::Get().RegisterListener(csp::events::FOUNDATION_TICK_EVENT_ID, EventHandler);
}

OnlineRealtimeEngine::~OnlineRealtimeEngine()
{
    DisableLeaderElection();
    LocalDestroyAllEntities();

    ScriptSystem->UnregisterScriptBinding(ScriptBinding.get());

    csp::events::EventSystem::Get().UnRegisterListener(csp::events::FOUNDATION_TICK_EVENT_ID, EventHandler);

    delete (EventHandler);

    delete (TickEntitiesLock);
    delete (EntitiesLock);

    delete (PendingAdds);
    delete (PendingRemoves);
    delete (PendingOutgoingUpdateUniqueSet);
    delete (PendingIncomingUpdates);
}

std::deque<csp::multiplayer::SpaceEntity*>* OnlineRealtimeEngine::GetPendingAdds() { return PendingAdds; }

MultiplayerConnection* OnlineRealtimeEngine::GetMultiplayerConnectionInstance() const { return MultiplayerConnectionInst; }

ScriptSystem& OnlineRealtimeEngine::GetScriptSystem() const { return *ScriptSystem; }

csp::common::RealtimeEngineType OnlineRealtimeEngine::GetRealtimeEngineType() const { return csp::common::RealtimeEngineType::Online; }

async::task<uint64_t> OnlineRealtimeEngine::RemoteGenerateNewAvatarId()
{
    // ReSharper disable once CppRedundantCastExpression, this is needed for Android builds to play nice
    // I suspect literally no one knows if this is still neccesary.
    const signalr::value Param1((uint64_t)1ULL);
    const std::vector Arr { Param1 };
    const signalr::value Params(Arr);

    return MultiplayerConnectionInst->GetSignalRConnection()
        ->Invoke(MultiplayerConnectionInst->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::GENERATE_OBJECT_IDS), Params,
            [](const signalr::value&, std::exception_ptr) { })
        .then(multiplayer::continuations::UnwrapSignalRResultOrThrow())
        .then(
            [LogSystem = this->LogSystem](const signalr::value& Result) // Parse the ID from the server and pass it along the chain
            {
                const auto NetworkId = ParseGenerateObjectIDsResult(Result, *LogSystem);
                return NetworkId;
            });
}

std::function<async::task<uint64_t>(uint64_t)> OnlineRealtimeEngine::SendNewAvatarObjectMessage(const csp::common::String& Name,
    const csp::common::String& UserId, const SpaceTransform& Transform, bool IsVisible, const csp::common::String& AvatarId, AvatarState AvatarState,
    AvatarPlayMode AvatarPlayMode, LocomotionModel LocomotionModel)
{
    return [Name, UserId, Transform, IsVisible, AvatarId, AvatarState, AvatarPlayMode, LocomotionModel, this](uint64_t NetworkId) // Serialize Avatar
    {
        auto NewAvatar = RealtimeEngineUtils::BuildNewAvatar(UserId, *this, *ComponentRegistry, *this->ScriptSystem, *LogSystem, NetworkId, Name,
            Transform, IsVisible, MultiplayerConnectionInst->GetClientId(), false, false, AvatarId, AvatarState, AvatarPlayMode, LocomotionModel);

        const mcs::ObjectMessage Message = NewAvatar->GetStatePatcher()->CreateObjectMessage();

        SignalRSerializer Serializer;
        Serializer.WriteValue(std::vector<mcs::ObjectMessage> { Message });

        // Explicitly specify types when dealing with signalr values, initializer list schenanigans abound.
        return MultiplayerConnectionInst->GetSignalRConnection()
            ->Invoke(MultiplayerConnectionInst->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::SEND_OBJECT_MESSAGE), Serializer.Get(),
                [](const signalr::value&, std::exception_ptr) { })
            .then(multiplayer::continuations::UnwrapSignalRResultOrThrow())
            .then([NetworkId]() { return NetworkId; });
    };
}

std::function<void(uint64_t)> OnlineRealtimeEngine::CreateNewLocalAvatar(const csp::common::String& Name, const csp::common::String& UserId,
    const SpaceTransform& Transform, bool IsVisible, const csp::common::String& AvatarId, AvatarState AvatarState, AvatarPlayMode AvatarPlayMode,
    LocomotionModel LocomotionModel, EntityCreatedCallback Callback)
{
    return [Name, UserId, Transform, IsVisible, AvatarId, AvatarState, AvatarPlayMode, LocomotionModel, this, Callback](uint64_t NetworkId)
    {
        /* Note we're constructing the avatar redundantly, both here and in the serialization.
         * The reasons for this are because the gap between where we would first need to construct the avatar prior to serialization and here
         * is too large and has a network call in between it. We don't want the possibility for a leak.
         * A better solution would be to chain proper ownership structures down the continuation, but we can't do that due to a lack
         * of a place to put them, we can't release to the client because we need shared ownership to do safe threadless chaining, but we also
         * cant chain shared ownership because we don't have a sink to put it.
         *
         * The solution to this is to make `Entities` (ie csp::common::List<SpaceEntity*>) a true owner and have it contain shared_ptrs.
         * Then, we'd make the other containers (Avatars, etc), store weak_ptrs, the idea being that for any given object,
         * CSP owns it "uniquely" (In that there's one container in CSP memory space that has a true owning type, shared_ptr in this
         * instance), but also clients may own it, sharing the ownership with us. This interacts well with garbage collectors and removes
         * pretty much all ownership consideration from clients.
         * To do this, we would want to create our own CSP pointer type that is backed by a shared_ptr, so we can provide that to
         * clients via the callback, and have shared ownership of this sort of thing across the DLL/SO boundary.
         *
         * Note also however, that we don't double fetch the network ID, which is the main cost of constructing these things anyhow.
         * (Stricter interface segregation for our serializers would also have solved this problem, but only in the local sense)
         */
        auto NewAvatar = RealtimeEngineUtils::BuildNewAvatar(UserId, *this, *ComponentRegistry, *ScriptSystem, *LogSystem, NetworkId, Name, Transform,
            IsVisible, MultiplayerConnectionInst->GetClientId(), false, false, AvatarId, AvatarState, AvatarPlayMode, LocomotionModel);

        std::scoped_lock EntitiesLocker(*EntitiesLock);
        // Release to vague ownership. True ownership is blurry here. It could be shared between both Entities and Objects, or just owned by
        // Entities.
        SpaceEntity* ReleasedAvatar = NewAvatar.release();
        Entities.Append(ReleasedAvatar);
        Avatars.Append(ReleasedAvatar);
        ReleasedAvatar->ApplyLocalPatch(false, GetMultiplayerConnectionInstance()->GetAllowSelfMessagingFlag());

        Callback(ReleasedAvatar);
    };
}

void OnlineRealtimeEngine::CreateAvatar(const csp::common::String& Name, const csp::common::String& UserId,
    const csp::multiplayer::SpaceTransform& SpaceTransform, bool IsVisible, csp::multiplayer::AvatarState AvatarState,
    const csp::common::String& AvatarId, csp::multiplayer::AvatarPlayMode AvatarPlayMode, csp::multiplayer::LocomotionModel LocomotionModel,
    csp::multiplayer::EntityCreatedCallback Callback)
{
    if (IsPrecached())
    {
        LogSystem->LogMsg(csp::common::LogLevel::Error, "Cannot create an avatar in a precached realtime engine.");
        Callback(nullptr);
        return;
    }

    // Ask the server for an avatar Id via "GenerateObjectIds"
    RemoteGenerateNewAvatarId()
        .then(SendNewAvatarObjectMessage(Name, UserId, SpaceTransform, IsVisible, AvatarId, AvatarState, AvatarPlayMode, LocomotionModel))
        .then(CreateNewLocalAvatar(Name, UserId, SpaceTransform, IsVisible, AvatarId, AvatarState, AvatarPlayMode, LocomotionModel, Callback))
        .then(csp::common::continuations::InvokeIfExceptionInChain(*LogSystem,
            [Callback, LogSystem = this->LogSystem]([[maybe_unused]] const csp::common::continuations::ExpectedExceptionBase& exception)
            {
                LogSystem->LogMsg(csp::common::LogLevel::Error, fmt::format("Failed to create Avatar. Exception: {}", exception.what()).c_str());
                Callback(nullptr);
            }));
}

void OnlineRealtimeEngine::CreateEntity(const csp::common::String& Name, const csp::multiplayer::SpaceTransform& SpaceTransform,
    const csp::common::Optional<uint64_t>& ParentID, csp::multiplayer::EntityCreatedCallback Callback)
{
    if (IsPrecached())
    {
        LogSystem->LogMsg(csp::common::LogLevel::Error, "Cannot create an entity in a precached realtime engine.");
        Callback(nullptr);
        return;
    }

    const std::function LocalIDCallback = [this, Name, SpaceTransform, ParentID, Callback, &LogSystem = this->LogSystem](
                                              const signalr::value& Result, const std::exception_ptr& Except)
    {
        try
        {
            if (Except)
            {
                std::rethrow_exception(Except);
            }
        }
        catch (const std::exception& e)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Error, fmt::format("Failed to generate object ID. Exception: {}", e.what()).c_str());
            Callback(nullptr);
            return;
        }

        auto ID = ParseGenerateObjectIDsResult(Result, *LogSystem);
        auto* NewObject = new SpaceEntity(this, *ComponentRegistry, *ScriptSystem, LogSystem, SpaceEntityType::Object, ID, Name, SpaceTransform,
            MultiplayerConnectionInst->GetClientId(), ParentID, true, true);

        const mcs::ObjectMessage Message = NewObject->GetStatePatcher()->CreateObjectMessage();

        SignalRSerializer Serializer;
        Serializer.WriteValue(std::vector<mcs::ObjectMessage> { Message });

        const std::function<void(signalr::value, std::exception_ptr)> LocalSendCallback
            = [this, Callback, NewObject, &LogSystem = this->LogSystem](const signalr::value& /*Result*/, const std::exception_ptr& Except)
        {
            try
            {
                if (Except)
                {
                    std::rethrow_exception(Except);
                }
            }
            catch (const std::exception& e)
            {
                LogSystem->LogMsg(csp::common::LogLevel::Error, fmt::format("Failed to create object. Exception: {}", e.what()).c_str());
                Callback(nullptr);
                return;
            }

            std::scoped_lock EntitiesLocker(*EntitiesLock);

            ResolveEntityHierarchy(NewObject);

            Entities.Append(NewObject);
            Objects.Append(NewObject);
            Callback(NewObject);
        };

        MultiplayerConnectionInst->GetSignalRConnection()->Invoke(
            MultiplayerConnectionInst->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::SEND_OBJECT_MESSAGE), Serializer.Get(),
            LocalSendCallback);
    };

    // ReSharper disable once CppRedundantCastExpression, this is needed for Android builds to play nice
    const signalr::value Param1((uint64_t)1ULL);
    const std::vector Arr { Param1 };

    const signalr::value Params(Arr);
    MultiplayerConnectionInst->GetSignalRConnection()->Invoke(
        MultiplayerConnectionInst->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::GENERATE_OBJECT_IDS), Params, LocalIDCallback);
}

void OnlineRealtimeEngine::DestroyEntity(SpaceEntity* Entity, CallbackHandler Callback)
{
    if (IsPrecached())
    {
        LogSystem->LogMsg(csp::common::LogLevel::Error, "Cannot destroy an entity in a precached realtime engine.");
        Callback(false);
        return;
    }

    const auto& Children = Entity->GetChildEntities()->ToArray();

    const std::function LocalCallback
        = [Callback, &LogSystem = this->LogSystem](const signalr::value& /*EntityMessage*/, const std::exception_ptr& Except)
    {
        try
        {
            if (Except)
            {
                std::rethrow_exception(Except);
            }
        }
        catch (const std::exception& e)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Error, fmt::format("Failed to destroy entity. Exception: {}", e.what()).c_str());
            Callback(false);
            return;
        }

        Callback(true);
    };

    std::vector<signalr::value> ObjectPatches;

    const std::vector<signalr::value> DeletionPatch { Entity->GetId(), static_cast<uint64_t>(MultiplayerConnectionInst->GetClientId()), true,
        std::vector<signalr::value> {
            false,
            signalr::value_type::null,
        },
        { } };

    ObjectPatches.push_back(signalr::value { DeletionPatch });

    // Move children to the root in the same patch
    for (size_t i = 0; i < Children.Size(); ++i)
    {
        const std::vector<signalr::value> ChildParentIdPatch { Children[i]->GetId(), static_cast<uint64_t>(MultiplayerConnectionInst->GetClientId()),
            false,
            std::vector<signalr::value> {
                true, // Update Parent
                signalr::value_type::null, // Move to root
            },
            { } };

        ObjectPatches.push_back(signalr::value { ChildParentIdPatch });
    }

    auto EntityComponents = Entity->GetComponents();
    auto Keys = EntityComponents->Keys();

    for (size_t i = 0; i < Keys->Size(); ++i)
    {
        auto EntityComponent = Entity->GetComponent((*Keys)[i]);
        EntityComponent->OnLocalDelete();
    }

    delete (Keys);

    RootHierarchyEntities.RemoveItem(Entity);

    RealtimeEngineUtils::LocalProcessChildUpdates(*this, RootHierarchyEntities, Entity);

    // We break the usual pattern of not considering local state to be true until we get the ack back from CHS here
    // and instead immediately delete the local view of the entity before issuing the delete for the remote view.
    // We do this so that clients can immediately respond to the deletion and avoid sending further updates for the
    // entity that has been scheduled for deletion.
    LocalDestroyEntity(Entity);

    const std::vector InvokeArguments = { signalr::value(ObjectPatches) };
    MultiplayerConnectionInst->GetSignalRConnection()->Invoke(
        MultiplayerConnectionInst->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::SEND_OBJECT_PATCHES), InvokeArguments, LocalCallback);
}

void OnlineRealtimeEngine::LocalDestroyEntity(SpaceEntity* Entity)
{
    if (Entity != nullptr)
    {
        if (Entity->GetEntityDestroyCallback() != nullptr)
        {
            Entity->GetEntityDestroyCallback()(true);
        }

        RemoveEntity(Entity);
    }
}

SpaceEntity* OnlineRealtimeEngine::FindSpaceEntity(const csp::common::String& InName)
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);
    return RealtimeEngineUtils::FindSpaceEntity(*this, InName);
}

SpaceEntity* OnlineRealtimeEngine::FindSpaceEntityById(uint64_t EntityId)
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);
    return RealtimeEngineUtils::FindSpaceEntityById(*this, EntityId);
}

SpaceEntity* OnlineRealtimeEngine::FindSpaceAvatar(const csp::common::String& InName)
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);
    return RealtimeEngineUtils::FindSpaceAvatar(*this, InName);
}

SpaceEntity* OnlineRealtimeEngine::FindSpaceObject(const csp::common::String& InName)
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);
    return RealtimeEngineUtils::FindSpaceObject(*this, InName);
}

void OnlineRealtimeEngine::SetRemoteEntityCreatedCallback(EntityCreatedCallback Callback)
{
    if (RemoteSpaceEntityCreatedCallback)
    {
        LogSystem->LogMsg(common::LogLevel::Warning, "RemoteSpaceEntityCreatedCallback has already been set. Previous callback overwritten.");
    }

    RemoteSpaceEntityCreatedCallback = std::move(Callback);
}

bool OnlineRealtimeEngine::AddEntityToSelectedEntities(csp::multiplayer::SpaceEntity* Entity)
{
    if (!SelectedEntities.Contains(Entity))
    {
        SelectedEntities.Append(Entity);
        return true;
    }
    return false;
}

bool OnlineRealtimeEngine::RemoveEntityFromSelectedEntities(csp::multiplayer::SpaceEntity* Entity)
{
    if (SelectedEntities.Contains(Entity))
    {
        SelectedEntities.RemoveItem(Entity);
        return true;
    }
    return false;
}

void OnlineRealtimeEngine::SetScriptLeaderReadyCallback(CallbackHandler Callback)
{
    if (ScriptSystemReadyCallback)
    {
        LogSystem->LogMsg(common::LogLevel::Warning, "ScriptLeaderReadyCallback has already been set. Previous callback overwritten.");
    }

    ScriptSystemReadyCallback = Callback;
}

void OnlineRealtimeEngine::SetOnElectedScopeLeaderCallback(ScopeLeaderCallback Callback) { OnElectedScopeLeaderCallback = Callback; }

void OnlineRealtimeEngine::SetOnVacatedAsScopeLeaderCallback(ScopeLeaderCallback Callback) { OnVacatedAsScopeLeaderCallback = Callback; }

namespace
{
    void FireRemoteSpaceEntityCreatedCallback(
        SpaceEntity* SpaceEntity, csp::multiplayer::EntityCreatedCallback RemoteSpaceEntityCreatedCallback, csp::common::LogSystem& LogSystem)
    {
        if (RemoteSpaceEntityCreatedCallback)
        {
            RemoteSpaceEntityCreatedCallback(SpaceEntity);
        }
        else
        {
            LogSystem.LogMsg(common::LogLevel::Warning,
                "Called RemoteSpaceEntityCreatedCallback without it being set! Call SetRemoteEntityCreatedCallback first!");
        }
    }
}

SpaceEntity* OnlineRealtimeEngine::CreateRemotelyRetrievedEntity(const signalr::value& EntityMessage)
{
    //  Create object message from signalr value
    mcs::ObjectMessage Message;
    SignalRDeserializer Deserializer { EntityMessage };

    try
    {
        Deserializer.ReadValue(Message);
    }
    catch (const std::exception& Exception)
    {
        LogSystem->LogMsg(csp::common::LogLevel::Error,
            fmt::format("Entity {}: Failed to deserialize object message, the source data is malformed. Reason: {}. The entity has not been created.",
                Message.GetId(), Exception.what())
                .c_str());

        return nullptr;
    }

    auto NewEntity = SpaceEntityStatePatcher::NewFromObjectMessage(Message, *this, *ComponentRegistry, *ScriptSystem, *LogSystem);

    std::scoped_lock EntitiesLocker(*EntitiesLock);
    return PendingAdds->emplace_back(NewEntity.release());
}

void OnlineRealtimeEngine::OnObjectMessage(const signalr::value& Params)
{
    // Params is an array of all params sent, so grab the first
    auto& EntityMessage = Params.as_array()[0];

    SpaceEntity* NewEntity = CreateRemotelyRetrievedEntity(EntityMessage);

    if (NewEntity)
    {
        FireRemoteSpaceEntityCreatedCallback(NewEntity, RemoteSpaceEntityCreatedCallback, *LogSystem);
    }
}

void OnlineRealtimeEngine::OnObjectPatch(const signalr::value& Params)
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);

    // Params is an array of all params sent, so grab the first
    auto& EntityMessage = Params.as_array()[0];

    PendingIncomingUpdates->emplace_back(new signalr::value(EntityMessage));
}

void OnlineRealtimeEngine::OnRequestToSendObject(const signalr::value& Params)
{
    const uint64_t EntityID = Params.as_array()[0].as_uinteger();

    // TODO: add ability to check for ID or get by ID from Entity List (maybe change to Map<EntityID, Entity> ?)
    if (SpaceEntity* MatchedEntity = FindSpaceEntityById(EntityID))
    {
        mcs::ObjectMessage Message = MatchedEntity->GetStatePatcher()->CreateObjectMessage();

        SignalRSerializer Serializer;
        Serializer.WriteValue(std::vector<mcs::ObjectMessage> { Message });

        const std::function LocalSendCallback
            = [this](const signalr::value&, const std::exception_ptr& Except) { HandleException(Except, "Failed to send server requested object."); };

        MultiplayerConnectionInst->GetSignalRConnection()->Invoke(
            MultiplayerConnectionInst->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::SEND_OBJECT_MESSAGE), Serializer.Get(),
            LocalSendCallback);
    }
    else
    {
        std::vector<signalr::value> const InvokeArguments = { EntityID };

        MultiplayerConnectionInst->GetSignalRConnection()->Invoke(
            MultiplayerConnectionInst->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::SEND_OBJECT_NOT_FOUND), InvokeArguments);
    }
}

void OnlineRealtimeEngine::OnElectedScopeLeader(const signalr::value& Params)
{
    // This could be nullptr if server-side leader election is enabled for the scope within the backend services, but turned off client-side by
    // calling DisableLeadershipElection. These checks could be removed if the election events were bound inside the ScopeLeadershipManager. However,
    // I decided to follow our standard pattern of binding to events once, inside the MultiplayerConnection initialization.
    if (LeaderElectionManager == nullptr)
    {
        return;
    }

    const std::vector<signalr::value> ParamsV = Params.as_array();

    const std::string ScopeId = ParamsV[0].as_string();
    const std::string UserId = ParamsV[1].as_string();
    const uint32_t ClientId = static_cast<uint32_t>(ParamsV[2].as_uinteger());

    LeaderElectionManager->OnElectedScopeLeader(ScopeId, ClientId);

    if (OnElectedScopeLeaderCallback)
    {
        OnElectedScopeLeaderCallback(ScopeId.c_str(), UserId.c_str());
    }
}

void OnlineRealtimeEngine::OnVacatedAsScopeLeader(const signalr::value& Params)
{
    // This could be nullptr if server-side leader election is enabled for the scope within the backend services, but turned off client-side by
    // calling DisableLeadershipElection. These checks could be removed if the election events were bound inside the ScopeLeadershipManager. However,
    // I decided to follow our standard pattern of binding to events once, inside the MultiplayerConnection initialization.
    if (LeaderElectionManager == nullptr)
    {
        return;
    }

    const std::vector<signalr::value> ParamsV = Params.as_array();

    const std::string ScopeId = ParamsV[0].as_string();
    const std::string UserId = ParamsV[1].as_string();

    LeaderElectionManager->OnVacatedAsScopeLeader(ScopeId);

    if (OnVacatedAsScopeLeaderCallback)
    {
        OnVacatedAsScopeLeaderCallback(ScopeId.c_str(), UserId.c_str());
    }
}

void OnlineRealtimeEngine::GetEntitiesPaged(int Skip, int Limit, const std::function<void(const signalr::value&, std::exception_ptr)>& Callback)
{
    std::vector<signalr::value> ParamsVec;
    ParamsVec.push_back(signalr::value(true)); // excludeClientOwned
    ParamsVec.push_back(signalr::value(true)); // includeClientOwnedPersistentObjects
    ParamsVec.push_back(signalr::value((uint64_t)Skip)); // skip
    ParamsVec.push_back(signalr::value((uint64_t)Limit)); // limit
    const auto Params = signalr::value(std::move(ParamsVec));

    MultiplayerConnectionInst->GetSignalRConnection()->Invoke(
        MultiplayerConnectionInst->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::PAGE_SCOPED_OBJECTS), Params, Callback);
}

std::function<void(const signalr::value&, std::exception_ptr)> OnlineRealtimeEngine::CreateRetrieveAllEntitiesCallback(
    int Skip, csp::common::EntityFetchCompleteCallback FetchCompleteCallback)
{
    const std::function Callback = [this, Skip, FetchCompleteCallback](const signalr::value& Result, std::exception_ptr Except)
    {
        if (HandleException(Except, "Failed to retrieve paged entities.") == false)
        {
            FetchCompleteCallback(0);
            return;
        }

        const auto& Results = Result.as_array();
        const auto& Items = Results[0].as_array();
        auto ItemTotalCount = Results[1].as_uinteger();

        for (const auto& EntityMessage : Items)
        {
            SpaceEntity* NewEntity = CreateRemotelyRetrievedEntity(EntityMessage);
            if (NewEntity != nullptr)
            {
                FireRemoteSpaceEntityCreatedCallback(NewEntity, RemoteSpaceEntityCreatedCallback, *LogSystem);
            }
        }

        int CurrentEntityCount = Skip + static_cast<int>(Items.size());

        if (static_cast<uint64_t>(CurrentEntityCount) < ItemTotalCount)
        {
            GetEntitiesPaged(CurrentEntityCount, ENTITY_PAGE_LIMIT, CreateRetrieveAllEntitiesCallback(CurrentEntityCount, FetchCompleteCallback));
        }
        else
        {
            FinishEntityFetch(CurrentEntityCount, FetchCompleteCallback);
        }
    };

    return Callback;
};

void OnlineRealtimeEngine::FinishEntityFetch(int EntityCount, const csp::common::EntityFetchCompleteCallback& FetchCompleteCallback)
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);
    // Ensure entity list is up to date
    ProcessPendingEntityOperations();

    RealtimeEngineUtils::InitialiseEntityScripts(Entities);
    EnableEntityTick = true;

    // This is a suboptimal fix. We shouldn't be doing much of the things we do here. Remember this is the
    // "Space has finished hydrating" call, when all the assets have been fetched. You can be in a space
    // and moving around before this.
    // Without this lock, calling "DisableLeadershipElection" after entering a space creates a race condition.
    // As this function can be called at any point after entering a space.

    std::scoped_lock LeaderElectionLocker(LeadershipElectionLock);

    if (IsLeaderElectionEnabled())
    {
        // For server-side leader election, we want to listen for script run requests from other clients.
        // We will receive these if we are the leader and another client modifies a script or sends an event.
        this->NetworkEventBus->ListenCustomNetworkEvent("CSPInternal::ScriptEvent", RemoteRunScriptMessage,
            [this](const csp::common::NetworkEventData& EventData) { this->OnRemoteRunScriptEvent(EventData.EventValues); });

        if (ScriptSystemReadyCallback)
        {
            ScriptSystemReadyCallback(true);
        }
    }
    else
    {
        // Leader election not enabled, set ourselves as the script owner.
        RealtimeEngineUtils::DetermineScriptOwners(Entities, GetMultiplayerConnectionInstance()->GetClientId());
    }

    if (FetchCompleteCallback)
    {
        FetchCompleteCallback(EntityCount);
    }
}

void OnlineRealtimeEngine::FetchAllEntitiesAndPopulateBuffers(
    const csp::common::String&, csp::common::EntityFetchStartedCallback FetchStartedCallback)
{
    if (PrecacheState.exchange(EPrecacheState::Live) == EPrecacheState::Precached)
    {
        FetchAndMergeNextPage(std::make_shared<FetchedEntities>(), EntityFetchCompleteCallback);
    }
    else
    {
        this->RetrieveAllEntities(EntityFetchCompleteCallback);
    }

    FetchStartedCallback();
}

// Entities accumulated across the pages of a fetch.
struct OnlineRealtimeEngine::FetchedEntities
{
    uint64_t Skip = 0;
    std::vector<mcs::ObjectMessage> Messages;
    std::unordered_set<uint64_t> SeenIds;
};

struct OnlineRealtimeEngine::PrecacheContext
{
    std::string ScopeId;
    CallbackHandler Callback;
    std::shared_ptr<FetchedEntities> Fetched = std::make_shared<FetchedEntities>();
};

bool OnlineRealtimeEngine::IsPrecached() const
{
    const EPrecacheState State = PrecacheState;
    return State == EPrecacheState::Precaching || State == EPrecacheState::Precached;
}

bool OnlineRealtimeEngine::IsPrecaching() const { return PrecacheState == EPrecacheState::Precaching; }

void OnlineRealtimeEngine::PrecacheFromScope(const csp::common::String& ScopeId, CallbackHandler Callback)
{
    if ((MultiplayerConnectionInst == nullptr) || (MultiplayerConnectionInst->GetSignalRConnection() == nullptr))
    {
        LogSystem->LogMsg(csp::common::LogLevel::Error, "Cannot precache without a multiplayer connection.");
        Callback(false);
        return;
    }

    EPrecacheState Expected = EPrecacheState::Empty;

    if (!PrecacheState.compare_exchange_strong(Expected, EPrecacheState::Precaching))
    {
        LogSystem->LogMsg(
            csp::common::LogLevel::Error, "Cannot precache a realtime engine that has already been precached or used to enter a space.");
        Callback(false);
        return;
    }

    auto Context = std::make_shared<PrecacheContext>();
    Context->ScopeId = ScopeId.c_str();
    Context->Callback = std::move(Callback);

    if (Context->ScopeId.empty())
    {
        FinishPrecache(*Context);
        return;
    }

    PrecacheNextPage(Context);
}

std::optional<bool> OnlineRealtimeEngine::ReadEntityPage(
    const signalr::value& Result, const std::exception_ptr& Except, bool PersistentOnly, FetchedEntities& OutFetched)
{
    if (!HandleException(Except, "Failed to retrieve paged entities."))
    {
        return std::nullopt;
    }

    try
    {
        const auto& Results = Result.as_array();
        const auto& Items = Results.at(0).as_array();
        const uint64_t ItemTotalCount = Results.at(1).as_uinteger();

        for (const auto& Item : Items)
        {
            mcs::ObjectMessage Message;

            try
            {
                SignalRDeserializer Deserializer { Item };
                Deserializer.ReadValue(Message);
            }
            catch (const std::exception& Exception)
            {
                // Matches CreateRemotelyRetrievedEntity, one malformed entity shouldn't stop the rest from loading.
                LogSystem->LogMsg(csp::common::LogLevel::Error,
                    fmt::format(
                        "Entity {}: Failed to deserialize object message, the source data is malformed. Reason: {}. The entity has been ignored.",
                        Message.GetId(), Exception.what())
                        .c_str());
                continue;
            }

            // The server orders pages by update time, so an entity modified between requests can be returned twice.
            if ((Message.GetIsPersistent() || !PersistentOnly) && OutFetched.SeenIds.insert(Message.GetId()).second)
            {
                OutFetched.Messages.push_back(std::move(Message));
            }
        }

        OutFetched.Skip += Items.size();

        // Check for an empty page too, the total can shrink between requests.
        return !Items.empty() && OutFetched.Skip < ItemTotalCount;
    }
    catch (const std::exception& Exception)
    {
        LogSystem->LogMsg(
            csp::common::LogLevel::Error, fmt::format("Unexpected response whilst fetching entities. Reason: {}", Exception.what()).c_str());
        return std::nullopt;
    }
}

void OnlineRealtimeEngine::PrecacheNextPage(const std::shared_ptr<PrecacheContext>& Context)
{
    // Unlike PageScopedObjects, which reads whichever scope the connection is currently in, this takes the scope explicitly.
    const std::vector<signalr::value> Params {
        signalr::value(Context->ScopeId),
        signalr::value(true), // excludeClientOwned
        signalr::value(true), // includeClientOwnedPersistentObjects
        signalr::value(Context->Fetched->Skip), // skip
        signalr::value(ENTITY_PAGE_LIMIT), // limit
    };

    const std::function OnPage = [this, Context](const signalr::value& Result, std::exception_ptr Except)
    {
        // Non-persistent entities (mostly avatars) belong to connected clients, and would be stale by the time we enter.
        const std::optional<bool> HasMore = ReadEntityPage(Result, Except, true, *Context->Fetched);

        if (!HasMore.has_value())
        {
            PrecacheState = EPrecacheState::Empty;
            Context->Callback(false);
        }
        else if (*HasMore)
        {
            PrecacheNextPage(Context);
        }
        else
        {
            FinishPrecache(*Context);
        }
    };

    MultiplayerConnectionInst->GetSignalRConnection()->Invoke(
        MultiplayerConnectionInst->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::PAGE_OBJECTS_IN_SCOPE), signalr::value(Params), OnPage);
}

std::vector<SpaceEntity*> OnlineRealtimeEngine::AddEntitiesFromMessages(const std::vector<const mcs::ObjectMessage*>& Messages)
{
    std::vector<SpaceEntity*> NewEntities;
    NewEntities.reserve(Messages.size());

    std::scoped_lock EntitiesLocker(*EntitiesLock);

    for (const auto* Message : Messages)
    {
        auto NewEntity = SpaceEntityStatePatcher::NewFromObjectMessage(*Message, *this, *ComponentRegistry, *ScriptSystem, *LogSystem);
        NewEntities.push_back(PendingAdds->emplace_back(NewEntity.release()));
    }

    // Moves the entities out of PendingAdds, and resolves the hierarchy.
    ProcessPendingEntityOperations();

    return NewEntities;
}

void OnlineRealtimeEngine::FinishPrecache(const PrecacheContext& Context)
{
    std::vector<const mcs::ObjectMessage*> Messages;
    for (const auto& Message : Context.Fetched->Messages)
    {
        Messages.push_back(&Message);
    }

    const std::vector<SpaceEntity*> NewEntities = AddEntitiesFromMessages(Messages);

    // Kept so that we can tell what has changed when we enter the space.
    PrecachedEntities = Context.Fetched;

    // EnableEntityTick is deliberately left false, and scripts uninitialised. Those should only happen once we're in the space.
    PrecacheState = EPrecacheState::Precached;

    if (RemoteSpaceEntityCreatedCallback)
    {
        for (SpaceEntity* Entity : NewEntities)
        {
            RemoteSpaceEntityCreatedCallback(Entity);
        }
    }

    Context.Callback(true);
}

void OnlineRealtimeEngine::FetchAndMergeNextPage(
    const std::shared_ptr<FetchedEntities>& Fetched, csp::common::EntityFetchCompleteCallback FetchCompleteCallback)
{
    const std::function OnPage = [this, Fetched, FetchCompleteCallback](const signalr::value& Result, std::exception_ptr Except)
    {
        const std::optional<bool> HasMore = ReadEntityPage(Result, Except, false, *Fetched);

        if (!HasMore.has_value())
        {
            // Same as when entering without a precache. The precached entities are left as they were.
            FetchCompleteCallback(0);
        }
        else if (*HasMore)
        {
            FetchAndMergeNextPage(Fetched, FetchCompleteCallback);
        }
        else
        {
            MergeIntoPrecachedEntities(*Fetched);
            FinishEntityFetch(static_cast<int>(Fetched->Messages.size()), FetchCompleteCallback);
        }
    };

    GetEntitiesPaged(static_cast<int>(Fetched->Skip), ENTITY_PAGE_LIMIT, OnPage);
}

/*
 * PROTOTYPE LIMITATIONS. Both need something in the space to change during the fetch, and are corrected by re-entering:
 *  - Live patches aren't queued until the merge is done. If one arrives after its entity's page was read, but the page contained some other change
 *    from the precache, then the older page is applied over the top of it. The entity is stale until it's next modified.
 *  - The server orders pages by update time, so modifying entities can cause others to be missed between pages. We'll wrongly remove those. To be
 *    sure that an entity has gone, we'd have to fetch again.
 */
void OnlineRealtimeEngine::MergeIntoPrecachedEntities(const FetchedEntities& Fetched)
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);

    // Include anything that arrived live during the fetch.
    ProcessPendingEntityOperations();

    const std::shared_ptr<FetchedEntities> Precached = std::exchange(PrecachedEntities, nullptr);
    std::unordered_map<uint64_t, const mcs::ObjectMessage*> PrecachedMessages;
    for (const auto& Message : Precached->Messages)
    {
        PrecachedMessages.emplace(Message.GetId(), &Message);
    }

    // 1. Add new entities. First, as existing entities may have been moved underneath them.
    std::vector<const mcs::ObjectMessage*> NewMessages;
    for (const auto& Message : Fetched.Messages)
    {
        // If we already have the entity, then it was created live. If it was precached but we don't have it, then it was deleted live.
        if (PrecachedMessages.count(Message.GetId()) == 0 && FindSpaceEntityById(Message.GetId()) == nullptr)
        {
            NewMessages.push_back(&Message);
        }
    }

    for (SpaceEntity* Entity : AddEntitiesFromMessages(NewMessages))
    {
        FireRemoteSpaceEntityCreatedCallback(Entity, RemoteSpaceEntityCreatedCallback, *LogSystem);
    }

    // 2. Update entities that have changed. Nothing is called for those that haven't, so clients have no reason to touch them.
    for (const auto& Message : Fetched.Messages)
    {
        const auto PrecachedIt = PrecachedMessages.find(Message.GetId());
        SpaceEntity* Entity = FindSpaceEntityById(Message.GetId());

        if (PrecachedIt != PrecachedMessages.end() && Entity != nullptr && !(Message == *PrecachedIt->second))
        {
            ApplyChangesSincePrecache(*Entity, *PrecachedIt->second, Message);
        }
    }

    // 3. Remove entities that have gone. Only those that were precached, as avatars or other entities may have been created since we entered.
    std::vector<uint64_t> RemovedIds;
    for (const auto& Message : Precached->Messages)
    {
        if (Fetched.SeenIds.count(Message.GetId()) == 0)
        {
            RemovedIds.push_back(Message.GetId());
        }
    }

    RemoveEntitiesLocally(RemovedIds);
}

void OnlineRealtimeEngine::RemoveEntitiesLocally(const std::vector<uint64_t>& Ids)
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);

    std::vector<std::pair<size_t, uint64_t>> DepthsAndIds;
    for (const uint64_t Id : Ids)
    {
        if (const SpaceEntity* Entity = FindSpaceEntityById(Id))
        {
            size_t Depth = 0;
            for (const SpaceEntity* Parent = Entity->GetParentEntity(); Parent != nullptr; Parent = Parent->GetParentEntity())
            {
                ++Depth;
            }

            DepthsAndIds.emplace_back(Depth, Id);
        }
    }

    // Deepest first, so that we never delete an entity that a child still points to.
    std::sort(DepthsAndIds.begin(), DepthsAndIds.end(), std::greater<> { });

    for (const auto& [Depth, Id] : DepthsAndIds)
    {
        if (SpaceEntity* Entity = FindSpaceEntityById(Id))
        {
            // Any children left at this point aren't being removed, move them to the root as DestroyEntity does.
            RealtimeEngineUtils::LocalProcessChildUpdates(*this, RootHierarchyEntities, Entity);
            LocalDestroyEntity(Entity);
            ProcessPendingEntityOperations();
        }
    }
}

bool OnlineRealtimeEngine::HasFetchedEntities() const { return PrecacheState == EPrecacheState::Live && EnableEntityTick; }

void OnlineRealtimeEngine::ReturnToPrecached(CallbackHandler Callback)
{
    std::vector<SpaceEntity*> OwnedEntities;
    std::vector<uint64_t> OtherIds;

    // Counts the removals that we're waiting on, plus one for this function.
    auto NumPending = std::make_shared<std::atomic<size_t>>(1);
    auto AllSucceeded = std::make_shared<std::atomic<bool>>(true);
    const auto OnRemoved = [NumPending, AllSucceeded, Callback](bool Success)
    {
        if (!Success)
        {
            *AllSucceeded = false;
        }

        if (--*NumPending == 0)
        {
            Callback(*AllSucceeded);
        }
    };

    {
        // Same order as TickEntityScripts.
        std::scoped_lock TickEntitiesLocker(*TickEntitiesLock);
        std::scoped_lock EntitiesLocker(*EntitiesLock);

        EnableEntityTick = false;

        // Send everything that's waiting, as we won't be able to once we've left.
        for (SpaceEntity* Entity : TickUpdateEntities)
        {
            QueueEntityUpdate(Entity);
        }
        TickUpdateEntities.clear();

        const bool WasRateLimited = std::exchange(EntityPatchRateLimitEnabled, false);
        ProcessPendingEntityOperations();
        EntityPatchRateLimitEnabled = WasRateLimited;

        for (SpaceEntity* Entity : Entities)
        {
            if (Entity->GetIsTransient())
            {
                if (Entity->GetOwnerId() == MultiplayerConnectionInst->GetClientId())
                {
                    OwnedEntities.push_back(Entity);
                }
                else
                {
                    OtherIds.push_back(Entity->GetId());
                }
            }
        }

        *NumPending += OwnedEntities.size();
        for (SpaceEntity* Entity : OwnedEntities)
        {
            DestroyEntity(Entity, OnRemoved);
        }

        RemoveEntitiesLocally(OtherIds);
        ProcessPendingEntityOperations();

        // Also stops listening for scripts to run, so that the next engine is able to.
        DisableLeaderElection();

        for (SpaceEntity* Entity : Entities)
        {
            if (EntityScript& Script = Entity->GetScript(); Script.HasEntityScriptComponent())
            {
                // Clears everything that the script has set up. It's run again if we re-enter.
                Script.OnSourceChanged(Script.GetScriptSource());
            }
        }

        // We don't have the server's messages for changes that arrived as patches, so build what they'd be from the entities.
        PrecachedEntities = std::make_shared<FetchedEntities>();
        for (const SpaceEntity* Entity : Entities)
        {
            MCSComponentPacker Packer;

            for (const auto& Property : const_cast<SpaceEntity*>(Entity)->CreateReplicatedProperties())
            {
                Packer.WriteValue(Property.GetKey(), Property.Get());
            }

            const std::unique_ptr<const common::Array<uint16_t>> ComponentIds { Entity->GetComponents()->Keys() };
            for (const uint16_t Id : *ComponentIds)
            {
                Packer.WriteValue(Id, const_cast<SpaceEntity*>(Entity)->GetComponent(Id));
            }

            PrecachedEntities->SeenIds.insert(Entity->GetId());
            PrecachedEntities->Messages.emplace_back(Entity->GetId(), static_cast<uint64_t>(Entity->GetEntityType()), Entity->GetIsTransferable(),
                Entity->GetIsPersistent(), Entity->GetOwnerId(), common::Convert(Entity->GetParentId()), Packer.GetComponents());
        }

        PrecacheState = EPrecacheState::Precached;
    }

    OnRemoved(true);
}

namespace
{
    // Whether applying New over the top of Old would do nothing. They may not be identical, as Old can come from ReturnToPrecached rather than from
    // the server. That uses different integer types, and includes properties that the server doesn't know about because they've never been set.
    bool ComponentDataMatches(const mcs::ItemComponentData& Old, const mcs::ItemComponentData& New)
    {
        if (Old == New)
        {
            return true;
        }

        using PropertyMap = std::map<uint16_t, mcs::ItemComponentData>;
        const auto* OldProperties = std::get_if<PropertyMap>(&Old.GetValue());
        const auto* NewProperties = std::get_if<PropertyMap>(&New.GetValue());

        if (OldProperties == nullptr && NewProperties == nullptr)
        {
            return ToReplicatedValue(Old) == ToReplicatedValue(New);
        }

        if (OldProperties == nullptr || NewProperties == nullptr)
        {
            return false;
        }

        return std::all_of(NewProperties->begin(), NewProperties->end(),
            [OldProperties](const auto& Property)
            {
                const auto OldIt = OldProperties->find(Property.first);
                return OldIt != OldProperties->end() && ComponentDataMatches(OldIt->second, Property.second);
            });
    }
}

void OnlineRealtimeEngine::ApplyChangesSincePrecache(SpaceEntity& Entity, const mcs::ObjectMessage& Old, const mcs::ObjectMessage& New)
{
    using ComponentMap = std::map<uint16_t, mcs::ItemComponentData>;

    constexpr auto ScriptSourceKey = static_cast<uint16_t>(ScriptComponentPropertyKeys::ScriptSource);
    const auto GetProperties = [](const mcs::ItemComponentData& Component) { return std::get<ComponentMap>(Component.GetValue()); };
    const auto GetTypeId = [](const ComponentMap& Properties) { return std::get<uint64_t>(Properties.at(COMPONENT_KEY_COMPONENTTYPE).GetValue()); };
    const auto HasComponent = [&Entity](uint16_t Id) { return Entity.GetComponents()->HasKey(Id); };

    const ComponentMap OldComponents = Old.GetComponents().value_or(ComponentMap { });
    const ComponentMap NewComponents = New.GetComponents().value_or(ComponentMap { });

    // An update with a different type is treated as a deletion, see AddComponentFromItemComponentDataPatch.
    const mcs::ItemComponentData Deletion { ComponentMap {
        { COMPONENT_KEY_COMPONENTTYPE, mcs::ItemComponentData { static_cast<uint64_t>(ComponentType::Delete) } } } };

    ComponentMap Deletions;
    ComponentMap Updates;
    std::map<uint16_t, csp::common::ReplicatedValue> ScriptSources;

    for (const auto& [Id, Component] : OldComponents)
    {
        if (Id < COMPONENT_KEY_END_COMPONENTS && NewComponents.count(Id) == 0 && HasComponent(Id))
        {
            Deletions.emplace(Id, Deletion);
        }
    }

    for (const auto& [Id, Component] : NewComponents)
    {
        const auto OldIt = OldComponents.find(Id);
        if (OldIt != OldComponents.end() && ComponentDataMatches(OldIt->second, Component))
        {
            continue;
        }

        if (Id >= COMPONENT_KEY_END_COMPONENTS)
        {
            // An entity property, such as position.
            Updates.emplace(Id, Component);
            continue;
        }

        ComponentMap Properties = GetProperties(Component);
        const uint64_t TypeId = GetTypeId(Properties);

        // We've already discarded this component because we don't know its type. ReturnToPrecached can't include those.
        if (OldIt == OldComponents.end() && ComponentRegistry->Find(TypeId) == nullptr && Entity.DiscardedComponentIds.count(Id) > 0)
        {
            continue;
        }

        // Ids are reused, so this may be an unrelated component to the one we have.
        if (HasComponent(Id) && Entity.GetComponent(Id)->GetTypeId() != TypeId)
        {
            Deletions.emplace(Id, Deletion);
        }

        if (TypeId == static_cast<uint64_t>(ComponentType::Delete))
        {
            continue;
        }

        // Patching the source would run the script immediately, and then FinishEntityFetch would run it again. Set it separately.
        if (TypeId == static_cast<uint64_t>(ComponentType::ScriptData) && Properties.count(ScriptSourceKey) > 0)
        {
            ScriptSources.emplace(Id, ToReplicatedValue(Properties[ScriptSourceKey]));
            Properties.erase(ScriptSourceKey);
        }

        Updates.emplace(Id, mcs::ItemComponentData { Properties });
    }

    const auto SetScriptSources = [&]()
    {
        for (const auto& [Id, Source] : ScriptSources)
        {
            if (HasComponent(Id) && Entity.GetComponent(Id)->GetComponentType() == ComponentType::ScriptData)
            {
                // Deliberately not the ScriptSpaceComponent override, which is what runs the script.
                Entity.GetComponent(Id)->ComponentBase::SetPropertyFromPatch(ScriptSourceKey, Source);
            }
        }
    };

    // Patches always set the owner and parent. If they haven't changed since the precache then use the current ones, as they may have changed live.
    const uint64_t OwnerId = Old.GetOwnerId() == New.GetOwnerId() ? Entity.GetOwnerId() : New.GetOwnerId();
    const bool ParentChanged = Old.GetParentId() != New.GetParentId();
    const std::optional<uint64_t> ParentId = ParentChanged ? New.GetParentId() : common::Convert(Entity.GetParentId());

    if (!Deletions.empty())
    {
        Entity.GetStatePatcher()->ApplyPatchFromObjectPatch(
            mcs::ObjectPatch { Entity.GetId(), Entity.GetOwnerId(), false, false, common::Convert(Entity.GetParentId()), Deletions });
    }

    if (Updates.empty() && !ParentChanged && OwnerId == Entity.GetOwnerId())
    {
        return;
    }

    // Before the patch, so that the update callback sees the new source. After, for components that the patch adds.
    SetScriptSources();
    Entity.GetStatePatcher()->ApplyPatchFromObjectPatch(mcs::ObjectPatch { Entity.GetId(), OwnerId, false, ParentChanged, ParentId, Updates });
    SetScriptSources();
}

void OnlineRealtimeEngine::LockEntityUpdate() { EntitiesLock->lock(); }

bool OnlineRealtimeEngine::TryLockEntityUpdate() { return EntitiesLock->try_lock(); }

void OnlineRealtimeEngine::UnlockEntityUpdate() { EntitiesLock->unlock(); }

csp::multiplayer::SpaceEntityStatePatcher* OnlineRealtimeEngine::MakeStatePatcher(csp::multiplayer::SpaceEntity& SpaceEntity) const
{
    return new SpaceEntityStatePatcher(LogSystem, SpaceEntity);
}

ModifiableStatus OnlineRealtimeEngine::IsEntityModifiable(const csp::multiplayer::SpaceEntity* SpaceEntity) const
{
    // This should definitely be true at this point, but be defensive.
    assert(SpaceEntity->GetStatePatcher() != nullptr);

    // In order to unlock an entity, we need to modify it.
    // So we need to check if we are about to unlock the entity, and treat it as modifiabe if so, otherwise we cannot unlock a locked entity.
    // Note : This will stop working if we ever add another lock type
    const bool AboutToUnlock = SpaceEntity->GetStatePatcher()->GetDirtyProperties().count(SpaceEntityComponentKey::LockType) > 0;
    if (SpaceEntity->GetLockType() == LockType::UserAgnostic && !AboutToUnlock)
    {
        return ModifiableStatus::EntityLocked;
    }

    // If the entity isn't owned by this client, and ownership cannot be transfered, then we cannot modify this entity.
    if (SpaceEntity->GetOwnerId() != GetMultiplayerConnectionInstance()->GetClientId() && SpaceEntity->GetIsTransferable() == false)
    {
        return ModifiableStatus::EntityNotOwnedAndUntransferable;
    }

    return ModifiableStatus::Modifiable;
}

void OnlineRealtimeEngine::RetrieveAllEntities(csp::common::EntityFetchCompleteCallback FetchCompleteCallback)
{
    if ((MultiplayerConnectionInst == nullptr) || (MultiplayerConnectionInst->GetSignalRConnection() == nullptr))
    {
        return;
    }

    GetEntitiesPaged(
        0, ENTITY_PAGE_LIMIT, CreateRetrieveAllEntitiesCallback(0, FetchCompleteCallback)); // Get at most ENTITY_PAGE_LIMIT entities at a time
}

void OnlineRealtimeEngine::LocalDestroyAllEntities()
{
    OnlineRealtimeEngine::LockEntityUpdate();

    const auto NumEntities = OnlineRealtimeEngine::GetNumEntities();

    for (size_t i = 0; i < NumEntities; ++i)
    {
        SpaceEntity* Entity = OnlineRealtimeEngine::GetEntityByIndex(i);

        // We automatically invoke SignalR deletion for all transient entities that were owned by this local client
        // as these are only ever valid for a single connected session
        if (Entity->GetIsTransient() && Entity->GetOwnerId() == GetMultiplayerConnectionInstance()->GetClientId())
        {
            OnlineRealtimeEngine::DestroyEntity(Entity, [](bool /*Ok*/) { });
        }
        // Otherwise we clear up all all locally represented entities
        else
        {
            LocalDestroyEntity(Entity);
        }

        delete (Entity);
    }

    Entities.Clear();
    Objects.Clear();
    Avatars.Clear();
    RootHierarchyEntities.Clear();

    // Clear adds/removes, we don't want to mutate if we're cleaning everything else.
    PendingAdds->clear();
    PendingRemoves->clear();
    PendingIncomingUpdates->clear();

    OnlineRealtimeEngine::UnlockEntityUpdate();
}

void OnlineRealtimeEngine::QueueEntityUpdate(SpaceEntity* EntityToUpdate)
{
    // Every engine is ticked whilst the shared connection is alive, so without this we'd send patches for a space we aren't in.
    if (IsPrecached())
    {
        LogSystem->LogMsg(csp::common::LogLevel::Warning, "Entity update dropped, the realtime engine is precached and has not entered its space.");
        return;
    }

    // If we have nothing to update, don't allow a patch to be sent.
    if (!EntityToUpdate->GetStatePatcher()->HasPendingPatch())
    {
        // TODO: consider making this a callback that informs the user what the status of the request is 'Success, SignalRException, NoChanges',
        // etc.
        return;
    }

    // Ensure we can modify the entity. The criteria for this can be found on the specific RealtimeEngine::IsEntityModifiable overloads.
    ModifiableStatus Modifiable = EntityToUpdate->IsModifiable();
    if (Modifiable != ModifiableStatus::Modifiable)
    {
        if (LogSystem != nullptr)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Warning,
                fmt::format("Failed to queue entity update: {0}. Entity name: {1}", RealtimeEngineUtils::ModifiableStatusToString(Modifiable),
                    EntityToUpdate->GetName())
                    .c_str());
        }

        return;
    }

    // Note that calling Queue many times will be ignored by this emplace call, but may have performance impact in some situations.
    // TODO: consider enabling clients to queue at sensible rates by exposing update rates/next update callbacks/timings.
    PendingOutgoingUpdateUniqueSet->emplace(EntityToUpdate);
}

void OnlineRealtimeEngine::RemoveEntity(SpaceEntity* EntityToRemove)
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);
    PendingRemoves->emplace_back(EntityToRemove);

    // Remove from the unique set to indicate it could be queued again if needed.
    PendingOutgoingUpdateUniqueSet->erase(EntityToRemove);
}

void OnlineRealtimeEngine::TickEntities()
{
    ProcessPendingEntityOperations();

    if (EnableEntityTick)
    {
        // If this is an online engine with leadership election enabled, then only the script leader may run scripts.
        // If there is no leadership election, then we assume all clients may run scripts.
        bool CanRunScripts = IsLocalClientLeader();

        if (CanRunScripts)
        {
            LastTickTime = RealtimeEngineUtils::TickEntityScripts(*TickEntitiesLock, Entities, LastTickTime);
        }
        else
        {
            LastTickTime = std::chrono::system_clock::now();
        }

        if (LeaderElectionManager)
        {
            // If we are using server-side leader election, we need to send heartbeats if we are the leader of any scopes.
            LeaderElectionManager->SendHeartbeatIfElectedScopeLeader();
        }
    }

    {
        std::scoped_lock TickEntitiesLocker(*TickEntitiesLock);

        // Remove any duplicate Entities
        constexpr std::less<SpaceEntity*> PointCmp;
        TickUpdateEntities.sort(PointCmp);
        TickUpdateEntities.unique(PointCmp);

        for (const auto Entity : TickUpdateEntities)
        {
            QueueEntityUpdate(Entity);
        }

        TickUpdateEntities.clear();
    }
}

void OnlineRealtimeEngine::RegisterDefaultScope(const std::string& ScopeId, const std::optional<uint32_t>& LeaderId)
{
    if (IsLeaderElectionEnabled())
    {
        LeaderElectionManager->RegisterScope(ScopeId, LeaderId);
        DefaultScopeId = ScopeId.c_str();
    }
    else
    {
        LogSystem->LogMsg(csp::common::LogLevel::Warning, "Tried to register scope when server-side leader election was disabled");
    }
}

void OnlineRealtimeEngine::__AssumeScopeLeadership(const std::string& ScopeId, std::function<void(bool)> Callback)
{
    auto CB = [this, Callback](signalr::value, std::exception_ptr E)
    {
        if (E)
        {
            try
            {
                std::rethrow_exception(E);
            }
            catch (const std::exception& Exception)
            {
                LogSystem->LogMsg(csp::common::LogLevel::Error,
                    fmt::format("OnlineRealtimeEngine::__AssumeScopeLeadership Failed to send AssumeScopeLeadership with error: {}", Exception.what(),
                        Exception.what())
                        .c_str());
            }
            catch (...)
            {
                LogSystem->LogMsg(csp::common::LogLevel::Error,
                    "OnlineRealtimeEngine::__AssumeScopeLeadership Failed to send AssumeScopeLeadership with an unknown error.");
            }

            Callback(false);
        }
        else
        {
            Callback(true);
        }
    };

    std::vector<signalr::value> Params;
    Params.push_back({ ScopeId });

    MultiplayerConnectionInst->GetSignalRConnection()->Invoke(
        MultiplayerConnectionInst->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::ASSUME_SCOPE_LEADERSHIP), signalr::value { Params }, CB);
}

bool OnlineRealtimeEngine::EntityIsInRootHierarchy(SpaceEntity* Entity)
{
    for (size_t i = 0; i < RootHierarchyEntities.Size(); ++i)
    {
        if (RootHierarchyEntities[i]->GetId() == Entity->GetId())
        {
            return true;
        }
    }

    return false;
}

void OnlineRealtimeEngine::OnRemoteRunScriptEvent(const csp::common::Array<csp::common::ReplicatedValue>& Data)
{
    // @Note This needs to be kept in sync with any changes to message format
    const int64_t ContextId = static_cast<int64_t>(Data[0].GetInt());
    const csp::common::String& ScriptText = Data[1].GetString();

    LogSystem->LogMsg(csp::common::LogLevel::VeryVerbose,
        fmt::format("OnRemoteRunScriptEvent called. ContextId={0}, Script={1}", ContextId, ScriptText.c_str()).c_str());

    if (LeaderElectionManager->IsLocalClientLeader(DefaultScopeId.c_str()))
    {
        // This call may result in a QuickJS exception being thrown, in which case an error will be logged and the exception safely freed.
        ScriptSystem->RunScript(ContextId, ScriptText);
    }
    else
    {
        LogSystem->LogMsg(csp::common::LogLevel::Error,
            fmt::format("Client {} has received remote script event but is not the Leader", MultiplayerConnectionInst->GetClientId()).c_str());
    }
}

void OnlineRealtimeEngine::SendRemoteRunScriptEvent(uint32_t TargetClientId, int64_t ContextId, const csp::common::String& ScriptText)
{
    const MultiplayerConnection::ErrorCodeCallbackHandler SignalRCallback = [&LogSystem = this->LogSystem](ErrorCode Error)
    {
        if (Error != ErrorCode::None)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Error, "SendRemoteRunScriptEvent: SignalR connection: Error");
        }
    };

    LogSystem->LogMsg(csp::common::LogLevel::VeryVerbose,
        fmt::format("SendRemoteRunScriptEvent Target={0} ContextId={1} Script='{2}'", TargetClientId, ContextId, ScriptText).c_str());

    NetworkEventBus->SendNetworkEventToClient(RemoteRunScriptMessage,
        { csp::common::ReplicatedValue(ContextId), csp::common::ReplicatedValue(ScriptText) }, TargetClientId, SignalRCallback);
}

void OnlineRealtimeEngine::ClaimScriptOwnershipFromClient(uint64_t ClientId)
{
    for (size_t i = 0; i < Entities.Size(); ++i)
    {
        if (Entities[i]->GetScript().GetOwnerId() == ClientId)
        {
            RealtimeEngineUtils::ClaimScriptOwnership(Entities[i], GetMultiplayerConnectionInstance()->GetClientId());
        }
    }
}

bool OnlineRealtimeEngine::IsLocalClientLeader() const
{
    if (IsLeaderElectionEnabled() == false)
    {
        return true;
    }

    return LeaderElectionManager->IsLocalClientLeader(DefaultScopeId.c_str());
}

void OnlineRealtimeEngine::ClaimScriptOwnership(SpaceEntity* Entity) const
{
    RealtimeEngineUtils::ClaimScriptOwnership(Entity, GetMultiplayerConnectionInstance()->GetClientId());
}

void OnlineRealtimeEngine::EnableLeaderElection()
{
    DisableLeaderElection();

    std::scoped_lock LeaderElectionLocker(LeadershipElectionLock);

    LeaderElectionManager = std::make_unique<multiplayer::ScopeLeadershipManager>(*MultiplayerConnectionInst, *LogSystem);
}

void OnlineRealtimeEngine::DisableLeaderElection()
{
    std::scoped_lock LeaderElectionLocker(LeadershipElectionLock);

    if (LeaderElectionManager != nullptr)
    {
        /*
         * This isn't true safety. In threaded destruction contexts, there is still a window where
         * this remains unsynchronized. Doing this guard closes the window significantly however until we
         * can actually sort out our initialization and de-initialization to make them bulletproof
         *
         * We looked at removing this as part of OF-1920 - However, it would be unsafe to do so.
         * Instead we will address this as part of OF-1912
         */
        if (csp::CSPFoundation::GetIsInitialised())
        {
            NetworkEventBus->StopListenCustomNetworkEvent("CSPInternal::ScriptEvent", RemoteRunScriptMessage);
        }

        LeaderElectionManager.reset(nullptr);
    }
}

bool OnlineRealtimeEngine::IsLeaderElectionEnabled() const { return LeaderElectionManager.get() != nullptr; }

uint32_t OnlineRealtimeEngine::GetLeaderId() const
{
    std::optional<uint32_t> LeaderId = LeaderElectionManager->GetLeaderClientId(DefaultScopeId.c_str());
    return LeaderId.has_value() ? *LeaderId : 0;
}

bool OnlineRealtimeEngine::GetEntityPatchRateLimitEnabled() const { return EntityPatchRateLimitEnabled; }

void OnlineRealtimeEngine::SetEntityPatchRateLimitEnabled(bool Enabled) { EntityPatchRateLimitEnabled = Enabled; }

const csp::common::List<SpaceEntity*>* OnlineRealtimeEngine::GetRootHierarchyEntities() const { return &RootHierarchyEntities; }

void OnlineRealtimeEngine::ResolveEntityHierarchy(csp::multiplayer::SpaceEntity* Entity)
{
    RealtimeEngineUtils::ResolveEntityHierarchy(*this, RootHierarchyEntities, Entity);
}

async::task<void> OnlineRealtimeEngine::RefreshMultiplayerConnectionToEnactScopeChange(csp::common::String SpaceId)
{

    // Unfortunately we have to stop listening in order for our scope change to take effect, then start again once done.
    // This hopefully will change in a future version when CHS support it.
    return MultiplayerConnectionInst->StopListening()
        .then(multiplayer::continuations::UnwrapSignalRResultOrThrow<false>())
        .then(async::inline_scheduler(), [this, SpaceId]() { return MultiplayerConnectionInst->SetScopes(SpaceId); })
        .then(multiplayer::continuations::UnwrapSignalRResultOrThrow<false>())
        .then(async::inline_scheduler(), [this]() { return MultiplayerConnectionInst->StartListening(); })
        .then(multiplayer::continuations::UnwrapSignalRResultOrThrow<false>());
}

bool OnlineRealtimeEngine::CheckIfWeShouldRunScriptsLocally() const
{
    if (!IsLeaderElectionEnabled())
    {
        // Retain existing behavior if feature disabled
        // (Run scripts locally if client is object owner)
        return true;
    }

    return LeaderElectionManager->IsLocalClientLeader(DefaultScopeId.c_str());
}

void OnlineRealtimeEngine::RunScriptRemotely(int64_t ContextId, const csp::common::String& ScriptText)
{
    // Run script on a remote leader...
    LogSystem->LogMsg(csp::common::LogLevel::VeryVerbose, fmt::format("OnlineRealtimeEngine::RunScriptRemotely Script='{}'", ScriptText).c_str());

    std::optional<uint32_t> LeaderId = LeaderElectionManager->GetLeaderClientId(DefaultScopeId.c_str());

    if (LeaderId.has_value())
    {
        SendRemoteRunScriptEvent(*LeaderId, ContextId, ScriptText);
    }
    else
    {
        LogSystem->LogMsg(csp::common::LogLevel::Error,
            "OnlineRealtimeEngine::RunScriptRemotely failed due to receiving a script run event for a scope it is not the leader of.");
    }
}

size_t OnlineRealtimeEngine::GetNumEntities() const
{
    std::scoped_lock<std::recursive_mutex> EntitiesLocker(*EntitiesLock);
    return Entities.Size();
}

size_t OnlineRealtimeEngine::GetNumAvatars() const
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);
    return Avatars.Size();
}

size_t OnlineRealtimeEngine::GetNumObjects() const
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);
    return Objects.Size();
}

SpaceEntity* OnlineRealtimeEngine::GetEntityByIndex(const size_t EntityIndex)
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);
    return Entities[EntityIndex];
}

SpaceEntity* OnlineRealtimeEngine::GetAvatarByIndex(const size_t AvatarIndex)
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);
    return Avatars[AvatarIndex];
}

SpaceEntity* OnlineRealtimeEngine::GetObjectByIndex(const size_t ObjectIndex)
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);
    return Objects[ObjectIndex];
}

const csp::common::List<SpaceEntity*>* OnlineRealtimeEngine::GetAllEntities() const { return &Entities; }

void OnlineRealtimeEngine::SendPatches(const csp::common::List<SpaceEntity*> PendingEntities)
{
    const std::function LocalCallback = [&LogSystem = this->LogSystem](const signalr::value& /*Result*/, const std::exception_ptr& Except)
    {
        try
        {
            if (Except)
            {
                std::rethrow_exception(Except);
            }
        }
        catch (const std::exception& e)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Error,
                fmt::format("Failed to send list of entity update due to a signalr exception! Exception: {}", e.what()).c_str());
        }
    };

    std::vector<mcs::ObjectPatch> Patches;
    SignalRSerializer Serializer;

    for (size_t i = 0; i < PendingEntities.Size(); ++i)
    {
        Patches.push_back(PendingEntities[i]->GetStatePatcher()->CreateObjectPatch());
    }

    // We are writing multiple patches, so we need an additional nested array.
    Serializer.StartWriteArray();
    {
        Serializer.WriteValue(Patches);
    }
    Serializer.EndWriteArray();

    MultiplayerConnectionInst->GetSignalRConnection()->Invoke(
        MultiplayerConnectionInst->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::SEND_OBJECT_PATCHES), Serializer.Get(), LocalCallback);
}

void OnlineRealtimeEngine::ProcessPendingEntityOperations()
{
    std::scoped_lock EntitiesLocker(*EntitiesLock);
    csp::common::List<SpaceEntity*> PendingEntities;
    // we run pending entity operations in a specific order
    // 1 - flush pending adds - we do this first to ensure any attempts to apply updates after are successful
    // 2 - flush pending updates - first the local representation, then the remote representation (with rate limiting)
    // 3 - flush pending removes - we do this last so any pending updates can still mutate state on entities that are pending removal

    // adds
    std::unordered_set<SpaceEntity*> AddedEntities;
    while (PendingAdds->empty() == false)
    {
        SpaceEntity* PendingAddEntity = PendingAdds->front();

        // we only want to add an entity once, even though a client could have queued it for updates multiple times
        if (AddedEntities.find(PendingAddEntity) == AddedEntities.end())
        {
            AddPendingEntity(PendingAddEntity);
            AddedEntities.emplace(PendingAddEntity);

            ResolveEntityHierarchy(PendingAddEntity);
        }
        PendingAdds->pop_front();
    }

    // local updates
    while (PendingIncomingUpdates->empty() == false)
    {
        ApplyIncomingPatch(PendingIncomingUpdates->front());
        PendingIncomingUpdates->pop_front();
    }

    // remote updates
    {
        for (auto it = PendingOutgoingUpdateUniqueSet->begin(); it != PendingOutgoingUpdateUniqueSet->end();)
        {
            SpaceEntity* PendingEntity = *it;

            const milliseconds CurrentTime = duration_cast<milliseconds>(system_clock::now().time_since_epoch());

            if (CurrentTime - PendingEntity->GetTimeOfLastPatch() >= EntityPatchRate || !EntityPatchRateLimitEnabled)
            {
                // Ensure we can modify the entity. The criteria for this can be found on the specific RealtimeEngine::IsEntityModifiable overloads.
                ModifiableStatus Modifiable = PendingEntity->IsModifiable();
                if (Modifiable != ModifiableStatus::Modifiable)
                {
                    if (LogSystem != nullptr)
                    {
                        LogSystem->LogMsg(csp::common::LogLevel::Warning,
                            fmt::format("Failed to send patch for entity: {0}. Entity name: {1}",
                                RealtimeEngineUtils::ModifiableStatusToString(Modifiable), PendingEntity->GetName())
                                .c_str());
                    }

                    it = PendingOutgoingUpdateUniqueSet->erase(it);
                    continue;
                }

                // since we are aiming to mutate the data for this entity remotely, we need to claim ownership over it
                PendingEntity->SetOwnerId(MultiplayerConnectionInst->GetClientId());
                RealtimeEngineUtils::ClaimScriptOwnership(PendingEntity, GetMultiplayerConnectionInstance()->GetClientId());

                PendingEntities.Append(PendingEntity);

                if (PendingEntity->GetStatePatcher()->GetEntityPatchSentCallback() != nullptr)
                {
                    PendingEntity->GetStatePatcher()->CallEntityPatchSentCallback(true);
                }

                PendingEntity->GetStatePatcher()->SetTimeOfLastPatch(CurrentTime);
                it = PendingOutgoingUpdateUniqueSet->erase(it);
            }
            else
            {
                if (LogSystem != nullptr)
                {
                    LogSystem->LogMsg(common::LogLevel::VeryVerbose,
                        "Skipping patch send in ProcessPendingEntityOperations as not enough time has passed since the last patch");
                }

                ++it;
            }
        }

        // Only send if there are patches in list
        if (PendingEntities.Size() != 0)
        {
            // Send list of PendingEntities to chs
            SendPatches(PendingEntities);

            // Loop through and apply local patches from generated list
            for (size_t i = 0; i < PendingEntities.Size(); ++i)
            {
                PendingEntities[i]->ApplyLocalPatch(true, GetMultiplayerConnectionInstance()->GetAllowSelfMessagingFlag());
            }
        }
    }

    // removes
    std::unordered_set<SpaceEntity*> RemovedEntities;
    while (PendingRemoves->empty() == false)
    {
        SpaceEntity* PendingRemoveEntity = PendingRemoves->front();

        // we only want to remove an entity once, even though a client could have queued it for updates multiple times
        if (RemovedEntities.find(PendingRemoveEntity) == RemovedEntities.end())
        {
            RemovedEntities.emplace(PendingRemoveEntity);

            RemovePendingEntity(PendingRemoves->front());
        }
        PendingRemoves->pop_front();
    }
}

void OnlineRealtimeEngine::AddPendingEntity(SpaceEntity* EntityToAdd)
{
    if (FindSpaceEntityById(EntityToAdd->GetId()) == nullptr)
    {
        Entities.Append(EntityToAdd);

        switch (EntityToAdd->GetEntityType())
        {
        case SpaceEntityType::Avatar:
            Avatars.Append(EntityToAdd);
            break;

        case SpaceEntityType::Object:
            Objects.Append(EntityToAdd);
            break;
        }
    }
    else
    {
        LogSystem->LogMsg(common::LogLevel::Error, "Attempted to add a pending entity that we already have!");
    }
}

void OnlineRealtimeEngine::RemovePendingEntity(SpaceEntity* EntityToRemove)
{
    assert(Entities.Contains(EntityToRemove));

    switch (EntityToRemove->GetEntityType())
    {
    case SpaceEntityType::Avatar:
        assert(Avatars.Contains(EntityToRemove));
        Avatars.RemoveItem(EntityToRemove);
        break;

    case SpaceEntityType::Object:
        assert(Objects.Contains(EntityToRemove));
        Objects.RemoveItem(EntityToRemove);
        break;

    default:
        assert(false && "Unhandled entity type encountered during its destruction!");
        break;
    }

    RootHierarchyEntities.RemoveItem(EntityToRemove);
    RealtimeEngineUtils::RemoveParentChildRelationshipsFromEntity(*this, RootHierarchyEntities, EntityToRemove);

    Entities.RemoveItem(EntityToRemove);

    delete (EntityToRemove);
}

void OnlineRealtimeEngine::ApplyIncomingPatch(const signalr::value* EntityMessage)
{
    mcs::ObjectPatch Patch;
    SignalRDeserializer Deserializer { *EntityMessage };

    try
    {
        Deserializer.ReadValue(Patch);
    }
    catch (const std::exception& Exception)
    {
        LogSystem->LogMsg(csp::common::LogLevel::Error,
            fmt::format("Entity {}: Failed to deserialize object patch, the source data is malformed. Reason: {}. Patch has not been applied.",
                Patch.GetId(), Exception.what())
                .c_str());

        return;
    }

    if (Patch.GetDestroy())
    {
        // This is an entity deletion.
        for (size_t i = 0; i < Entities.Size(); ++i)
        {
            SpaceEntity* Entity = Entities[i];

            if (Entity->GetId() == Patch.GetId())
            {
                if (Entity->GetEntityType() == SpaceEntityType::Avatar)
                {
                    // Loop through all entities and check if the deleted avatar owned any of them. If they did, deselect them.
                    // This covers disconnected clients as their avatar gets cleaned up after timing out.
                    for (size_t j = 0; j < Entities.Size(); ++j)
                    {
                        if (Entities[j]->GetSelectingClientID() == Patch.GetId())
                        {
                            Entities[j]->Deselect();
                            SelectedEntities.RemoveItem(Entities[j]);
                        }
                    }
                }

                LocalDestroyEntity(Entity);
            }
        }
    }
    else
    {
        bool EntityFound = false;

        // Update
        for (SpaceEntity* Entity : Entities)
        {
            if (Entity->GetId() == Patch.GetId())
            {
                Entity->GetStatePatcher()->ApplyPatchFromObjectPatch(Patch);
                EntityFound = true;
            }
        }

        if (!EntityFound)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Error,
                fmt::format("Failed to find an entity with ID {} when received a patch message.", Patch.GetId()).c_str());
        }
    }
}

bool OnlineRealtimeEngine::HandleException(const std::exception_ptr& Except, const std::string& ExceptionDescription)
{
    try
    {
        if (Except)
        {
            std::rethrow_exception(Except);
        }

        return true;
    }
    catch (const std::exception& e)
    {
        LogSystem->LogMsg(csp::common::LogLevel::Error, fmt::format("{0} Exception: {1}", ExceptionDescription.c_str(), e.what()).c_str());
        return false;
    }
}
} // namespace csp::multiplayer
