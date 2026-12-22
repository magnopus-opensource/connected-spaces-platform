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

#include "CSP/CSPFoundation.h"
#include "CSP/Common/Optional.h"
#include "CSP/Common/ReplicatedValue.h"
#include "CSP/Multiplayer/Components/AnimatedModelSpaceComponent.h"
#include "CSP/Multiplayer/Components/ScriptSpaceComponent.h"
#include "CSP/Multiplayer/Components/StaticModelSpaceComponent.h"
#include "CSP/Multiplayer/MultiPlayerConnection.h"
#include "CSP/Multiplayer/OnlineRealtimeEngine.h"
#include "CSP/Multiplayer/Script/EntityScript.h"
#include "CSP/Multiplayer/SpaceEntity.h"
#include "CSP/Systems/Multiplayer/MultiplayerSystem.h"
#include "CSP/Systems/Spaces/SpaceSystem.h"
#include "CSP/Systems/SystemsManager.h"
#include "CSP/Systems/Users/UserSystem.h"
#include "Multiplayer/MCS/MCSTypes.h"
#include "Multiplayer/SignalR/ISignalRConnection.h"
#include "Multiplayer/SignalRSerializer.h"
#include "MultiplayerTestRunnerProcess.h"
#include "SpaceSystemTestHelpers.h"
#include "TestHelpers.h"
#include "UserSystemTestHelpers.h"

#include "signalrclient/signalr_value.h"
#include "gtest/gtest.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

/*
 * Tests for SpaceSystem::PrecacheSpace, against real spaces.
 * See OnlineRealtimeEngineTests for mocked tests of paging and failure behaviour.
 */

using namespace csp::multiplayer;
using namespace std::chrono_literals;

namespace
{

bool RequestPredicate(const csp::systems::ResultBase& Result) { return Result.GetResultCode() != csp::systems::EResultCode::InProgress; }

using EnginePtr = std::unique_ptr<OnlineRealtimeEngine>;

const SpaceTransform TestTransform = { { 1.0f, 2.0f, 3.0f }, csp::common::Vector4::Identity(), { 4.0f, 5.0f, 6.0f } };

csp::systems::SpaceSystem* GetSpaceSystem() { return csp::systems::SystemsManager::Get().GetSpaceSystem(); }
csp::systems::UserSystem* GetUserSystem() { return csp::systems::SystemsManager::Get().GetUserSystem(); }

EnginePtr MakeEngine() { return EnginePtr { csp::systems::SystemsManager::Get().MakeOnlineRealtimeEngine() }; }

// Enters the space, and waits for all the entities to be fetched. Returns nullptr on failure.
EnginePtr EnterAndFetch(const csp::common::String& SpaceId)
{
    auto Engine = MakeEngine();
    auto Fetched = std::make_shared<std::promise<void>>();
    auto FetchedFuture = Fetched->get_future();
    Engine->SetEntityFetchCompleteCallback([Fetched](uint32_t) { Fetched->set_value(); });
    Engine->SetRemoteEntityCreatedCallback([](SpaceEntity*) { });

    auto [Result] = AWAIT_PRE(GetSpaceSystem(), EnterSpace, RequestPredicate, SpaceId, Engine.get());
    EXPECT_EQ(Result.GetResultCode(), csp::systems::EResultCode::Success);

    const bool IsFetched = FetchedFuture.wait_for(30s) == std::future_status::ready;
    EXPECT_TRUE(IsFetched);

    return (Result.GetResultCode() == csp::systems::EResultCode::Success && IsFetched) ? std::move(Engine) : nullptr;
}

void Exit()
{
    auto [Result] = AWAIT_PRE(GetSpaceSystem(), ExitSpace, RequestPredicate);
    EXPECT_EQ(Result.GetResultCode(), csp::systems::EResultCode::Success);
}

SpaceEntity* CreateEntity(OnlineRealtimeEngine& Engine, const csp::common::String& Name, csp::common::Optional<uint64_t> ParentId = nullptr)
{
    auto [Entity] = AWAIT(&Engine, CreateEntity, Name, TestTransform, ParentId);
    EXPECT_NE(Entity, nullptr);
    return Entity;
}

// Returns nullptr if precaching failed.
EnginePtr Precache(const csp::common::String& SpaceId)
{
    auto Engine = MakeEngine();
    auto [Result] = AWAIT_PRE(GetSpaceSystem(), PrecacheSpace, RequestPredicate, SpaceId, Engine.get());

    const bool Success = Result.GetResultCode() == csp::systems::EResultCode::Success;
    EXPECT_EQ(Engine->IsPrecached(), Success);

    return Success ? std::move(Engine) : nullptr;
}

// We aren't told when the server has stored a patch, so for tests that depend on one, precache until it's visible.
EnginePtr PrecacheUntil(const csp::common::String& SpaceId, const std::function<bool(OnlineRealtimeEngine&)>& Predicate)
{
    for (int Attempt = 0; Attempt < 20; ++Attempt)
    {
        auto Engine = Precache(SpaceId);

        if (Engine == nullptr || Predicate(*Engine))
        {
            return Engine;
        }

        std::this_thread::sleep_for(500ms);
    }

    ADD_FAILURE() << "Timed out waiting for the server to store a patch.";
    return nullptr;
}

std::set<uint64_t> GetEntityIds(const OnlineRealtimeEngine& Engine)
{
    std::set<uint64_t> Ids;

    for (const SpaceEntity* Entity : *Engine.GetAllEntities())
    {
        Ids.insert(Entity->GetId());
    }

    return Ids;
}

void ExpectEntitiesMatch(SpaceEntity& Actual, SpaceEntity& Expected)
{
    SCOPED_TRACE(Expected.GetName().c_str());

    EXPECT_EQ(Actual.GetId(), Expected.GetId());
    EXPECT_EQ(Actual.GetName(), Expected.GetName());
    EXPECT_EQ(Actual.GetPosition(), Expected.GetPosition());
    EXPECT_EQ(Actual.GetRotation(), Expected.GetRotation());
    EXPECT_EQ(Actual.GetScale(), Expected.GetScale());
    EXPECT_EQ(Actual.GetOwnerId(), Expected.GetOwnerId());
    EXPECT_EQ(Actual.GetIsPersistent(), Expected.GetIsPersistent());
    EXPECT_EQ(Actual.GetIsTransferable(), Expected.GetIsTransferable());
    EXPECT_EQ(Actual.GetChildEntities()->Size(), Expected.GetChildEntities()->Size());

    ASSERT_EQ(Actual.GetParentEntity() == nullptr, Expected.GetParentEntity() == nullptr);
    if (Expected.GetParentEntity() != nullptr)
    {
        EXPECT_EQ(Actual.GetParentEntity()->GetId(), Expected.GetParentEntity()->GetId());
    }

    ASSERT_EQ(Actual.GetComponents()->Size(), Expected.GetComponents()->Size());

    const std::unique_ptr<const csp::common::Array<uint16_t>> ComponentIds { Expected.GetComponents()->Keys() };
    for (const uint16_t ComponentId : *ComponentIds)
    {
        ASSERT_TRUE(Actual.GetComponents()->HasKey(ComponentId));

        const auto& ActualProperties = *Actual.GetComponent(ComponentId)->GetProperties();
        const auto& ExpectedProperties = *Expected.GetComponent(ComponentId)->GetProperties();
        EXPECT_EQ(Actual.GetComponent(ComponentId)->GetComponentType(), Expected.GetComponent(ComponentId)->GetComponentType());
        ASSERT_EQ(ActualProperties.Size(), ExpectedProperties.Size());

        const std::unique_ptr<const csp::common::Array<uint32_t>> PropertyKeys { ExpectedProperties.Keys() };
        for (const uint32_t Key : *PropertyKeys)
        {
            ASSERT_TRUE(ActualProperties.HasKey(Key));
            EXPECT_TRUE(ActualProperties[Key] == ExpectedProperties[Key]) << "Component " << ComponentId << ", property " << Key;
        }
    }
}

} // namespace

