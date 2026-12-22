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
#include "CSP/Multiplayer/OnlineRealtimeEngine.h"
#include "CSP/Multiplayer/Script/EntityScript.h"
#include "CSP/Multiplayer/SpaceEntity.h"
#include "CSP/Systems/Spaces/SpaceSystem.h"
#include "CSP/Systems/SystemsManager.h"
#include "CSP/Systems/Users/UserSystem.h"
#include "MultiplayerTestRunnerProcess.h"
#include "SpaceSystemTestHelpers.h"
#include "TestHelpers.h"
#include "UserSystemTestHelpers.h"

#include "gtest/gtest.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <set>
#include <string>
#include <thread>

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

// Precaching a space that has never been entered is a success, with no entities. Entering with a precached engine isn't supported yet, but mustn't
// prevent entering with another.
CSP_PUBLIC_TEST(CSPEngine, PrecacheTests, EnterSpaceWithPrecachedEngineFailsTest)
{
    csp::common::String UserId;
    LogInAsNewTestUser(GetUserSystem(), UserId);
    csp::systems::Space Space;
    CreateDefaultTestSpace(GetSpaceSystem(), Space);

    auto PrecachedEngine = Precache(Space.Id);
    ASSERT_NE(PrecachedEngine, nullptr);
    EXPECT_EQ(PrecachedEngine->GetNumEntities(), 0);

    PrecachedEngine->SetEntityFetchCompleteCallback([](uint32_t) { });
    auto [Result] = AWAIT_PRE(GetSpaceSystem(), EnterSpace, RequestPredicate, Space.Id, PrecachedEngine.get());
    EXPECT_EQ(Result.GetResultCode(), csp::systems::EResultCode::Failed);
    EXPECT_FALSE(GetSpaceSystem()->IsInSpace());

    auto LiveEngine = EnterAndFetch(Space.Id);
    ASSERT_NE(LiveEngine, nullptr);
    Exit();

    DeleteSpace(GetSpaceSystem(), Space.Id);
    LogOut(GetUserSystem());
}