// The space we're in shouldn't be disturbed by precaching another.
CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, PrecacheWhilstInAnotherSpaceTest)
{
    csp::common::String UserId;
    LogInAsNewTestUser(GetUserSystem(), UserId);

    csp::systems::Space SpaceToPrecache;
    csp::systems::Space CurrentSpace;
    CreateDefaultTestSpace(GetSpaceSystem(), SpaceToPrecache);
    CreateDefaultTestSpace(GetSpaceSystem(), CurrentSpace);

    uint64_t EntityId = 0;
    {
        auto Engine = EnterAndFetch(SpaceToPrecache.Id);
        ASSERT_NE(Engine, nullptr);
        EntityId = CreateEntity(*Engine, "Precached")->GetId();
        Exit();
    }

    auto CurrentEngine = EnterAndFetch(CurrentSpace.Id);
    ASSERT_NE(CurrentEngine, nullptr);

    auto PrecachedEngine = Precache(SpaceToPrecache.Id);
    ASSERT_NE(PrecachedEngine, nullptr);
    EXPECT_EQ(GetEntityIds(*PrecachedEngine), std::set<uint64_t> { EntityId });

    // Still in, and able to modify, the other space.
    EXPECT_EQ(GetSpaceSystem()->GetCurrentSpace().Id, CurrentSpace.Id);
    auto* CurrentEntity = CreateEntity(*CurrentEngine, "Current");
    ASSERT_NE(CurrentEntity, nullptr);
    EXPECT_EQ(GetEntityIds(*CurrentEngine), std::set<uint64_t> { CurrentEntity->GetId() });
    EXPECT_EQ(GetEntityIds(*PrecachedEngine), std::set<uint64_t> { EntityId });

    Exit();
    DeleteSpace(GetSpaceSystem(), SpaceToPrecache.Id);
    DeleteSpace(GetSpaceSystem(), CurrentSpace.Id);
    LogOut(GetUserSystem());
}

// A client may want to precache as soon as it has logged in. Uses a member who has never entered any space, as the server keeps state for those who
// have.
CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, PrecacheBeforeEnteringAnySpaceTest)
{
    const auto Owner = CreateTestUser();
    const auto Member = CreateTestUser();
    csp::common::String OwnerId;
    csp::common::String MemberId;

    LogIn(GetUserSystem(), OwnerId, Owner.Email, GeneratedTestAccountPassword);
    csp::systems::Space Space;
    CreateDefaultTestSpace(GetSpaceSystem(), Space, csp::systems::SpaceAttributes::Unlisted);

    uint64_t EntityId = 0;
    {
        auto Engine = EnterAndFetch(Space.Id);
        ASSERT_NE(Engine, nullptr);
        EntityId = CreateEntity(*Engine, "Entity")->GetId();
        Exit();
    }

    LogOut(GetUserSystem());

    // Become a member without entering.
    LogIn(GetUserSystem(), MemberId, Member.Email, GeneratedTestAccountPassword);
    auto [AddResult] = AWAIT_PRE(GetSpaceSystem(), AddUserToSpace, RequestPredicate, Space.Id, MemberId);
    EXPECT_EQ(AddResult.GetResultCode(), csp::systems::EResultCode::Success);

    auto PrecachedEngine = Precache(Space.Id);
    EXPECT_NE(PrecachedEngine, nullptr);
    if (PrecachedEngine != nullptr)
    {
        EXPECT_EQ(GetEntityIds(*PrecachedEngine), std::set<uint64_t> { EntityId });
    }
    EXPECT_FALSE(GetSpaceSystem()->IsInSpace());
    LogOut(GetUserSystem());

    LogIn(GetUserSystem(), OwnerId, Owner.Email, GeneratedTestAccountPassword);
    DeleteSpace(GetSpaceSystem(), Space.Id);
    LogOut(GetUserSystem());
}

// Enough entities to need three pages.
CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, PrecacheManyEntitiesTest)
{
    constexpr size_t NumEntities = 230;

    csp::common::String UserId;
    LogInAsNewTestUser(GetUserSystem(), UserId);
    csp::systems::Space Space;
    CreateDefaultTestSpace(GetSpaceSystem(), Space);

    auto Engine = EnterAndFetch(Space.Id);
    ASSERT_NE(Engine, nullptr);

    // Creating these one at a time is slow.
    std::atomic<size_t> NumResponses = 0;
    for (size_t i = 0; i < NumEntities; ++i)
    {
        Engine->CreateEntity(("Entity" + std::to_string(i)).c_str(), TestTransform, nullptr, [&NumResponses](SpaceEntity*) { ++NumResponses; });
    }

    ASSERT_TRUE(ResponseWaiter::WaitFor([&NumResponses]() { return NumResponses == NumEntities; }, 60s));
    const auto ExpectedIds = GetEntityIds(*Engine);
    ASSERT_EQ(ExpectedIds.size(), NumEntities);
    Exit();

    auto PrecachedEngine = Precache(Space.Id);
    ASSERT_NE(PrecachedEngine, nullptr);
    EXPECT_EQ(PrecachedEngine->GetNumEntities(), NumEntities);
    EXPECT_EQ(GetEntityIds(*PrecachedEngine), ExpectedIds);

    DeleteSpace(GetSpaceSystem(), Space.Id);
    LogOut(GetUserSystem());
}

// Precaching should give the same entities, components, and hierarchy as entering the space does.
CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, PrecachedEntitiesMatchLiveEntitiesTest)
{
    csp::common::String UserId;
    LogInAsNewTestUser(GetUserSystem(), UserId);
    csp::systems::Space Space;
    CreateDefaultTestSpace(GetSpaceSystem(), Space);

    uint64_t ChildId = 0;
    {
        auto Engine = EnterAndFetch(Space.Id);
        ASSERT_NE(Engine, nullptr);

        auto* Parent = CreateEntity(*Engine, "Parent");
        ASSERT_NE(Parent, nullptr);
        auto* Child = CreateEntity(*Engine, "Child", Parent->GetId());
        ASSERT_NE(Child, nullptr);
        ASSERT_NE(CreateEntity(*Engine, "Grandchild", Child->GetId()), nullptr);
        ChildId = Child->GetId();

        auto* Model = static_cast<StaticModelSpaceComponent*>(Child->AddComponent(ComponentType::StaticModel));
        ASSERT_NE(Model, nullptr);
        Model->SetExternalResourceAssetId("AssetId");
        Model->SetExternalResourceAssetCollectionId("AssetCollectionId");
        Model->SetPosition({ 7.0f, 8.0f, 9.0f });
        Model->SetIsVisible(false);
        ASSERT_NE(Child->AddComponent(ComponentType::AnimatedModel), nullptr);

        Child->QueueUpdate();
        Engine->ProcessPendingEntityOperations();
        Exit();
    }

    auto PrecachedEngine = PrecacheUntil(Space.Id,
        [ChildId](OnlineRealtimeEngine& Engine)
        {
            auto* Child = Engine.FindSpaceEntityById(ChildId);
            return Child != nullptr && Child->GetComponents()->Size() == 2;
        });
    ASSERT_NE(PrecachedEngine, nullptr);

    auto LiveEngine = EnterAndFetch(Space.Id);
    ASSERT_NE(LiveEngine, nullptr);

    EXPECT_EQ(LiveEngine->GetNumEntities(), 3);
    EXPECT_EQ(GetEntityIds(*PrecachedEngine), GetEntityIds(*LiveEngine));
    EXPECT_EQ(PrecachedEngine->GetRootHierarchyEntities()->Size(), 1);

    for (SpaceEntity* Live : *LiveEngine->GetAllEntities())
    {
        auto* Precached = PrecachedEngine->FindSpaceEntityById(Live->GetId());
        ASSERT_NE(Precached, nullptr);
        ExpectEntitiesMatch(*Precached, *Live);
    }

    // Guard against both being wrong in the same way.
    auto* Child = PrecachedEngine->FindSpaceEntityById(ChildId);
    EXPECT_EQ(Child->GetName(), "Child");
    EXPECT_EQ(Child->GetPosition(), TestTransform.Position);
    const std::unique_ptr<const csp::common::Array<uint16_t>> ComponentIds { Child->GetComponents()->Keys() };
    size_t NumStaticModels = 0;
    for (const uint16_t Id : *ComponentIds)
    {
        if (Child->GetComponent(Id)->GetComponentType() == ComponentType::StaticModel)
        {
            const auto* Model = static_cast<StaticModelSpaceComponent*>(Child->GetComponent(Id));
            EXPECT_EQ(Model->GetExternalResourceAssetId(), "AssetId");
            EXPECT_EQ(Model->GetPosition(), csp::common::Vector3(7.0f, 8.0f, 9.0f));
            EXPECT_FALSE(Model->GetIsVisible());
            ++NumStaticModels;
        }
    }
    EXPECT_EQ(NumStaticModels, 1);

    Exit();
    DeleteSpace(GetSpaceSystem(), Space.Id);
    LogOut(GetUserSystem());
}

// Several spaces can be precached at the same time, over the same connection.
CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, PrecacheMultipleSpacesTest)
{
    constexpr size_t NumSpaces = 3;

    csp::common::String UserId;
    LogInAsNewTestUser(GetUserSystem(), UserId);

    csp::systems::Space Spaces[NumSpaces];
    uint64_t EntityIds[NumSpaces] = { };
    for (size_t i = 0; i < NumSpaces; ++i)
    {
        CreateDefaultTestSpace(GetSpaceSystem(), Spaces[i]);
        auto Engine = EnterAndFetch(Spaces[i].Id);
        ASSERT_NE(Engine, nullptr);
        EntityIds[i] = CreateEntity(*Engine, "Entity")->GetId();
        Exit();
    }

    EnginePtr Engines[NumSpaces];
    std::atomic<size_t> NumSuccesses = 0;
    std::atomic<size_t> NumResponses = 0;
    for (size_t i = 0; i < NumSpaces; ++i)
    {
        Engines[i] = MakeEngine();
        GetSpaceSystem()->PrecacheSpace(Spaces[i].Id, Engines[i].get(),
            [&NumSuccesses, &NumResponses](const csp::systems::NullResult& Result)
            {
                if (RequestPredicate(Result))
                {
                    NumSuccesses += Result.GetResultCode() == csp::systems::EResultCode::Success ? 1 : 0;
                    ++NumResponses;
                }
            });
    }

    ASSERT_TRUE(ResponseWaiter::WaitFor([&NumResponses]() { return NumResponses == NumSpaces; }, 60s));
    EXPECT_EQ(NumSuccesses, NumSpaces);

    for (size_t i = 0; i < NumSpaces; ++i)
    {
        EXPECT_EQ(GetEntityIds(*Engines[i]), std::set<uint64_t> { EntityIds[i] });
        DeleteSpace(GetSpaceSystem(), Spaces[i].Id);
    }

    LogOut(GetUserSystem());
}

// Changes made after precaching aren't received, a new engine is needed to see them.
CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, PrecacheIsASnapshotTest)
{
    csp::common::String UserId;
    LogInAsNewTestUser(GetUserSystem(), UserId);
    csp::systems::Space Space;
    CreateDefaultTestSpace(GetSpaceSystem(), Space);

    auto LiveEngine = EnterAndFetch(Space.Id);
    ASSERT_NE(LiveEngine, nullptr);
    auto* LiveEntity = CreateEntity(*LiveEngine, "Before");
    ASSERT_NE(LiveEntity, nullptr);
    const uint64_t EntityId = LiveEntity->GetId();

    auto OldEngine = Precache(Space.Id);
    ASSERT_NE(OldEngine, nullptr);

    LiveEntity->SetName("After");
    LiveEntity->QueueUpdate();
    LiveEngine->ProcessPendingEntityOperations();
    ASSERT_NE(CreateEntity(*LiveEngine, "New"), nullptr);

    auto NewEngine = PrecacheUntil(Space.Id,
        [EntityId](OnlineRealtimeEngine& Engine)
        {
            auto* Entity = Engine.FindSpaceEntityById(EntityId);
            return Entity != nullptr && Entity->GetName() == "After";
        });
    ASSERT_NE(NewEngine, nullptr);
    EXPECT_EQ(NewEngine->GetNumEntities(), 2);

    csp::CSPFoundation::Tick();
    EXPECT_EQ(OldEngine->GetNumEntities(), 1);
    ASSERT_NE(OldEngine->FindSpaceEntityById(EntityId), nullptr);
    EXPECT_EQ(OldEngine->FindSpaceEntityById(EntityId)->GetName(), "Before");

    Exit();
    DeleteSpace(GetSpaceSystem(), Space.Id);
    LogOut(GetUserSystem());
}

// Another client's avatar would be stale by the time we enter, so shouldn't be precached.
CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, PrecacheExcludesAvatarsTest)
{
    const auto OtherUser = CreateTestUser();
    csp::common::String UserId;
    LogInAsNewTestUser(GetUserSystem(), UserId);
    csp::systems::Space Space;
    CreateDefaultTestSpace(GetSpaceSystem(), Space, csp::systems::SpaceAttributes::Unlisted);

    uint64_t EntityId = 0;
    {
        auto Engine = EnterAndFetch(Space.Id);
        ASSERT_NE(Engine, nullptr);
        EntityId = CreateEntity(*Engine, "Entity")->GetId();
        Exit();
    }

    auto AvatarRunner = MultiplayerTestRunnerProcess(MultiplayerTestRunner::TestIdentifiers::TestIdentifier::CREATE_AVATAR)
                            .SetSpaceId(Space.Id.c_str())
                            .SetLoginEmail(OtherUser.Email.c_str())
                            .SetPassword(GeneratedTestAccountPassword)
                            .SetTimeoutInSeconds(60)
                            .SetEndpoint(EndpointBaseURI());
    auto AvatarReady = AvatarRunner.ReadyForAssertionsFuture();
    AvatarRunner.StartProcess();
    ASSERT_EQ(AvatarReady.wait_for(60s), std::future_status::ready);

    auto PrecachedEngine = Precache(Space.Id);
    ASSERT_NE(PrecachedEngine, nullptr);

    // Enter normally, to be sure that there was an avatar to exclude.
    auto LiveEngine = EnterAndFetch(Space.Id);
    ASSERT_NE(LiveEngine, nullptr);
    EXPECT_EQ(LiveEngine->GetNumAvatars(), 1);

    EXPECT_EQ(PrecachedEngine->GetNumAvatars(), 0);
    EXPECT_EQ(GetEntityIds(*PrecachedEngine), std::set<uint64_t> { EntityId });

    Exit();
    DeleteSpace(GetSpaceSystem(), Space.Id);
    LogOut(GetUserSystem());
}

CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, PrecacheDoesNotRunScriptsTest)
{
    // Moves the model on every tick.
    constexpr const char* ScriptText = R"xx(
        globalThis.onTick = () => {
            var model = ThisEntity.getAnimatedModelComponents()[0];
            model.position = [model.position[0] + 1, 0, 0];
        }
        ThisEntity.subscribeToMessage("entityTick", "onTick");
    )xx";

    const auto GetModel = [](SpaceEntity& Entity) -> AnimatedModelSpaceComponent*
    {
        const std::unique_ptr<const csp::common::Array<uint16_t>> ComponentIds { Entity.GetComponents()->Keys() };
        for (const uint16_t Id : *ComponentIds)
        {
            if (Entity.GetComponent(Id)->GetComponentType() == ComponentType::AnimatedModel)
            {
                return static_cast<AnimatedModelSpaceComponent*>(Entity.GetComponent(Id));
            }
        }
        return nullptr;
    };

    csp::common::String UserId;
    LogInAsNewTestUser(GetUserSystem(), UserId);
    csp::systems::Space Space;
    CreateDefaultTestSpace(GetSpaceSystem(), Space);

    uint64_t EntityId = 0;
    {
        auto Engine = EnterAndFetch(Space.Id);
        ASSERT_NE(Engine, nullptr);
        auto* Entity = CreateEntity(*Engine, "Scripted");
        ASSERT_NE(Entity, nullptr);
        EntityId = Entity->GetId();

        ASSERT_NE(Entity->AddComponent(ComponentType::AnimatedModel), nullptr);
        auto* Script = static_cast<ScriptSpaceComponent*>(Entity->AddComponent(ComponentType::ScriptData));
        ASSERT_NE(Script, nullptr);
        Script->SetScriptSource(ScriptText);
        Entity->QueueUpdate();
        Engine->ProcessPendingEntityOperations();
        Exit();
    }

    auto PrecachedEngine = PrecacheUntil(Space.Id,
        [EntityId](OnlineRealtimeEngine& Engine)
        {
            auto* Entity = Engine.FindSpaceEntityById(EntityId);
            return Entity != nullptr && Entity->GetComponents()->Size() == 2 && !Entity->GetScript().GetScriptSource().IsEmpty();
        });
    ASSERT_NE(PrecachedEngine, nullptr);

    auto* PrecachedModel = GetModel(*PrecachedEngine->FindSpaceEntityById(EntityId));
    ASSERT_NE(PrecachedModel, nullptr);
    const float PrecachedX = PrecachedModel->GetPosition().X;

    // Enter normally, to be sure that the script would have done something. Both engines are ticked.
    auto LiveEngine = EnterAndFetch(Space.Id);
    ASSERT_NE(LiveEngine, nullptr);
    auto* LiveModel = GetModel(*LiveEngine->FindSpaceEntityById(EntityId));
    ASSERT_NE(LiveModel, nullptr);
    const float LiveX = LiveModel->GetPosition().X;

    // May take a while, as we need to be elected leader.
    EXPECT_TRUE(ResponseWaiter::WaitFor(
        [LiveModel, LiveX]()
        {
            csp::CSPFoundation::Tick();
            return LiveModel->GetPosition().X > LiveX;
        },
        30s));

    EXPECT_EQ(PrecachedModel->GetPosition().X, PrecachedX);

    Exit();
    DeleteSpace(GetSpaceSystem(), Space.Id);
    LogOut(GetUserSystem());
}

// The server gives us no entities, rather than an error, for a space we aren't a member of. That should be reported as a failure.
CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, PrecacheWithoutAccessTest)
{
    const auto Owner = CreateTestUser();
    const auto OtherUser = CreateTestUser();
    csp::common::String UserId;

    LogIn(GetUserSystem(), UserId, Owner.Email, GeneratedTestAccountPassword);
    // The other user can't discover the private space at all, but can discover the unlisted one without being a member.
    csp::systems::Space PrivateSpace;
    csp::systems::Space UnlistedSpace;
    CreateDefaultTestSpace(GetSpaceSystem(), PrivateSpace, csp::systems::SpaceAttributes::Private);
    CreateDefaultTestSpace(GetSpaceSystem(), UnlistedSpace, csp::systems::SpaceAttributes::Unlisted);
    LogOut(GetUserSystem());

    LogIn(GetUserSystem(), UserId, OtherUser.Email, GeneratedTestAccountPassword);
    EXPECT_EQ(Precache(PrivateSpace.Id), nullptr);
    EXPECT_EQ(Precache(UnlistedSpace.Id), nullptr);
    EXPECT_EQ(Precache("InvalidSpaceId"), nullptr);
    LogOut(GetUserSystem());

    LogIn(GetUserSystem(), UserId, Owner.Email, GeneratedTestAccountPassword);
    DeleteSpace(GetSpaceSystem(), PrivateSpace.Id);
    DeleteSpace(GetSpaceSystem(), UnlistedSpace.Id);
    LogOut(GetUserSystem());
}

namespace
{
// Enters with an engine that has been precached. Returns false on failure.
bool EnterPrecached(const csp::common::String& SpaceId, OnlineRealtimeEngine& Engine)
{
    auto Fetched = std::make_shared<std::promise<void>>();
    auto FetchedFuture = Fetched->get_future();
    Engine.SetEntityFetchCompleteCallback([Fetched](uint32_t) { Fetched->set_value(); });

    auto [Result] = AWAIT_PRE(GetSpaceSystem(), EnterSpace, RequestPredicate, SpaceId, &Engine);
    EXPECT_EQ(Result.GetResultCode(), csp::systems::EResultCode::Success);

    return Result.GetResultCode() == csp::systems::EResultCode::Success && FetchedFuture.wait_for(30s) == std::future_status::ready;
}
}

// Go from one space to another, which has been changed since it was precached. The result should be the same as entering normally.
CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, EnterSpaceWithPrecachedEngineTest)
{
    csp::common::String UserId;
    LogInAsNewTestUser(GetUserSystem(), UserId);
    csp::systems::Space FirstSpace;
    csp::systems::Space NextSpace;
    CreateDefaultTestSpace(GetSpaceSystem(), FirstSpace);
    CreateDefaultTestSpace(GetSpaceSystem(), NextSpace);

    enum
    {
        Unchanged,
        Renamed,
        Moved,
        ComponentsChanged,
        Deleted,
        NumEntities
    };
    uint64_t Ids[NumEntities] = { };
    uint16_t ModelId = 0;
    {
        auto Engine = EnterAndFetch(NextSpace.Id);
        ASSERT_NE(Engine, nullptr);
        for (int i = 0; i < NumEntities; ++i)
        {
            auto* Entity = CreateEntity(*Engine, ("Entity" + std::to_string(i)).c_str());
            ASSERT_NE(Entity, nullptr);
            Ids[i] = Entity->GetId();
        }

        auto* Entity = Engine->FindSpaceEntityById(Ids[ComponentsChanged]);
        auto* Model = Entity->AddComponent(ComponentType::StaticModel);
        ASSERT_NE(Model, nullptr);
        ModelId = Model->GetId();
        Entity->QueueUpdate();
        Engine->ProcessPendingEntityOperations();
        Exit();
    }

    // Must outlive the engine, as destroying it calls the destroy callbacks.
    std::map<uint64_t, SpaceEntity*> Before;
    std::set<uint64_t> UpdatedIds;
    std::set<uint64_t> DestroyedIds;
    std::set<uint64_t> CreatedIds;

    auto PrecachedEngine = PrecacheUntil(NextSpace.Id,
        [&Ids](OnlineRealtimeEngine& Engine)
        {
            auto* Entity = Engine.FindSpaceEntityById(Ids[ComponentsChanged]);
            return Entity != nullptr && Entity->GetComponents()->Size() == 1;
        });
    ASSERT_NE(PrecachedEngine, nullptr);
    ASSERT_EQ(PrecachedEngine->GetNumEntities(), NumEntities);

    // Change the space, as someone else would have.
    uint64_t NewId = 0;
    {
        auto Engine = EnterAndFetch(NextSpace.Id);
        ASSERT_NE(Engine, nullptr);
        auto* NewEntity = CreateEntity(*Engine, "New");
        ASSERT_NE(NewEntity, nullptr);
        NewId = NewEntity->GetId();

        Engine->FindSpaceEntityById(Ids[Renamed])->SetName("NewName");
        Engine->FindSpaceEntityById(Ids[Renamed])->QueueUpdate();
        Engine->FindSpaceEntityById(Ids[Moved])->SetParentId(NewId);
        Engine->FindSpaceEntityById(Ids[Moved])->QueueUpdate();
        auto* Entity = Engine->FindSpaceEntityById(Ids[ComponentsChanged]);
        Entity->RemoveComponent(ModelId);
        ASSERT_NE(Entity->AddComponent(ComponentType::AnimatedModel), nullptr);
        Entity->QueueUpdate();
        Engine->ProcessPendingEntityOperations();

        auto [IsDestroyed] = AWAIT(Engine.get(), DestroyEntity, Engine->FindSpaceEntityById(Ids[Deleted]));
        EXPECT_TRUE(IsDestroyed);
        Exit();
    }

    // Wait for the changes to be stored.
    ASSERT_NE(PrecacheUntil(NextSpace.Id,
                  [&](OnlineRealtimeEngine& Engine)
                  {
                      auto* RenamedEntity = Engine.FindSpaceEntityById(Ids[Renamed]);
                      auto* MovedEntity = Engine.FindSpaceEntityById(Ids[Moved]);
                      auto* ComponentsEntity = Engine.FindSpaceEntityById(Ids[ComponentsChanged]);
                      return Engine.FindSpaceEntityById(Ids[Deleted]) == nullptr && RenamedEntity != nullptr && RenamedEntity->GetName() == "NewName"
                          && MovedEntity != nullptr && MovedEntity->GetParentEntity() != nullptr && ComponentsEntity != nullptr
                          && ComponentsEntity->GetComponents()->Size() == 1
                          && ComponentsEntity->FindFirstComponentOfType(ComponentType::AnimatedModel) != nullptr;
                  }),
        nullptr);

    for (SpaceEntity* Entity : *PrecachedEngine->GetAllEntities())
    {
        const uint64_t Id = Entity->GetId();
        Before[Id] = Entity;
        Entity->SetUpdateCallback(
            [&UpdatedIds, Id](SpaceEntity*, SpaceEntityUpdateFlags, csp::common::Array<ComponentUpdateInfo>&) { UpdatedIds.insert(Id); });
        Entity->SetDestroyCallback([&DestroyedIds, Id](bool) { DestroyedIds.insert(Id); });
    }
    PrecachedEngine->SetRemoteEntityCreatedCallback([&CreatedIds](SpaceEntity* Entity) { CreatedIds.insert(Entity->GetId()); });

    auto FirstEngine = EnterAndFetch(FirstSpace.Id);
    ASSERT_NE(FirstEngine, nullptr);
    Exit();
    FirstEngine.reset();
    ASSERT_TRUE(EnterPrecached(NextSpace.Id, *PrecachedEngine));

    EXPECT_EQ(GetSpaceSystem()->GetCurrentSpace().Id, NextSpace.Id);
    EXPECT_FALSE(PrecachedEngine->IsPrecached());
    EXPECT_EQ(CreatedIds, std::set<uint64_t> { NewId });
    EXPECT_EQ(DestroyedIds, std::set<uint64_t> { Ids[Deleted] });
    EXPECT_EQ(UpdatedIds, (std::set<uint64_t> { Ids[Renamed], Ids[Moved], Ids[ComponentsChanged] }));
    for (const int Kept : { Unchanged, Renamed, Moved, ComponentsChanged })
    {
        EXPECT_EQ(PrecachedEngine->FindSpaceEntityById(Ids[Kept]), Before[Ids[Kept]]);
    }

    // Should now be like any other engine that's in a space. Check that a change we make is stored, and that we can have an avatar.
    auto* Entity = PrecachedEngine->FindSpaceEntityById(Ids[Unchanged]);
    ASSERT_NE(Entity, nullptr);
    Entity->SetName("ChangedAfterEntering");
    Entity->QueueUpdate();
    PrecachedEngine->ProcessPendingEntityOperations();

    auto [Avatar] = AWAIT(PrecachedEngine.get(), CreateAvatar, "Avatar", UserId, TestTransform, true, AvatarState::Idle, "AvatarId",
        AvatarPlayMode::Default, LocomotionModel::Grounded);
    EXPECT_NE(Avatar, nullptr);

    ASSERT_NE(PrecacheUntil(NextSpace.Id,
                  [&Ids](OnlineRealtimeEngine& Engine)
                  {
                      auto* Entity = Engine.FindSpaceEntityById(Ids[Unchanged]);
                      return Entity != nullptr && Entity->GetName() == "ChangedAfterEntering";
                  }),
        nullptr);
    Exit();

    // Compare with entering normally. The avatar is ours, so has to be ignored.
    auto LiveEngine = EnterAndFetch(NextSpace.Id);
    ASSERT_NE(LiveEngine, nullptr);
    EXPECT_EQ(LiveEngine->GetNumObjects(), NumEntities);
    EXPECT_EQ(PrecachedEngine->GetNumObjects(), LiveEngine->GetNumObjects());
    for (size_t i = 0; i < LiveEngine->GetNumObjects(); ++i)
    {
        SpaceEntity* Live = LiveEngine->GetObjectByIndex(i);
        SpaceEntity* Merged = PrecachedEngine->FindSpaceEntityById(Live->GetId());
        ASSERT_NE(Merged, nullptr);
        ExpectEntitiesMatch(*Merged, *Live);
    }

    Exit();
    DeleteSpace(GetSpaceSystem(), FirstSpace.Id);
    DeleteSpace(GetSpaceSystem(), NextSpace.Id);
    LogOut(GetUserSystem());
}

// An avatar that's already in the space isn't precached, so should be created when we enter.
CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, EnterSpaceWithPrecachedEngineReceivesAvatarsTest)
{
    const auto OtherUser = CreateTestUser();
    csp::common::String UserId;
    LogInAsNewTestUser(GetUserSystem(), UserId);
    csp::systems::Space Space;
    CreateDefaultTestSpace(GetSpaceSystem(), Space, csp::systems::SpaceAttributes::Unlisted);

    // The scope doesn't exist until someone enters.
    {
        auto Engine = EnterAndFetch(Space.Id);
        ASSERT_NE(Engine, nullptr);
        ASSERT_NE(CreateEntity(*Engine, "Entity"), nullptr);
        Exit();
    }

    auto AvatarRunner = MultiplayerTestRunnerProcess(MultiplayerTestRunner::TestIdentifiers::TestIdentifier::CREATE_AVATAR)
                            .SetSpaceId(Space.Id.c_str())
                            .SetLoginEmail(OtherUser.Email.c_str())
                            .SetPassword(GeneratedTestAccountPassword)
                            .SetTimeoutInSeconds(60)
                            .SetEndpoint(EndpointBaseURI());
    auto AvatarReady = AvatarRunner.ReadyForAssertionsFuture();
    AvatarRunner.StartProcess();
    ASSERT_EQ(AvatarReady.wait_for(60s), std::future_status::ready);

    auto PrecachedEngine = Precache(Space.Id);
    ASSERT_NE(PrecachedEngine, nullptr);
    EXPECT_EQ(PrecachedEngine->GetNumAvatars(), 0);

    std::vector<SpaceEntityType> CreatedTypes;
    PrecachedEngine->SetRemoteEntityCreatedCallback([&CreatedTypes](SpaceEntity* Entity) { CreatedTypes.push_back(Entity->GetEntityType()); });
    ASSERT_TRUE(EnterPrecached(Space.Id, *PrecachedEngine));

    EXPECT_EQ(CreatedTypes, std::vector<SpaceEntityType> { SpaceEntityType::Avatar });
    EXPECT_EQ(PrecachedEngine->GetNumAvatars(), 1);
    EXPECT_EQ(PrecachedEngine->GetNumObjects(), 1);

    Exit();
    DeleteSpace(GetSpaceSystem(), Space.Id);
    LogOut(GetUserSystem());
}

// The server creates a space's scope when it's first entered, so precaching before then is a success with no entities.
CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, EnterNewSpaceWithPrecachedEngineTest)
{
    csp::common::String UserId;
    LogInAsNewTestUser(GetUserSystem(), UserId);
    csp::systems::Space Space;
    CreateDefaultTestSpace(GetSpaceSystem(), Space);

    auto PrecachedEngine = Precache(Space.Id);
    ASSERT_NE(PrecachedEngine, nullptr);
    EXPECT_EQ(PrecachedEngine->GetNumEntities(), 0);

    ASSERT_TRUE(EnterPrecached(Space.Id, *PrecachedEngine));
    EXPECT_NE(CreateEntity(*PrecachedEngine, "Entity"), nullptr);
    EXPECT_EQ(PrecachedEngine->GetNumEntities(), 1);

    Exit();
    DeleteSpace(GetSpaceSystem(), Space.Id);
    LogOut(GetUserSystem());
}

namespace
{
// Transitions with an engine that has been precached. Returns false on failure.
bool Transition(const csp::common::String& SpaceId, OnlineRealtimeEngine& Engine)
{
    auto Fetched = std::make_shared<std::promise<void>>();
    auto FetchedFuture = Fetched->get_future();
    Engine.SetEntityFetchCompleteCallback([Fetched](uint32_t) { Fetched->set_value(); });

    auto [Result] = AWAIT_PRE(GetSpaceSystem(), TransitionToSpace, RequestPredicate, SpaceId, &Engine);
    EXPECT_EQ(Result.GetResultCode(), csp::systems::EResultCode::Success);

    return Result.GetResultCode() == csp::systems::EResultCode::Success && FetchedFuture.wait_for(30s) == std::future_status::ready;
}

SpaceEntity* CreateAvatar(OnlineRealtimeEngine& Engine, const csp::common::String& UserId)
{
    auto [Avatar] = AWAIT(&Engine, CreateAvatar, "Avatar", UserId, TestTransform, true, AvatarState::Idle, "AvatarId", AvatarPlayMode::Default,
        LocomotionModel::Grounded);
    EXPECT_NE(Avatar, nullptr);
    return Avatar;
}

// Asks the server how many avatars are in a space. Includes our own, which are excluded when entering a space. Returns -1 on failure.
int GetNumAvatarsOnServer(const csp::common::String& SpaceId)
{
    auto [Scopes] = AWAIT_PRE(csp::systems::SystemsManager::Get().GetMultiplayerSystem(), GetScopesWithoutEntering, RequestPredicate, SpaceId);
    if (Scopes.GetScopes().Size() != 1)
    {
        return -1;
    }

    const std::vector<signalr::value> Params { signalr::value(std::string { Scopes.GetScopes()[0].Id.c_str() }), signalr::value(false),
        signalr::value(false), signalr::value(static_cast<uint64_t>(0)), signalr::value(static_cast<uint64_t>(100)) };

    auto Response = std::make_shared<std::promise<int>>();
    auto Future = Response->get_future();
    csp::systems::SystemsManager::Get().GetMultiplayerConnection()->GetSignalRConnection()->Invoke("PageObjectsInScope", signalr::value(Params),
        [Response](const signalr::value& Result, std::exception_ptr Except)
        {
            if (Except)
            {
                Response->set_value(-1);
                return;
            }

            int NumAvatars = 0;
            for (const auto& Item : Result.as_array()[0].as_array())
            {
                mcs::ObjectMessage Message;
                SignalRDeserializer Deserializer { Item };
                Deserializer.ReadValue(Message);
                NumAvatars += Message.GetType() == static_cast<uint64_t>(SpaceEntityType::Avatar) ? 1 : 0;
            }
            Response->set_value(NumAvatars);
        });

    return Future.wait_for(30s) == std::future_status::ready ? Future.get() : -1;
}
}

// Walk through a door between two spaces, and then back again.
CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, TransitionBetweenSpacesTest)
{
    csp::common::String UserId;
    LogInAsNewTestUser(GetUserSystem(), UserId);
    csp::systems::Space FirstSpace;
    csp::systems::Space NextSpace;
    CreateDefaultTestSpace(GetSpaceSystem(), FirstSpace);
    CreateDefaultTestSpace(GetSpaceSystem(), NextSpace);

    uint64_t NextEntityId = 0;
    {
        auto Engine = EnterAndFetch(NextSpace.Id);
        ASSERT_NE(Engine, nullptr);
        NextEntityId = CreateEntity(*Engine, "Next")->GetId();
        Exit();
    }

    // Must outlive the engines, as destroying them calls the destroy callbacks.
    std::set<uint64_t> UpdatedIds;
    std::set<uint64_t> DestroyedIds;
    std::set<uint64_t> CreatedIds;

    auto FirstEngine = EnterAndFetch(FirstSpace.Id);
    ASSERT_NE(FirstEngine, nullptr);
    auto* Parent = CreateEntity(*FirstEngine, "Parent");
    ASSERT_NE(Parent, nullptr);
    auto* Child = CreateEntity(*FirstEngine, "Child", Parent->GetId());
    ASSERT_NE(Child, nullptr);
    auto* Model = static_cast<StaticModelSpaceComponent*>(Child->AddComponent(ComponentType::StaticModel));
    ASSERT_NE(Model, nullptr);
    Model->SetExternalResourceAssetId("AssetId");
    Child->QueueUpdate();
    FirstEngine->ProcessPendingEntityOperations();
    auto* Avatar = CreateAvatar(*FirstEngine, UserId);
    ASSERT_NE(Avatar, nullptr);
    const uint64_t AvatarId = Avatar->GetId();
    EXPECT_EQ(GetNumAvatarsOnServer(FirstSpace.Id), 1);

    auto NextEngine = Precache(NextSpace.Id);
    ASSERT_NE(NextEngine, nullptr);
    auto* NextEntity = NextEngine->FindSpaceEntityById(NextEntityId);
    ASSERT_NE(NextEntity, nullptr);

    for (auto* Engine : { FirstEngine.get(), NextEngine.get() })
    {
        for (SpaceEntity* Entity : *Engine->GetAllEntities())
        {
            Entity->SetDestroyCallback([&DestroyedIds, Id = Entity->GetId()](bool) { DestroyedIds.insert(Id); });
        }
        Engine->SetRemoteEntityCreatedCallback([&CreatedIds](SpaceEntity* Entity) { CreatedIds.insert(Entity->GetId()); });
    }

    // Leave a change waiting to be sent, it shouldn't be lost.
    Child->SetName("ChangedBeforeLeaving");
    Child->QueueUpdate();

    ASSERT_TRUE(Transition(NextSpace.Id, *NextEngine));
    EXPECT_EQ(GetSpaceSystem()->GetCurrentSpace().Id, NextSpace.Id);

    // The space we left is still there to be rendered, without us in it.
    EXPECT_TRUE(FirstEngine->IsPrecached());
    EXPECT_EQ(GetEntityIds(*FirstEngine), (std::set<uint64_t> { Parent->GetId(), Child->GetId() }));
    EXPECT_EQ(FirstEngine->GetNumAvatars(), 0);
    EXPECT_EQ(DestroyedIds, std::set<uint64_t> { AvatarId });
    EXPECT_EQ(GetNumAvatarsOnServer(FirstSpace.Id), 0);
    EXPECT_EQ(Child->GetName(), "ChangedBeforeLeaving");

    // We're live in the next one.
    EXPECT_FALSE(NextEngine->IsPrecached());
    EXPECT_EQ(NextEngine->FindSpaceEntityById(NextEntityId), NextEntity);
    ASSERT_NE(CreateAvatar(*NextEngine, UserId), nullptr);
    EXPECT_EQ(GetNumAvatarsOnServer(NextSpace.Id), 1);
    auto* NewEntity = CreateEntity(*NextEngine, "New");
    ASSERT_NE(NewEntity, nullptr);
    EXPECT_EQ(GetEntityIds(*FirstEngine).size(), 2);

    // Wait for our last change to be stored, then return. Nothing has changed since we left, so nothing should be called.
    ASSERT_NE(PrecacheUntil(FirstSpace.Id,
                  [ChildId = Child->GetId()](OnlineRealtimeEngine& Engine)
                  {
                      auto* Entity = Engine.FindSpaceEntityById(ChildId);
                      return Entity != nullptr && Entity->GetName() == "ChangedBeforeLeaving" && Entity->GetComponents()->Size() == 1;
                  }),
        nullptr);

    for (SpaceEntity* Entity : { Parent, Child })
    {
        Entity->SetUpdateCallback([&UpdatedIds, Id = Entity->GetId()](SpaceEntity*, SpaceEntityUpdateFlags, csp::common::Array<ComponentUpdateInfo>&)
            { UpdatedIds.insert(Id); });
    }
    DestroyedIds.clear();

    ASSERT_TRUE(Transition(FirstSpace.Id, *FirstEngine));
    EXPECT_EQ(GetSpaceSystem()->GetCurrentSpace().Id, FirstSpace.Id);
    EXPECT_EQ(UpdatedIds, std::set<uint64_t> { });
    EXPECT_EQ(DestroyedIds, std::set<uint64_t> { });
    EXPECT_EQ(CreatedIds, std::set<uint64_t> { });
    EXPECT_EQ(FirstEngine->FindSpaceEntityById(Child->GetId()), Child);

    EXPECT_TRUE(NextEngine->IsPrecached());
    EXPECT_EQ(GetEntityIds(*NextEngine), (std::set<uint64_t> { NextEntityId, NewEntity->GetId() }));
    EXPECT_EQ(GetNumAvatarsOnServer(NextSpace.Id), 0);
    ASSERT_NE(CreateAvatar(*FirstEngine, UserId), nullptr);

    // Compare both with entering normally.
    Exit();
    for (const auto& [SpaceId, Engine] : { std::make_pair(FirstSpace.Id, FirstEngine.get()), std::make_pair(NextSpace.Id, NextEngine.get()) })
    {
        auto LiveEngine = EnterAndFetch(SpaceId);
        ASSERT_NE(LiveEngine, nullptr);
        EXPECT_EQ(LiveEngine->GetNumObjects(), 2);
        for (size_t i = 0; i < LiveEngine->GetNumObjects(); ++i)
        {
            auto* Entity = Engine->FindSpaceEntityById(LiveEngine->GetObjectByIndex(i)->GetId());
            ASSERT_NE(Entity, nullptr);
            ExpectEntitiesMatch(*Entity, *LiveEngine->GetObjectByIndex(i));
        }
        Exit();
    }

    DeleteSpace(GetSpaceSystem(), FirstSpace.Id);
    DeleteSpace(GetSpaceSystem(), NextSpace.Id);
    LogOut(GetUserSystem());
}

// Only the space that we're in should run its scripts.
CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, TransitionScriptsTest)
{
    constexpr const char* ScriptText = R"xx(
        globalThis.onTick = () => {
            var model = ThisEntity.getAnimatedModelComponents()[0];
            model.position = [model.position[0] + 1, 0, 0];
        }
        ThisEntity.subscribeToMessage("entityTick", "onTick");
    )xx";

    csp::common::String UserId;
    LogInAsNewTestUser(GetUserSystem(), UserId);

    csp::systems::Space Spaces[2];
    EnginePtr Engines[2];
    AnimatedModelSpaceComponent* Models[2] = { };
    for (int i = 0; i < 2; ++i)
    {
        CreateDefaultTestSpace(GetSpaceSystem(), Spaces[i]);
        auto Engine = EnterAndFetch(Spaces[i].Id);
        ASSERT_NE(Engine, nullptr);
        auto* Entity = CreateEntity(*Engine, "Scripted");
        ASSERT_NE(Entity, nullptr);
        ASSERT_NE(Entity->AddComponent(ComponentType::AnimatedModel), nullptr);
        auto* Script = static_cast<ScriptSpaceComponent*>(Entity->AddComponent(ComponentType::ScriptData));
        ASSERT_NE(Script, nullptr);
        Script->SetScriptSource(ScriptText);
        Entity->QueueUpdate();
        Engine->ProcessPendingEntityOperations();
        const uint64_t EntityId = Entity->GetId();
        Exit();
        Engine.reset();

        Engines[i] = PrecacheUntil(Spaces[i].Id,
            [EntityId](OnlineRealtimeEngine& Engine)
            {
                auto* Entity = Engine.FindSpaceEntityById(EntityId);
                return Entity != nullptr && Entity->GetComponents()->Size() == 2 && !Entity->GetScript().GetScriptSource().IsEmpty();
            });
        ASSERT_NE(Engines[i], nullptr);
        Models[i] = static_cast<AnimatedModelSpaceComponent*>(
            Engines[i]->FindSpaceEntityById(EntityId)->FindFirstComponentOfType(ComponentType::AnimatedModel));
        ASSERT_NE(Models[i], nullptr);
    }

    // There, across, and back. The first isn't in a space, so is the same as entering.
    for (const int Current : { 0, 1, 0 })
    {
        SCOPED_TRACE(Current);
        ASSERT_TRUE(Transition(Spaces[Current].Id, *Engines[Current]));

        const float CurrentX = Models[Current]->GetPosition().X;
        const float OtherX = Models[1 - Current]->GetPosition().X;

        // May take a while, as we need to be elected leader.
        EXPECT_TRUE(ResponseWaiter::WaitFor(
            [&]()
            {
                csp::CSPFoundation::Tick();
                return Models[Current]->GetPosition().X > CurrentX;
            },
            30s));
        EXPECT_EQ(Models[1 - Current]->GetPosition().X, OtherX);
    }

    Exit();
    for (int i = 0; i < 2; ++i)
    {
        DeleteSpace(GetSpaceSystem(), Spaces[i].Id);
    }
    LogOut(GetUserSystem());
}

CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, TransitionFailureTest)
{
    csp::common::String UserId;
    LogInAsNewTestUser(GetUserSystem(), UserId);
    csp::systems::Space FirstSpace;
    csp::systems::Space NextSpace;
    CreateDefaultTestSpace(GetSpaceSystem(), FirstSpace);
    CreateDefaultTestSpace(GetSpaceSystem(), NextSpace);

    auto FirstEngine = EnterAndFetch(FirstSpace.Id);
    ASSERT_NE(FirstEngine, nullptr);

    const auto ExpectStillInFirstSpace = [&]()
    {
        EXPECT_EQ(GetSpaceSystem()->GetCurrentSpace().Id, FirstSpace.Id);
        EXPECT_FALSE(FirstEngine->IsPrecached());
        EXPECT_NE(CreateEntity(*FirstEngine, "Entity"), nullptr);
    };

    // Not precached.
    auto NextEngine = MakeEngine();
    NextEngine->SetEntityFetchCompleteCallback([](uint32_t) { });
    auto [NotPrecached] = AWAIT_PRE(GetSpaceSystem(), TransitionToSpace, RequestPredicate, NextSpace.Id, NextEngine.get());
    EXPECT_EQ(NotPrecached.GetResultCode(), csp::systems::EResultCode::Failed);
    ExpectStillInFirstSpace();

    // A space that doesn't exist.
    NextEngine = Precache(NextSpace.Id);
    ASSERT_NE(NextEngine, nullptr);
    NextEngine->SetEntityFetchCompleteCallback([](uint32_t) { });
    auto [Invalid] = AWAIT_PRE(GetSpaceSystem(), TransitionToSpace, RequestPredicate, "InvalidSpaceId", NextEngine.get());
    EXPECT_EQ(Invalid.GetResultCode(), csp::systems::EResultCode::Failed);
    EXPECT_TRUE(NextEngine->IsPrecached());
    ExpectStillInFirstSpace();

    // Doing anything else during a transition fails, without affecting it.
    auto Transitioned = std::make_shared<std::promise<csp::systems::EResultCode>>();
    auto TransitionedFuture = Transitioned->get_future();
    GetSpaceSystem()->TransitionToSpace(NextSpace.Id, NextEngine.get(),
        [Transitioned](const csp::systems::SpaceResult& Result)
        {
            if (RequestPredicate(Result))
            {
                Transitioned->set_value(Result.GetResultCode());
            }
        });
    auto [Again] = AWAIT_PRE(GetSpaceSystem(), TransitionToSpace, RequestPredicate, NextSpace.Id, NextEngine.get());
    EXPECT_EQ(Again.GetResultCode(), csp::systems::EResultCode::Failed);
    auto [Exited] = AWAIT_PRE(GetSpaceSystem(), ExitSpace, RequestPredicate);
    EXPECT_EQ(Exited.GetResultCode(), csp::systems::EResultCode::Failed);

    ASSERT_EQ(TransitionedFuture.wait_for(30s), std::future_status::ready);
    EXPECT_EQ(TransitionedFuture.get(), csp::systems::EResultCode::Success);
    EXPECT_EQ(GetSpaceSystem()->GetCurrentSpace().Id, NextSpace.Id);

    Exit();
    DeleteSpace(GetSpaceSystem(), FirstSpace.Id);
    DeleteSpace(GetSpaceSystem(), NextSpace.Id);
    LogOut(GetUserSystem());
}
