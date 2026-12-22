/*
 * Copyright 2025 Magnopus LLC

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
#include "CSP/Common/ContinuationUtils.h"
#include "CSP/Multiplayer/Components/AudioSpaceComponent.h"
#include "CSP/Multiplayer/Components/ScriptSpaceComponent.h"
#include "CSP/Multiplayer/ContinuationUtils.h"
#include "CSP/Multiplayer/MultiPlayerConnection.h"
#include "CSP/Multiplayer/Script/ScriptSystem.h"
#include "CSP/Multiplayer/SpaceEntity.h"
#include "CSP/Systems/SystemsManager.h"
#include "CSP/Systems/Users/UserSystem.h"
#include "Mocks/SignalRConnectionMock.h"
#include "Multiplayer/ComponentSchema.h"
#include "Multiplayer/MCS/MCSTypes.h"
#include "Multiplayer/SignalRSerializer.h"
#include "Multiplayer/SpaceEntityKeys.h"
#include "Multiplayer/SpaceEntityStatePatcher.h"
#include "RAIIMockLogger.h"
#include "TestHelpers.h"

#include "signalrclient/signalr_value.h"
#include "gtest/gtest.h"
#include <memory>

using namespace csp::multiplayer;
using namespace csp::multiplayer::schema;

namespace
{
class MockEntityCreatedCallback
{
public:
    MOCK_METHOD(void, Call, (csp::multiplayer::SpaceEntity*), ());
};
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, TestSuccessInRemoteGenerateNewAvatarId)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* Connection = SystemsManager.GetMultiplayerConnection();

    std::unique_ptr<csp::multiplayer::OnlineRealtimeEngine> RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };

    EXPECT_CALL(*WebClientMock, SendRequest).Times(0);

    // SignalR populates a result and not an exception
    EXPECT_CALL(
        *SignalRMock, Invoke(Connection->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::GENERATE_OBJECT_IDS), ::testing::_, ::testing::_))
        .WillOnce(
            [](const std::string& /**/, const signalr::value& /**/,
                std::function<void(const signalr::value&, std::exception_ptr)> /**/) -> async::task<std::tuple<signalr::value, std::exception_ptr>>
            {
                // For some reason the ID value has to be an array :/
                std::vector<signalr::value> ids;
                ids.emplace_back(signalr::value(uint64_t(55)));
                // Construct a signalr::value that holds an array of those IDs
                signalr::value Value(ids);

                return async::make_task(std::make_tuple(Value, std::exception_ptr(nullptr)));
            });

    RealtimeEngine->RemoteGenerateNewAvatarId()
        .then(async::inline_scheduler(),
            [](async::task<uint64_t> Result)
            {
                EXPECT_FALSE(Result.get_exception());
                EXPECT_EQ(Result.get(), uint64_t(55));
            })
        .then(async::inline_scheduler(), [](async::task<void> CheckForErrorsTask)
            { EXPECT_FALSE(CheckForErrorsTask.get_exception()); }); // This is to be paranoid and guard against errors in writing the test, as async++
                                                                    // will catch exceptions and convert to a friendly cancel if they occur.
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, TestErrorInRemoteGenerateNewAvatarId)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* Connection = SystemsManager.GetMultiplayerConnection();

    std::unique_ptr<csp::multiplayer::OnlineRealtimeEngine> RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };

    EXPECT_CALL(*WebClientMock, SendRequest).Times(0);

    // SignalR populates an exception
    EXPECT_CALL(
        *SignalRMock, Invoke(Connection->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::GENERATE_OBJECT_IDS), ::testing::_, ::testing::_))
        .WillOnce(
            [](const std::string& /**/, const signalr::value& /**/, std::function<void(const signalr::value&, std::exception_ptr)> /**/)
            {
                return async::make_task(
                    std::make_tuple(signalr::value("Irrelevant value"), std::make_exception_ptr(std::runtime_error("mock exception"))));
            });

    RealtimeEngine->RemoteGenerateNewAvatarId()
        .then(
            [](async::task<uint64_t> Result)
            {
                EXPECT_TRUE(Result.get_exception());
                try
                {
                    std::rethrow_exception(Result.get_exception());
                }
                catch (const std::runtime_error& error)
                {
                    EXPECT_EQ(std::string(error.what()), std::string("Multiplayer Error. mock exception"));
                }
            })
        .then(async::inline_scheduler(), [](async::task<void> CheckForErrorsTask)
            { EXPECT_FALSE(CheckForErrorsTask.get_exception()); }); // This is to be paranoid and guard against errors in writing the test, as async++
                                                                    // will catch exceptions and convert to a friendly cancel if they occur.
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, TestSuccessInSendNewAvatarObjectMessage)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* Connection = SystemsManager.GetMultiplayerConnection();

    std::unique_ptr<csp::multiplayer::OnlineRealtimeEngine> RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };

    EXPECT_CALL(*WebClientMock, SendRequest).Times(0);

    // SignalR populates a result and not an exception
    EXPECT_CALL(
        *SignalRMock, Invoke(Connection->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::SEND_OBJECT_MESSAGE), ::testing::_, ::testing::_))
        .WillOnce(
            [](const std::string& /**/, const signalr::value& /**/,
                std::function<void(const signalr::value&, std::exception_ptr)> /**/) -> async::task<std::tuple<signalr::value, std::exception_ptr>>
            { return async::make_task(std::make_tuple(signalr::value(true), std::exception_ptr(nullptr))); });

    const SpaceTransform& UserTransform
        = { csp::common::Vector3 { 1.452322f, 2.34f, 3.45f }, csp::common::Vector4 { 4.1f, 5.1f, 6.1f, 7.1f }, csp::common::Vector3 { 1, 1, 1 } };
    bool IsVisible = true;

    const auto LoginState = SystemsManager.GetUserSystem()->GetLoginState();

    async::spawn(async::inline_scheduler(), []() { return uint64_t(55); }) // This continuation takes the ID as its input
        .then(async::inline_scheduler(),
            RealtimeEngine->SendNewAvatarObjectMessage("Username", LoginState.GetUserId(), UserTransform, IsVisible, "AvatarId", AvatarState::Idle,
                AvatarPlayMode::Default, LocomotionModel::Grounded))
        .then(async::inline_scheduler(),
            [](async::task<uint64_t> Id)
            {
                EXPECT_FALSE(Id.get_exception());
                EXPECT_EQ(Id.get(), 55);
            })
        .then(async::inline_scheduler(), [](async::task<void> CheckForErrorsTask)
            { EXPECT_FALSE(CheckForErrorsTask.get_exception()); }); // This is to be paranoid and guard against errors in writing the test, as async++
                                                                    // will catch exceptions and convert to a friendly cancel if they occur.
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, TestErrorInSendNewAvatarObjectMessage)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* Connection = SystemsManager.GetMultiplayerConnection();

    std::unique_ptr<csp::multiplayer::OnlineRealtimeEngine> RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };

    EXPECT_CALL(*WebClientMock, SendRequest).Times(0);

    // SignalR populates an exception
    EXPECT_CALL(
        *SignalRMock, Invoke(Connection->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::SEND_OBJECT_MESSAGE), ::testing::_, ::testing::_))
        .WillOnce(
            [](const std::string& /**/, const signalr::value& /**/,
                std::function<void(const signalr::value&, std::exception_ptr)> /**/) -> async::task<std::tuple<signalr::value, std::exception_ptr>>
            {
                return async::make_task(
                    std::make_tuple(signalr::value("Irrelevent Value"), std::make_exception_ptr(std::runtime_error("mock exception"))));
            });

    const SpaceTransform& UserTransform
        = { csp::common::Vector3 { 1.452322f, 2.34f, 3.45f }, csp::common::Vector4 { 4.1f, 5.1f, 6.1f, 7.1f }, csp::common::Vector3 { 1, 1, 1 } };
    bool IsVisible = true;

    const auto LoginState = SystemsManager.GetUserSystem()->GetLoginState();

    async::spawn(async::inline_scheduler(), []() { return uint64_t(55); }) // This continuation takes the ID as its input
        .then(async::inline_scheduler(),
            RealtimeEngine->SendNewAvatarObjectMessage("Username", LoginState.GetUserId(), UserTransform, IsVisible, "AvatarId", AvatarState::Idle,
                AvatarPlayMode::Default, LocomotionModel::Grounded))
        .then(async::inline_scheduler(),
            [](async::task<uint64_t> Id)
            {
                EXPECT_TRUE(Id.get_exception());
                try
                {
                    std::rethrow_exception(Id.get_exception());
                }
                catch (const std::runtime_error& error)
                {
                    EXPECT_EQ(std::string(error.what()), std::string("Multiplayer Error. mock exception"));
                }
            })
        .then(async::inline_scheduler(), [](async::task<void> CheckForErrorsTask)
            { EXPECT_FALSE(CheckForErrorsTask.get_exception()); }); // This is to be paranoid and guard against errors in writing the test, as async++
                                                                    // will catch exceptions and convert to a friendly cancel if they occur.
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, TestSuccessInCreateNewLocalAvatar)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();

    std::unique_ptr<csp::multiplayer::OnlineRealtimeEngine> RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };

    using MockEntityCreatedCallback = testing::MockFunction<void(SpaceEntity*)>;
    MockEntityCreatedCallback MockCallback;

    const csp::common::String Username = "Username";
    const csp::common::String AvatarId = "AvatarId";
    AvatarState AvatarState = AvatarState::Flying;
    AvatarPlayMode AvatarPlayMode = AvatarPlayMode::Creator;
    const auto LocomotionModel = LocomotionModel::FreeCamera;
    const uint64_t Id = 55;
    const SpaceTransform UserTransform
        = { csp::common::Vector3 { 1.452322f, 2.34f, 3.45f }, csp::common::Vector4 { 4.1f, 5.1f, 6.1f, 7.1f }, csp::common::Vector3 { 1, 1, 1 } };
    bool IsVisible = true;

    EXPECT_CALL(*WebClientMock, SendRequest).Times(0);

    EXPECT_CALL(MockCallback, Call(::testing::_))
        .WillOnce(::testing::Invoke(
            [Id, &Username, &AvatarId, AvatarState, AvatarPlayMode, LocomotionModel, IsVisible](SpaceEntity* CreatedSpaceEntity)
            {
                ASSERT_NE(CreatedSpaceEntity, nullptr);
                ASSERT_EQ(CreatedSpaceEntity->GetId(), Id);
                ASSERT_EQ(CreatedSpaceEntity->GetName(), Username);

                ASSERT_EQ(CreatedSpaceEntity->GetComponents()->Size(), 1);

                ComponentBase* AvatarComponentBase = CreatedSpaceEntity->GetComponent(0);
                ASSERT_EQ(AvatarComponentBase->GetComponentType(), ComponentType::AvatarData);

                AvatarSpaceComponent* AvatarComponent = dynamic_cast<AvatarSpaceComponent*>(AvatarComponentBase);
                ASSERT_NE(AvatarComponent, nullptr);
                ASSERT_EQ(AvatarComponent->GetAvatarId(), AvatarId);
                ASSERT_EQ(AvatarComponent->GetAvatarPlayMode(), AvatarPlayMode);
                ASSERT_EQ(AvatarComponent->GetState(), AvatarState);
                ASSERT_EQ(AvatarComponent->GetLocomotionModel(), LocomotionModel);
                ASSERT_EQ(AvatarComponent->GetIsVisible(), IsVisible);
            }));

    const auto LoginState = SystemsManager.GetUserSystem()->GetLoginState();

    async::spawn(async::inline_scheduler(), []()
        { return async::make_task(uint64_t { 55 }); }) // This continuation takes the ID (and another void return from a when_all branch) as its input
        .then(async::inline_scheduler(),
            RealtimeEngine->CreateNewLocalAvatar(Username, LoginState.GetUserId(), UserTransform, IsVisible, AvatarId, AvatarState, AvatarPlayMode,
                LocomotionModel, MockCallback.AsStdFunction()));
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, TestErrorLoggedFromWholeCreateAvatarChain)
{
    RAIIMockLogger MockLogger { };
    csp::systems::SystemsManager::Get().GetLogSystem()->SetSystemLevel(csp::common::LogLevel::Log);

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    std::unique_ptr<csp::multiplayer::OnlineRealtimeEngine> RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };

    EXPECT_CALL(*WebClientMock, SendRequest).Times(0);

    // SignalR populates an exception
    EXPECT_CALL(*SignalRMock, Invoke)
        .WillOnce(
            [](const std::string& /**/, const signalr::value& /**/, std::function<void(const signalr::value&, std::exception_ptr)> /**/)
            {
                return async::make_task(std::make_tuple(signalr::value("Irrelevent Value"),
                    std::make_exception_ptr(csp::common::continuations::ErrorCodeException(ErrorCode::None, "mock exception"))));
            });

    using MockEntityCreatedCallback = testing::MockFunction<void(SpaceEntity*)>;
    MockEntityCreatedCallback MockCallback;

    // Expect the callback gets nullptr (not the greatest error return...)
    EXPECT_CALL(MockCallback, Call(nullptr));

    // Expect that we log the error message
    const csp::common::String ErrorMsg = "Failed to create Avatar. Exception: Multiplayer Error. mock exception";
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Error, ErrorMsg)).Times(1);

    const SpaceTransform UserTransform
        = { csp::common::Vector3 { 1.452322f, 2.34f, 3.45f }, csp::common::Vector4 { 4.1f, 5.1f, 6.1f, 7.1f }, csp::common::Vector3 { 1, 1, 1 } };
    bool IsVisible = true;

    const auto LoginState = SystemsManager.GetUserSystem()->GetLoginState();

    RealtimeEngine->CreateAvatar("Username", LoginState.GetUserId(), UserTransform, IsVisible, AvatarState::Idle, "AvatarId", AvatarPlayMode::Default,
        LocomotionModel::Grounded, MockCallback.AsStdFunction());
}

// This ensures the callback fires only once, with nullptr if the internal GenerateObjectIds fails.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, CreateEntityGenerateObjectIdsFailureTest)
{
    RAIIMockLogger MockLogger { };
    csp::systems::SystemsManager::Get().GetLogSystem()->SetSystemLevel(csp::common::LogLevel::Log);

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    std::unique_ptr<csp::multiplayer::OnlineRealtimeEngine> RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };

    EXPECT_CALL(*WebClientMock, SendRequest).Times(0);

    // SignalR populates an exception
    EXPECT_CALL(*SignalRMock, Invoke)
        .WillOnce(
            [](const std::string& Method, const signalr::value& /**/, std::function<void(const signalr::value&, std::exception_ptr)> Callback)
            {
                // Create a method map to get the correct hub method string value
                csp::multiplayer::MultiplayerHubMethodMap HubMethods;

                if (Method == HubMethods.Get(csp::multiplayer::MultiplayerHubMethod::GENERATE_OBJECT_IDS))
                {
                    // Fail this method by returning an exception
                    signalr::value Value { };
                    const auto ExceptionPtr = std::make_exception_ptr(std::runtime_error { "fail" });

                    Callback(signalr::value { }, ExceptionPtr);

                    return async::make_task(std::make_tuple(Value, ExceptionPtr));
                }
                else
                {
                    signalr::value Value { };
                    return async::make_task(std::make_tuple(Value, std::exception_ptr { nullptr }));
                }
            });

    using MockEntityCreatedCallback = testing::MockFunction<void(SpaceEntity*)>;
    MockEntityCreatedCallback MockCallback;

    // Expect the callback is called only once, returning nullptr (not the greatest error return...)
    EXPECT_CALL(MockCallback, Call(nullptr)).Times(1);

    // Expect that we log the error message once and only once
    const csp::common::String ErrorMsg = "Failed to generate object ID.";
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Error, testing::HasSubstr(ErrorMsg))).Times(1);

    const SpaceTransform Transform = { csp::common::Vector3::Zero(), csp::common::Vector4::Identity(), csp::common::Vector3::One() };

    RealtimeEngine->CreateEntity("Mock Entity", Transform, nullptr, MockCallback.AsStdFunction());
}

// This ensures the callback fires only once, with nullptr if the internal SendObjectMessage fails.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, CreateEntitySendObjectMessageFailureTest)
{
    RAIIMockLogger MockLogger { };
    csp::systems::SystemsManager::Get().GetLogSystem()->SetSystemLevel(csp::common::LogLevel::Log);

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    std::unique_ptr<csp::multiplayer::OnlineRealtimeEngine> RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };

    bool SendObjectMessageCalled = false;

    EXPECT_CALL(*WebClientMock, SendRequest).Times(0);

    // SignalR populates an exception
    EXPECT_CALL(*SignalRMock, Invoke)
        .WillRepeatedly(
            [&SendObjectMessageCalled](
                const std::string& Method, const signalr::value& /**/, std::function<void(const signalr::value&, std::exception_ptr)> Callback)
            {
                // Create a method map to get the correct hub method string value
                csp::multiplayer::MultiplayerHubMethodMap HubMethods;

                if (Method == HubMethods.Get(csp::multiplayer::MultiplayerHubMethod::SEND_OBJECT_MESSAGE))
                {
                    SendObjectMessageCalled = true;

                    // Fail this method by returning an exception
                    signalr::value Value { };
                    const auto ExceptionPtr = std::make_exception_ptr(std::runtime_error { "fail" });

                    Callback(signalr::value { }, ExceptionPtr);

                    return async::make_task(std::make_tuple(Value, ExceptionPtr));
                }
                else
                {
                    // Don't return an exception, as we want this call to succeed
                    const auto ExceptionPtr = std::exception_ptr { nullptr };

                    // Return a valid object id
                    std::vector<signalr::value> ParamsV { signalr::value { static_cast<uint64_t>(1ull) } };
                    signalr::value Params { ParamsV };

                    Callback(Params, ExceptionPtr);

                    return async::make_task(std::make_tuple(Params, ExceptionPtr));
                }
            });

    using MockEntityCreatedCallback = testing::MockFunction<void(SpaceEntity*)>;
    MockEntityCreatedCallback MockCallback;

    // Expect the callback is called only once, returning nullptr (not the greatest error return...)
    EXPECT_CALL(MockCallback, Call(nullptr)).Times(1);

    // Expect that we log the error message once and only once
    const csp::common::String ErrorMsg = "Failed to create object.";
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Error, testing::HasSubstr(ErrorMsg))).Times(1);

    const SpaceTransform Transform = { csp::common::Vector3::Zero(), csp::common::Vector4::Identity(), csp::common::Vector3::One() };
    RealtimeEngine->CreateEntity("Mock Entity", Transform, nullptr, MockCallback.AsStdFunction());

    EXPECT_TRUE(SendObjectMessageCalled);
}

// This ensures the callback fires only once, with false if the internal SendObjectPatches fails.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, DestroyEntitySendObjectPatchesFailureTest)
{
    RAIIMockLogger MockLogger { };
    csp::systems::SystemsManager::Get().GetLogSystem()->SetSystemLevel(csp::common::LogLevel::Log);

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    std::unique_ptr<csp::multiplayer::OnlineRealtimeEngine> RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };

    bool SendObjectPatchesCalled = false;

    using MockEntityDestroyedCallback = testing::MockFunction<void(bool)>;
    MockEntityDestroyedCallback MockCallback;

    // Expect the callback is called only once, returning false
    EXPECT_CALL(MockCallback, Call(false)).Times(1);

    // Expect that we log the error message once and only once
    const csp::common::String ErrorMsg = "Failed to destroy entity.";
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Error, testing::HasSubstr(ErrorMsg))).Times(1);

    EXPECT_CALL(*WebClientMock, SendRequest).Times(0);

    // SignalR populates an exception
    EXPECT_CALL(*SignalRMock, Invoke)
        .WillRepeatedly(
            [&SendObjectPatchesCalled, &RealtimeEngine](
                const std::string& Method, const signalr::value&, std::function<void(const signalr::value&, std::exception_ptr)> Callback)
            {
                // Create a method map to get the correct hub method string value
                csp::multiplayer::MultiplayerHubMethodMap HubMethods;

                if (Method == HubMethods.Get(csp::multiplayer::MultiplayerHubMethod::GENERATE_OBJECT_IDS))
                {
                    // Don't return an exception, as we want this call to succeed
                    const auto ExceptionPtr = std::exception_ptr { nullptr };

                    // Return a valid object id
                    std::vector<signalr::value> ParamsV { signalr::value { static_cast<uint64_t>(1ull) } };
                    signalr::value Params { ParamsV };

                    Callback(Params, ExceptionPtr);

                    return async::make_task(std::make_tuple(Params, ExceptionPtr));
                }
                else if (Method == HubMethods.Get(csp::multiplayer::MultiplayerHubMethod::SEND_OBJECT_MESSAGE))
                {
                    // Don't return an exception, as we want this call to succeed
                    const auto ExceptionPtr = std::exception_ptr { nullptr };

                    // Create a space entity patch
                    SpaceEntity Entity { RealtimeEngine.get(), RealtimeEngine->GetScriptSystem(),
                        csp::systems::SystemsManager::Get().GetLogSystem() };
                    csp::multiplayer::mcs::ObjectPatch Patch = Entity.GetStatePatcher()->CreateObjectPatch();
                    csp::multiplayer::SignalRSerializer Serializer;
                    Serializer.WriteValue(Patch);

                    std::vector<signalr::value> ParamsV { Serializer.Get() };
                    signalr::value Params { ParamsV };

                    Callback(Params, ExceptionPtr);

                    return async::make_task(std::make_tuple(Params, ExceptionPtr));
                }
                else
                {
                    SendObjectPatchesCalled = true;

                    // Fail this method by returning an exception
                    signalr::value Value { };
                    const auto ExceptionPtr = std::make_exception_ptr(std::runtime_error { "fail" });

                    Callback(signalr::value { }, ExceptionPtr);

                    return async::make_task(std::make_tuple(Value, ExceptionPtr));
                }
            });

    const SpaceTransform Transform = { csp::common::Vector3::Zero(), csp::common::Vector4::Identity(), csp::common::Vector3::One() };
    SpaceEntity* Entity = nullptr;
    RealtimeEngine->CreateEntity("Mock Entity", Transform, nullptr, [&Entity](SpaceEntity* CreatedEntity) { Entity = CreatedEntity; });

    Entity->Destroy(MockCallback.AsStdFunction());

    EXPECT_TRUE(SendObjectPatchesCalled);
}

// This ensures the callback fires only once, with nullptr if the internal GenerateObjectIds fails.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, CreateAvatarGenerateObjectIdsFailureTest)
{
    RAIIMockLogger MockLogger { };
    csp::systems::SystemsManager::Get().GetLogSystem()->SetSystemLevel(csp::common::LogLevel::Log);

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    std::unique_ptr<csp::multiplayer::OnlineRealtimeEngine> RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };

    EXPECT_CALL(*WebClientMock, SendRequest).Times(0);

    // SignalR populates an exception
    EXPECT_CALL(*SignalRMock, Invoke)
        .WillOnce(
            [](const std::string& Method, const signalr::value& /**/, std::function<void(const signalr::value&, std::exception_ptr)> Callback)
            {
                // Create a method map to get the correct hub method string value
                csp::multiplayer::MultiplayerHubMethodMap HubMethods;

                if (Method == HubMethods.Get(csp::multiplayer::MultiplayerHubMethod::GENERATE_OBJECT_IDS))
                {
                    // Fail this method by returning an exception
                    signalr::value Value { };
                    const auto ExceptionPtr
                        = std::make_exception_ptr(csp::common::continuations::ErrorCodeException { csp::multiplayer::ErrorCode::Unknown, "fail" });

                    Callback(Value, ExceptionPtr);
                    return async::make_task(std::make_tuple(Value, ExceptionPtr));
                }
                else
                {
                    signalr::value Value { };
                    return async::make_task(std::make_tuple(Value, std::exception_ptr { nullptr }));
                }
            });

    using MockEntityCreatedCallback = testing::MockFunction<void(SpaceEntity*)>;
    MockEntityCreatedCallback MockCallback;

    // Expect the callback is called only once, returning nullptr (not the greatest error return...)
    EXPECT_CALL(MockCallback, Call(nullptr)).Times(1);

    // Expect that we log the error message once and only once
    const csp::common::String ErrorMsg = "fail";
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Error, testing::HasSubstr(ErrorMsg))).Times(1);

    const SpaceTransform Transform = { csp::common::Vector3::Zero(), csp::common::Vector4::Identity(), csp::common::Vector3::One() };
    const auto LoginState = SystemsManager.GetUserSystem()->GetLoginState();

    RealtimeEngine->CreateAvatar("Username", LoginState.GetUserId(), Transform, true, AvatarState::Idle, "AvatarId", AvatarPlayMode::Default,
        LocomotionModel::Grounded, MockCallback.AsStdFunction());
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, CreateAvatarSendObjectMessageFailureTest)
{
    RAIIMockLogger MockLogger { };
    csp::systems::SystemsManager::Get().GetLogSystem()->SetSystemLevel(csp::common::LogLevel::Log);

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    std::unique_ptr<csp::multiplayer::OnlineRealtimeEngine> RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };

    bool SendObjectMessageCalled = false;

    EXPECT_CALL(*WebClientMock, SendRequest).Times(0);

    // SignalR populates an exception
    EXPECT_CALL(*SignalRMock, Invoke)
        .WillRepeatedly(
            [&SendObjectMessageCalled](
                const std::string& Method, const signalr::value& /**/, std::function<void(const signalr::value&, std::exception_ptr)> Callback)
            {
                // Create a method map to get the correct hub method string value
                csp::multiplayer::MultiplayerHubMethodMap HubMethods;

                if (Method == HubMethods.Get(csp::multiplayer::MultiplayerHubMethod::SEND_OBJECT_MESSAGE))
                {
                    SendObjectMessageCalled = true;

                    // Fail this method by returning an exception
                    signalr::value Value { };
                    const auto ExceptionPtr
                        = std::make_exception_ptr(csp::common::continuations::ErrorCodeException { csp::multiplayer::ErrorCode::Unknown, "fail" });

                    Callback(Value, ExceptionPtr);
                    return async::make_task(std::make_tuple(Value, ExceptionPtr));
                }
                else
                {
                    // Don't return an exception, as we want this call to succeed
                    const auto ExceptionPtr = std::exception_ptr { nullptr };

                    // Return a valid object id
                    std::vector<signalr::value> ParamsV { signalr::value { static_cast<uint64_t>(1ull) } };
                    signalr::value Params { ParamsV };

                    Callback(Params, ExceptionPtr);

                    return async::make_task(std::make_tuple(Params, ExceptionPtr));
                }
            });

    using MockEntityCreatedCallback = testing::MockFunction<void(SpaceEntity*)>;
    MockEntityCreatedCallback MockCallback;

    // Expect the callback is called only once, returning nullptr (not the greatest error return...)
    EXPECT_CALL(MockCallback, Call(nullptr)).Times(1);

    // Expect that we log the error message once and only once
    const csp::common::String ErrorMsg = "fail";
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Error, testing::HasSubstr(ErrorMsg))).Times(1);

    const SpaceTransform Transform = { csp::common::Vector3::Zero(), csp::common::Vector4::Identity(), csp::common::Vector3::One() };
    const auto LoginState = SystemsManager.GetUserSystem()->GetLoginState();

    RealtimeEngine->CreateAvatar("Username", LoginState.GetUserId(), Transform, true, AvatarState::Idle, "AvatarId", AvatarPlayMode::Default,
        LocomotionModel::Grounded, MockCallback.AsStdFunction());
}

// This creates a function that can be used to mock `SignalRMock::Invoke`, specifically for tests that
// deal with entity creation (which is all it knows how to deal with, it'll explicitly fail in other
// scenarios).
static auto MakeSingleEntityCreationInvoker(uint64_t ObjectId = 42)
{
    return [ObjectId](const std::string& Method, const signalr::value& RequestParams,
               std::function<void(const signalr::value&, std::exception_ptr)> Callback)
    {
        const auto Respond = [&Callback](signalr::value Response, std::exception_ptr Error = { })
        {
            Callback(Response, Error);
            return async::make_task(std::make_tuple(std::move(Response), std::move(Error)));
        };

        const auto HubMethods = csp::multiplayer::MultiplayerHubMethodMap { };

        if (Method == HubMethods.Get(csp::multiplayer::MultiplayerHubMethod::GENERATE_OBJECT_IDS))
        {
            return Respond(std::vector<signalr::value> { { ObjectId } });
        }

        if (Method == HubMethods.Get(csp::multiplayer::MultiplayerHubMethod::SEND_OBJECT_MESSAGE))
        {
            const auto Messages = [&RequestParams]
            {
                auto Deserializer = csp::multiplayer::SignalRDeserializer { RequestParams };
                auto Messages = std::vector<mcs::ObjectMessage> { };
                Deserializer.ReadValue(Messages);
                return Messages;
            }();

            if (Messages.empty() || Messages.front().GetId() != ObjectId)
            {
                return Respond({ }, std::make_exception_ptr(std::runtime_error { "Mock called with unexpected params." }));
            }

            return Respond({ });
        }

        return Respond({ }, std::make_exception_ptr(std::runtime_error { "Message type unhandled by mock." }));
    };
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, ConstructWithComponentSchema)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const auto ExampleSchemaId = ComponentSchema::TypeIdType { 666 };

    const auto Components = csp::common::Array<ComponentSchema> {
        {
            ExampleSchemaId,
            "Example",
            csp::common::Array<ComponentProperty> {
                {
                    ComponentProperty::KeyType { 42 },
                    "value",
                    PlainValue<std::string> { "DefaultValue" },
                },
            },
        },
    };

    auto Engine = OnlineRealtimeEngine {
        *SystemsManager.GetMultiplayerConnection(),
        *SystemsManager.GetLogSystem(),
        *SystemsManager.GetEventBus(),
        Components,
    };

    EXPECT_CALL(*SignalRMock, Invoke).WillRepeatedly(MakeSingleEntityCreationInvoker());

    auto [Entity] = AWAIT(&Engine, CreateEntity, "SchemaEntity", csp::multiplayer::SpaceTransform { }, csp::common::Optional<uint64_t> { });
    ASSERT_NE(Entity, nullptr);

    EXPECT_NE(Entity->AddComponentByTypeId(ExampleSchemaId), nullptr);
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, ConstructFromJsonWithComponentSchemas)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const auto AllPropertyTypesSchemaId = ComponentSchema::TypeIdType { 123 };
    const auto InvalidSchemaId = ComponentSchema::TypeIdType { 789 };
    const auto EmptySchemaId = ComponentSchema::TypeIdType { 456 };

    constexpr auto RawJsonFirstFile = R"([
        {
            "typeId": 123,
            "name": "AllPropertyTypesComponent",
            "properties": [
                {
                    "key": 0,
                    "name": "stringProperty",
                    "type": "string",
                    "defaultValue": "hello"
                },
                {
                    "key": 1,
                    "name": "floatProperty",
                    "type": "float",
                    "defaultValue": 1.5
                },
                {
                    "key": 2,
                    "name": "intProperty",
                    "type": "int",
                    "defaultValue": 42
                },
                {
                    "key": 3,
                    "name": "boolProperty",
                    "type": "bool",
                    "defaultValue": true
                },
                {
                    "key": 4,
                    "name": "vec2Property",
                    "type": "vec2",
                    "defaultValue": [1.0, 2.0]
                },
                {
                    "key": 5,
                    "name": "vec3Property",
                    "type": "vec3",
                    "defaultValue": [1.0, 2.0, 3.0]
                },
                {
                    "key": 6,
                    "name": "vec4Property",
                    "type": "vec4",
                    "defaultValue": [1.0, 2.0, 3.0, 4.0]
                }
            ]
        }
    ])";

    constexpr auto RawJsonThirdFile = R"([
        {
            "typeId": 789,
            "name": "InvalidComponent",
            "properties": [
                {
                    "key": 0,
                    "name": "missingTypeProperty",
                    "defaultValue": "hello"
                }
            ]
        },
        {
            "typeId": 456,
            "name": "EmptyComponent",
            "properties": []
        }
    ])";

    const auto JsonSchemas = csp::common::List<csp::common::String> {
        csp::common::String { RawJsonFirstFile },
        csp::common::String { "this is not json at all" },
        csp::common::String { RawJsonThirdFile },
    };

    auto Engine = OnlineRealtimeEngine {
        *SystemsManager.GetMultiplayerConnection(),
        *SystemsManager.GetLogSystem(),
        *SystemsManager.GetEventBus(),
        JsonSchemas,
    };

    EXPECT_CALL(*SignalRMock, Invoke).WillRepeatedly(MakeSingleEntityCreationInvoker());

    auto [Entity] = AWAIT(&Engine, CreateEntity, "SchemaEntity", csp::multiplayer::SpaceTransform { }, csp::common::Optional<uint64_t> { });
    ASSERT_NE(Entity, nullptr);

    EXPECT_NE(Entity->AddComponentByTypeId(AllPropertyTypesSchemaId), nullptr);
    EXPECT_NE(Entity->AddComponentByTypeId(EmptySchemaId), nullptr);
    EXPECT_EQ(Entity->AddComponentByTypeId(InvalidSchemaId), nullptr);
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, RealtimeEngineCanBeDestructedAfterSystemsShutdown)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    csp::multiplayer::OnlineRealtimeEngine* RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };
    RealtimeEngine->EnableLeaderElection(); // Neccesary to make LeaderElectionManager not null internally, such that we trigger the appropriate
                                            // destruction path in realtime engine
    csp::CSPFoundation::Shutdown();
    delete RealtimeEngine; // Should not crash
}

namespace
{
/* Helpers for testing reactions to incompatible component data */
std::map<uint16_t, mcs::ItemComponentData> MakeIncompatibleVolumePropComponent()
{
    /* Incompatible because volume on the audio component is not a string */
    const auto IncompatibleVolumeProp = std::map<uint16_t, mcs::ItemComponentData> { { static_cast<uint16_t>(AudioPropertyKeys::Volume),
        mcs::ItemComponentData { std::string { "Loud" } } } };

    std::map<uint16_t, mcs::ItemComponentData> Properties = IncompatibleVolumeProp;
    Properties[COMPONENT_KEY_COMPONENTTYPE] = mcs::ItemComponentData { static_cast<uint64_t>(ComponentType::Audio) };
    return { { 0, mcs::ItemComponentData { Properties } } };
}

std::map<uint16_t, mcs::ItemComponentData> MakeAudioComponentWithVolume(float Volume)
{
    const auto Properties = std::map<uint16_t, mcs::ItemComponentData> {
        { COMPONENT_KEY_COMPONENTTYPE, mcs::ItemComponentData { static_cast<uint64_t>(ComponentType::Audio) } },
        { static_cast<uint16_t>(AudioPropertyKeys::Volume), mcs::ItemComponentData { Volume } },
    };
    return { { 0, mcs::ItemComponentData { Properties } } };
}

std::map<uint16_t, mcs::ItemComponentData> MakeUnknownComponent()
{
    // 999999 is not a component type that exists
    const auto Properties
        = std::map<uint16_t, mcs::ItemComponentData> { { COMPONENT_KEY_COMPONENTTYPE, mcs::ItemComponentData { uint64_t { 999999 } } } };
    return { { 0, mcs::ItemComponentData { Properties } } };
}

}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, RemoteEntityWithIncompatiblePropertyCreatesComponent)
{
    RAIIMockLogger MockLogger { };
    EXPECT_CALL(MockLogger.MockLogCallback, Call).Times(testing::AnyNumber());
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Warning, testing::HasSubstr("Incompatible property"))).Times(1);

    std::unique_ptr<OnlineRealtimeEngine> Engine { csp::systems::SystemsManager::Get().MakeOnlineRealtimeEngine() };

    Engine->OnObjectMessage(ToServerParams(
        mcs::ObjectMessage { 1, static_cast<uint64_t>(SpaceEntityType::Object), true, true, 0, { }, MakeIncompatibleVolumePropComponent() }));
    Engine->ProcessPendingEntityOperations();

    ASSERT_NE(Engine->FindSpaceEntityById(1), nullptr);
    const auto* Component = Engine->FindSpaceEntityById(1)->GetComponent(0);
    ASSERT_NE(Component, nullptr);
    EXPECT_EQ((*Component->GetProperties()) [static_cast<uint32_t>(AudioPropertyKeys::Volume)], csp::common::ReplicatedValue { "Loud" });
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, RemotePatchWithUnknownTypeDoesNotCreateComponent)
{
    RAIIMockLogger MockLogger { };
    EXPECT_CALL(MockLogger.MockLogCallback, Call).Times(testing::AnyNumber());
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Warning, testing::HasSubstr("Unknown component type"))).Times(1);

    std::unique_ptr<OnlineRealtimeEngine> Engine { csp::systems::SystemsManager::Get().MakeOnlineRealtimeEngine() };

    Engine->OnObjectMessage(
        ToServerParams(mcs::ObjectMessage { 1, static_cast<uint64_t>(SpaceEntityType::Object), true, true, 0, { }, std::nullopt }));
    Engine->ProcessPendingEntityOperations();
    Engine->OnObjectPatch(ToServerParams(mcs::ObjectPatch { 1, 0, false, false, { }, MakeUnknownComponent() }));
    Engine->ProcessPendingEntityOperations();

    ASSERT_NE(Engine->FindSpaceEntityById(1), nullptr);
    EXPECT_EQ(Engine->FindSpaceEntityById(1)->GetComponent(0), nullptr);
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, RemotePatchWithIncompatiblePropertyCreatesComponent)
{
    RAIIMockLogger MockLogger { };
    EXPECT_CALL(MockLogger.MockLogCallback, Call).Times(testing::AnyNumber());
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Warning, testing::HasSubstr("Incompatible property"))).Times(1);

    std::unique_ptr<OnlineRealtimeEngine> Engine { csp::systems::SystemsManager::Get().MakeOnlineRealtimeEngine() };

    Engine->OnObjectMessage(
        ToServerParams(mcs::ObjectMessage { 1, static_cast<uint64_t>(SpaceEntityType::Object), true, true, 0, { }, std::nullopt }));
    Engine->ProcessPendingEntityOperations();
    Engine->OnObjectPatch(ToServerParams(mcs::ObjectPatch { 1, 0, false, false, { }, MakeIncompatibleVolumePropComponent() }));
    Engine->ProcessPendingEntityOperations();

    ASSERT_NE(Engine->FindSpaceEntityById(1), nullptr);
    const auto* Component = Engine->FindSpaceEntityById(1)->GetComponent(0);
    ASSERT_NE(Component, nullptr);
    EXPECT_EQ((*Component->GetProperties()) [static_cast<uint32_t>(AudioPropertyKeys::Volume)], csp::common::ReplicatedValue { "Loud" });
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, RemotePatchWithOutOfRangeUpdateIsApplied)
{
    RAIIMockLogger MockLogger { };
    EXPECT_CALL(MockLogger.MockLogCallback, Call).Times(testing::AnyNumber());
    // Only the update is out of range, so only it warns.
    EXPECT_CALL(MockLogger.MockLogCallback,
        Call(csp::common::LogLevel::Warning,
            testing::HasSubstr("Incompatible property in entity 1, component 0 'Audio', property 8 'volume'. Validation Error:")))
        .Times(1);

    std::unique_ptr<OnlineRealtimeEngine> Engine { csp::systems::SystemsManager::Get().MakeOnlineRealtimeEngine() };

    Engine->OnObjectMessage(ToServerParams(
        mcs::ObjectMessage { 1, static_cast<uint64_t>(SpaceEntityType::Object), true, true, 0, { }, MakeAudioComponentWithVolume(0.5f) }));
    Engine->ProcessPendingEntityOperations();

    Engine->OnObjectPatch(ToServerParams(mcs::ObjectPatch { 1, 0, false, false, { }, MakeAudioComponentWithVolume(1.5f) }));
    Engine->ProcessPendingEntityOperations();

    const auto* Audio = static_cast<const AudioSpaceComponent*>(Engine->FindSpaceEntityById(1)->GetComponent(0));
    ASSERT_NE(Audio, nullptr);
    EXPECT_EQ(Audio->GetVolume(), 1.5f);
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, RemotePatchWithUnknownPropertyUpdateIsApplied)
{
    RAIIMockLogger MockLogger { };
    EXPECT_CALL(MockLogger.MockLogCallback, Call).Times(testing::AnyNumber());
    EXPECT_CALL(MockLogger.MockLogCallback,
        Call(csp::common::LogLevel::Verbose,
            testing::HasSubstr("Unknown property in entity 1, component 0 'Audio'. Property 200 is not in the schema.")))
        .Times(1);

    std::unique_ptr<OnlineRealtimeEngine> Engine { csp::systems::SystemsManager::Get().MakeOnlineRealtimeEngine() };

    Engine->OnObjectMessage(ToServerParams(
        mcs::ObjectMessage { 1, static_cast<uint64_t>(SpaceEntityType::Object), true, true, 0, { }, MakeAudioComponentWithVolume(0.5f) }));
    Engine->ProcessPendingEntityOperations();

    // 200 isn't an audio property, as if it was written by a newer client.
    const auto UnknownPropertyUpdate = std::map<uint16_t, mcs::ItemComponentData> {
        { COMPONENT_KEY_COMPONENTTYPE, mcs::ItemComponentData { static_cast<uint64_t>(ComponentType::Audio) } },
        { uint16_t { 200 }, mcs::ItemComponentData { std::string { "FromANewerClient" } } },
    };

    const auto UnknownPropertyComponents = std::map<uint16_t, mcs::ItemComponentData> { { 0, mcs::ItemComponentData { UnknownPropertyUpdate } } };

    Engine->OnObjectPatch(ToServerParams(mcs::ObjectPatch { 1, 0, false, false, { }, UnknownPropertyComponents }));
    Engine->ProcessPendingEntityOperations();

    const auto* Component = Engine->FindSpaceEntityById(1)->GetComponent(0);
    ASSERT_NE(Component, nullptr);
    EXPECT_EQ((*Component->GetProperties())[200u], csp::common::ReplicatedValue { "FromANewerClient" });
}

// A malformed object message is dropped whole, so the entity isn't created, even though its first component is fine.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, RemoteEntityWithMalformedObjectMessageIsNotCreated)
{
    RAIIMockLogger MockLogger { };
    EXPECT_CALL(MockLogger.MockLogCallback, Call).Times(testing::AnyNumber());
    EXPECT_CALL(MockLogger.MockLogCallback,
        Call(csp::common::LogLevel::Error,
            csp::common::String { "Entity 1: Failed to deserialize object message, the source data is malformed. Reason: Trying to deserialize "
                                  "unsupported ItemComponentDataType. The entity has not been created." }))
        .Times(1);

    std::unique_ptr<OnlineRealtimeEngine> Engine { csp::systems::SystemsManager::Get().MakeOnlineRealtimeEngine() };

    MockEntityCreatedCallback EntityCreatedCallback;
    EXPECT_CALL(EntityCreatedCallback, Call).Times(0);
    Engine->SetRemoteEntityCreatedCallback([&EntityCreatedCallback](SpaceEntity* Entity) { EntityCreatedCallback.Call(Entity); });

    const mcs::ObjectMessage Message { 1, static_cast<uint64_t>(SpaceEntityType::Object), true, true, 0, { }, MakeAudioComponentWithVolume(0.5f) };
    Engine->OnObjectMessage(AddUnsupportedComponent(ToServerParams(Message)));
    Engine->ProcessPendingEntityOperations();

    EXPECT_EQ(Engine->FindSpaceEntityById(1), nullptr);
}

// A malformed patch is dropped whole, so none of it is applied, even though its first component update is fine.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, RemotePatchWithMalformedDataIsNotApplied)
{
    RAIIMockLogger MockLogger { };
    EXPECT_CALL(MockLogger.MockLogCallback, Call).Times(testing::AnyNumber());
    EXPECT_CALL(MockLogger.MockLogCallback,
        Call(csp::common::LogLevel::Error,
            csp::common::String { "Entity 1: Failed to deserialize object patch, the source data is malformed. Reason: Trying to deserialize "
                                  "unsupported ItemComponentDataType. Patch has not been applied." }))
        .Times(1);

    std::unique_ptr<OnlineRealtimeEngine> Engine { csp::systems::SystemsManager::Get().MakeOnlineRealtimeEngine() };

    Engine->OnObjectMessage(ToServerParams(
        mcs::ObjectMessage { 1, static_cast<uint64_t>(SpaceEntityType::Object), true, true, 0, { }, MakeAudioComponentWithVolume(0.5f) }));
    Engine->ProcessPendingEntityOperations();

    const mcs::ObjectPatch Patch { 1, 0, false, false, { }, MakeAudioComponentWithVolume(1.0f) };
    Engine->OnObjectPatch(AddUnsupportedComponent(ToServerParams(Patch)));
    Engine->ProcessPendingEntityOperations();

    SpaceEntity* Entity = Engine->FindSpaceEntityById(1);
    ASSERT_NE(Entity, nullptr);
    const auto* Audio = static_cast<const AudioSpaceComponent*>(Entity->GetComponent(0));
    ASSERT_NE(Audio, nullptr);
    EXPECT_EQ(Audio->GetVolume(), 0.5f);
    EXPECT_EQ(Entity->GetComponent(1), nullptr);
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, OwningRealtimeEngineCanBeDestructedAfterSystemsShutdown)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* RealtimeEngine
        = new OnlineRealtimeEngine { *SystemsManager.GetMultiplayerConnection(), *SystemsManager.GetLogSystem(), *SystemsManager.GetEventBus() };
    RealtimeEngine->EnableLeaderElection();

    csp::CSPFoundation::Shutdown();
    delete RealtimeEngine;
}

namespace
{
mcs::ObjectMessage MakePrecacheMessage(uint64_t Id, std::optional<uint64_t> ParentId = std::nullopt, bool IsPersistent = true)
{
    return mcs::ObjectMessage { Id, static_cast<uint64_t>(SpaceEntityType::Object), true, IsPersistent, 1, ParentId, std::nullopt };
}

// Mocks PageObjectsInScope and PageScopedObjects, serving one entry of Pages per call. An empty optional is served as an error.
auto MakePageInvoker(std::vector<std::optional<std::vector<mcs::ObjectMessage>>> Pages, uint64_t TotalCount)
{
    // Shared, as gmock copies the action each time it's performed.
    struct State
    {
        size_t PageIndex = 0;
        uint64_t ExpectedSkip = 0;
    };

    return [Pages, TotalCount, Progress = std::make_shared<State>()](
               const std::string&, const signalr::value& Params, std::function<void(const signalr::value&, std::exception_ptr)> Callback)
    {
        // The parameters are the same, except that PageObjectsInScope takes the scope first.
        const auto& ParamsArray = Params.as_array();
        const bool HasScope = ParamsArray.size() == 5;
        if (HasScope)
        {
            EXPECT_EQ(ParamsArray[0].as_string(), "ScopeId");
        }
        EXPECT_EQ(ParamsArray[HasScope ? 3 : 2].as_uinteger(), Progress->ExpectedSkip);

        signalr::value Response;
        std::exception_ptr Error;
        const auto Page = Pages.at(Progress->PageIndex++);

        if (Page.has_value())
        {
            Progress->ExpectedSkip += Page->size();
            SignalRSerializer Serializer;
            Serializer.WriteValue(*Page);
            Response = std::vector<signalr::value> { Serializer.Get(), signalr::value(TotalCount) };
        }
        else
        {
            Error = std::make_exception_ptr(std::runtime_error { "mock exception" });
        }

        Callback(Response, Error);
        return async::make_task(std::make_tuple(Response, Error));
    };
}
}

// Entities should be gathered from every page, ignoring non-persistent and repeated ones, and have their hierarchy resolved.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, PrecacheFromScopeTest)
{
    std::unique_ptr<OnlineRealtimeEngine> Engine { csp::systems::SystemsManager::Get().MakeOnlineRealtimeEngine() };

    // The child is on an earlier page than its parent.
    EXPECT_CALL(*SignalRMock, Invoke(std::string { "PageObjectsInScope" }, ::testing::_, ::testing::_))
        .Times(2)
        .WillRepeatedly(MakePageInvoker({ { { MakePrecacheMessage(2, 1), MakePrecacheMessage(3, std::nullopt, false) } },
                                            { { MakePrecacheMessage(2, 1), MakePrecacheMessage(1) } } },
            4));

    testing::MockFunction<void(SpaceEntity*)> CreatedCallback;
    EXPECT_CALL(CreatedCallback, Call(::testing::NotNull())).Times(2);
    Engine->SetRemoteEntityCreatedCallback(CreatedCallback.AsStdFunction());

    testing::MockFunction<void(bool)> PrecachedCallback;
    EXPECT_CALL(PrecachedCallback, Call(true)).Times(1);

    EXPECT_FALSE(Engine->IsPrecached());
    Engine->PrecacheFromScope("ScopeId", PrecachedCallback.AsStdFunction());
    EXPECT_TRUE(Engine->IsPrecached());

    EXPECT_EQ(Engine->GetNumEntities(), 2);
    ASSERT_EQ(Engine->GetRootHierarchyEntities()->Size(), 1);

    auto* Parent = Engine->FindSpaceEntityById(1);
    auto* Child = Engine->FindSpaceEntityById(2);
    ASSERT_NE(Parent, nullptr);
    ASSERT_NE(Child, nullptr);
    EXPECT_EQ(Child->GetParentEntity(), Parent);
    EXPECT_EQ(Parent->GetChildEntities()->Size(), 1);
}

// If any page fails, no entities should be created, and the engine should be able to try again.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, PrecacheFromScopeFailureTest)
{
    std::unique_ptr<OnlineRealtimeEngine> Engine { csp::systems::SystemsManager::Get().MakeOnlineRealtimeEngine() };

    EXPECT_CALL(*SignalRMock, Invoke).Times(2).WillRepeatedly(MakePageInvoker({ { { MakePrecacheMessage(1) } }, std::nullopt }, 2));

    testing::MockFunction<void(bool)> FailedCallback;
    EXPECT_CALL(FailedCallback, Call(false)).Times(1);
    Engine->PrecacheFromScope("ScopeId", FailedCallback.AsStdFunction());

    EXPECT_FALSE(Engine->IsPrecached());
    EXPECT_EQ(Engine->GetNumEntities(), 0);

    ::testing::Mock::VerifyAndClearExpectations(SignalRMock);
    EXPECT_CALL(*SignalRMock, Invoke).WillOnce(MakePageInvoker({ { { MakePrecacheMessage(1) } } }, 1));

    testing::MockFunction<void(bool)> SucceededCallback;
    EXPECT_CALL(SucceededCallback, Call(true)).Times(1);
    Engine->PrecacheFromScope("ScopeId", SucceededCallback.AsStdFunction());

    EXPECT_EQ(Engine->GetNumEntities(), 1);
}

// The connection is shared with whichever space we're actually in, so a precached engine mustn't send anything over it.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, PrecachedEngineDoesNotSendTest)
{
    std::unique_ptr<OnlineRealtimeEngine> Engine { csp::systems::SystemsManager::Get().MakeOnlineRealtimeEngine() };

    // Only the precache itself.
    EXPECT_CALL(*SignalRMock, Invoke).Times(1).WillOnce(MakePageInvoker({ { { MakePrecacheMessage(1) } } }, 1));
    Engine->PrecacheFromScope("ScopeId", [](bool Success) { EXPECT_TRUE(Success); });

    auto* Entity = Engine->FindSpaceEntityById(1);
    ASSERT_NE(Entity, nullptr);

    Entity->SetName("NewName");
    Entity->QueueUpdate();
    Engine->TickEntities();

    auto [Created] = AWAIT(Engine.get(), CreateEntity, "Entity", SpaceTransform { }, csp::common::Optional<uint64_t> { });
    EXPECT_EQ(Created, nullptr);

    auto [Destroyed] = AWAIT(Engine.get(), DestroyEntity, Entity);
    EXPECT_FALSE(Destroyed);
    EXPECT_EQ(Engine->GetNumEntities(), 1);

    // Can't be precached twice
    Engine->PrecacheFromScope("ScopeId", [](bool Success) { EXPECT_FALSE(Success); });
}

namespace
{
using MCSComponents = std::map<uint16_t, mcs::ItemComponentData>;

mcs::ObjectMessage MakeMergeMessage(
    uint64_t Id, const std::string& Name, std::optional<uint64_t> ParentId = std::nullopt, MCSComponents Components = { })
{
    Components[static_cast<uint16_t>(SpaceEntityComponentKey::Name)] = mcs::ItemComponentData { Name };
    return mcs::ObjectMessage { Id, static_cast<uint64_t>(SpaceEntityType::Object), true, true, 1, ParentId, Components };
}

mcs::ItemComponentData MakeMergeComponent(ComponentType Type, MCSComponents Properties = { })
{
    Properties[COMPONENT_KEY_COMPONENTTYPE] = mcs::ItemComponentData { static_cast<uint64_t>(Type) };
    return mcs::ItemComponentData { Properties };
}

std::unique_ptr<OnlineRealtimeEngine> MakePrecachedEngine(SignalRConnectionMock& SignalRMock, const std::vector<mcs::ObjectMessage>& Messages)
{
    std::unique_ptr<OnlineRealtimeEngine> Engine { csp::systems::SystemsManager::Get().MakeOnlineRealtimeEngine() };
    EXPECT_CALL(SignalRMock, Invoke(std::string { "PageObjectsInScope" }, ::testing::_, ::testing::_))
        .WillOnce(MakePageInvoker({ Messages }, Messages.size()));
    Engine->PrecacheFromScope("ScopeId", [](bool Success) { EXPECT_TRUE(Success); });
    EXPECT_EQ(Engine->GetNumEntities(), Messages.size());
    return Engine;
}

// Performs the part of EnterSpace that fetches entities. During is called after the request has been made, but before there's a response.
void EnterPrecachedEngine(
    SignalRConnectionMock& SignalRMock, OnlineRealtimeEngine& Engine, const std::vector<std::optional<std::vector<mcs::ObjectMessage>>>& Pages,
    uint64_t TotalCount, uint32_t ExpectedCount, const std::function<void()>& During = []() { })
{
    EXPECT_CALL(SignalRMock, Invoke(std::string { "PageScopedObjects" }, ::testing::_, ::testing::_))
        .Times(static_cast<int>(Pages.size()))
        .WillRepeatedly(
            [During, Invoker = MakePageInvoker(Pages, TotalCount)](
                const std::string& Method, const signalr::value& Params, std::function<void(const signalr::value&, std::exception_ptr)> Callback)
            {
                During();
                return Invoker(Method, Params, Callback);
            });

    testing::MockFunction<void(uint32_t)> FetchedCallback;
    EXPECT_CALL(FetchedCallback, Call(ExpectedCount)).Times(1);
    Engine.SetEntityFetchCompleteCallback(FetchedCallback.AsStdFunction());
    Engine.FetchAllEntitiesAndPopulateBuffers("SpaceId", []() { });

    EXPECT_FALSE(Engine.IsPrecached());
    ::testing::Mock::VerifyAndClearExpectations(&SignalRMock);
}
}

// Entities should be updated in place, with callbacks only for what has changed.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, MergeIntoPrecachedEntitiesTest)
{
    // Must outlive the engine, as destroying it calls the destroy callbacks.
    std::map<uint64_t, SpaceEntity*> Before;
    std::map<uint64_t, int> Updated;
    std::vector<uint64_t> Destroyed;

    auto Engine = MakePrecachedEngine(*SignalRMock,
        { MakeMergeMessage(1, "Unchanged"), MakeMergeMessage(2, "Renamed"), MakeMergeMessage(3, "Moved"), MakeMergeMessage(4, "Gone"),
            MakeMergeMessage(5, "GoneChild", 4), MakeMergeMessage(6, "Orphaned", 4) });

    for (SpaceEntity* Entity : *Engine->GetAllEntities())
    {
        const uint64_t Id = Entity->GetId();
        Before[Id] = Entity;
        Entity->SetUpdateCallback([&Updated, Id](SpaceEntity*, SpaceEntityUpdateFlags Flags, csp::common::Array<ComponentUpdateInfo>&)
            { Updated[Id] |= static_cast<int>(Flags); });
        Entity->SetDestroyCallback([&Destroyed, Id](bool) { Destroyed.push_back(Id); });
    }

    std::vector<uint64_t> Created;
    Engine->SetRemoteEntityCreatedCallback([&Created](SpaceEntity* Entity) { Created.push_back(Entity->GetId()); });

    // Over two pages, with an entity moved underneath a new one. Order differs from the precache.
    EnterPrecachedEngine(*SignalRMock, *Engine,
        { { { MakeMergeMessage(3, "Moved", 7), MakeMergeMessage(6, "Orphaned"), MakeMergeMessage(2, "NewName") } },
            { { MakeMergeMessage(1, "Unchanged"), MakeMergeMessage(7, "New") } } },
        5, 5);

    EXPECT_EQ(Created, std::vector<uint64_t> { 7 });
    EXPECT_EQ(Destroyed, (std::vector<uint64_t> { 5, 4 })); // Children first
    EXPECT_EQ(Updated,
        (std::map<uint64_t, int> { { 2, static_cast<int>(UPDATE_FLAGS_NAME) }, { 3, static_cast<int>(UPDATE_FLAGS_PARENT) },
            { 6, static_cast<int>(UPDATE_FLAGS_PARENT) } }));

    EXPECT_EQ(Engine->GetNumEntities(), 5);
    EXPECT_EQ(Engine->GetNumObjects(), 5);
    for (const uint64_t Id : { 1, 2, 3, 6 })
    {
        EXPECT_EQ(Engine->FindSpaceEntityById(Id), Before[Id]);
    }

    EXPECT_EQ(Engine->FindSpaceEntityById(2)->GetName(), "NewName");
    EXPECT_EQ(Engine->FindSpaceEntityById(3)->GetParentEntity(), Engine->FindSpaceEntityById(7));
    EXPECT_EQ(Engine->FindSpaceEntityById(6)->GetParentEntity(), nullptr);
    EXPECT_EQ(Engine->GetRootHierarchyEntities()->Size(), 4);
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, MergeComponentsIntoPrecachedEntitiesTest)
{
    static constexpr auto VolumeKey = static_cast<uint16_t>(AudioPropertyKeys::Volume);
    const auto Audio = [](float Volume) { return MakeMergeComponent(ComponentType::Audio, { { VolumeKey, mcs::ItemComponentData { Volume } } }); };

    auto Engine = MakePrecachedEngine(*SignalRMock,
        { MakeMergeMessage(1, "Entity", std::nullopt,
            { { 0, Audio(0.1f) }, { 1, Audio(0.2f) }, { 2, Audio(0.3f) }, { 3, MakeMergeComponent(ComponentType::StaticModel) } }) });

    SpaceEntity* Entity = Engine->FindSpaceEntityById(1);
    ComponentBase* Unchanged = Entity->GetComponent(0);
    ComponentBase* Changed = Entity->GetComponent(1);

    std::set<uint16_t> UpdatedIds;
    Entity->SetUpdateCallback(
        [&UpdatedIds](SpaceEntity*, SpaceEntityUpdateFlags, csp::common::Array<ComponentUpdateInfo>& Updates)
        {
            for (const auto& Update : Updates)
            {
                UpdatedIds.insert(Update.ComponentId);
            }
        });

    // 1 is changed, 2 is removed, 3 is replaced by a different type, and 4 is new.
    EnterPrecachedEngine(*SignalRMock, *Engine,
        { { { MakeMergeMessage(1, "Entity", std::nullopt, { { 0, Audio(0.1f) }, { 1, Audio(0.5f) }, { 3, Audio(0.6f) }, { 4, Audio(0.7f) } }) } } },
        1, 1);

    EXPECT_EQ(UpdatedIds, (std::set<uint16_t> { 1, 2, 3, 4 }));
    EXPECT_EQ(Entity->GetComponents()->Size(), 4);
    EXPECT_EQ(Entity->GetComponent(0), Unchanged);
    EXPECT_EQ(Entity->GetComponent(1), Changed);
    EXPECT_FALSE(Entity->GetComponents()->HasKey(2));

    const std::map<uint16_t, float> ExpectedVolumes { { 0, 0.1f }, { 1, 0.5f }, { 3, 0.6f }, { 4, 0.7f } };
    for (const auto& [Id, Volume] : ExpectedVolumes)
    {
        ASSERT_TRUE(Entity->GetComponents()->HasKey(Id));
        ASSERT_EQ(Entity->GetComponent(Id)->GetComponentType(), ComponentType::Audio);
        EXPECT_EQ(static_cast<AudioSpaceComponent*>(Entity->GetComponent(Id))->GetVolume(), Volume);
    }
}

// A script should run once on entry, with its latest source, whether or not it has changed since the precache.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, MergeScriptsIntoPrecachedEntitiesTest)
{
    // Sets the position to the number of times that the script has run, and which version of it did.
    const auto Script = [](const std::string& Version)
    {
        const std::string Source = "globalThis.runs = (globalThis.runs || 0) + 1; ThisEntity.position = [globalThis.runs, " + Version + ", 0];";
        return MakeMergeComponent(
            ComponentType::ScriptData, { { static_cast<uint16_t>(ScriptComponentPropertyKeys::ScriptSource), mcs::ItemComponentData { Source } } });
    };

    auto Engine = MakePrecachedEngine(*SignalRMock,
        { MakeMergeMessage(1, "E", std::nullopt, { { 0, Script("1") } }), MakeMergeMessage(2, "E", std::nullopt, { { 0, Script("1") } }),
            MakeMergeMessage(3, "E") });

    EnterPrecachedEngine(*SignalRMock, *Engine,
        { { { MakeMergeMessage(1, "E", std::nullopt, { { 0, Script("1") } }), MakeMergeMessage(2, "E", std::nullopt, { { 0, Script("2") } }),
            MakeMergeMessage(3, "E", std::nullopt, { { 0, Script("3") } }) } } },
        3, 3);

    // Changes made by a script are pending until they've been sent.
    const auto GetPendingPosition = [&Engine](uint64_t Id)
    {
        const auto Properties = Engine->FindSpaceEntityById(Id)->GetStatePatcher()->GetDirtyProperties();
        const auto It = Properties.find(SpaceEntityComponentKey::Position);
        return It != Properties.end() ? It->second.GetVector3() : csp::common::Vector3 { };
    };

    EXPECT_EQ(GetPendingPosition(1), csp::common::Vector3(1.0f, 1.0f, 0.0f));
    EXPECT_EQ(GetPendingPosition(2), csp::common::Vector3(1.0f, 2.0f, 0.0f));
    EXPECT_EQ(GetPendingPosition(3), csp::common::Vector3(1.0f, 3.0f, 0.0f));
}

// Other clients can create, modify, and delete entities whilst we're fetching.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, MergeWithLiveChangesTest)
{
    const std::vector<mcs::ObjectMessage> Precached { MakeMergeMessage(1, "Modified"), MakeMergeMessage(2, "Deleted") };
    auto Engine = MakePrecachedEngine(*SignalRMock, Precached);

    std::vector<uint64_t> Created;
    Engine->SetRemoteEntityCreatedCallback([&Created](SpaceEntity* Entity) { Created.push_back(Entity->GetId()); });

    const auto ToServerParams = [](const auto& Message)
    {
        SignalRSerializer Serializer;
        Serializer.WriteValue(Message);
        return signalr::value(std::vector<signalr::value> { Serializer.Get() });
    };

    const auto During = [&]()
    {
        const MCSComponents NewName { { static_cast<uint16_t>(SpaceEntityComponentKey::Name), mcs::ItemComponentData { std::string { "Live" } } } };
        Engine->OnObjectPatch(ToServerParams(mcs::ObjectPatch { 1, 1, false, false, std::nullopt, NewName }));
        Engine->OnObjectPatch(ToServerParams(mcs::ObjectPatch { 2, 1, true, false, std::nullopt, { } }));
        Engine->OnObjectMessage(ToServerParams(MakeMergeMessage(3, "FetchedToo")));
        Engine->OnObjectMessage(ToServerParams(MakeMergeMessage(4, "NotFetched")));
    };

    // The response is from before the modification and deletion.
    EnterPrecachedEngine(*SignalRMock, *Engine, { { { Precached[0], Precached[1], MakeMergeMessage(3, "FetchedToo") } } }, 3, 3, During);

    EXPECT_EQ(Created, (std::vector<uint64_t> { 3, 4 }));
    EXPECT_EQ(Engine->GetNumEntities(), 3);
    EXPECT_EQ(Engine->FindSpaceEntityById(1)->GetName(), "Live");
    EXPECT_EQ(Engine->FindSpaceEntityById(2), nullptr);
    EXPECT_NE(Engine->FindSpaceEntityById(3), nullptr);
    EXPECT_NE(Engine->FindSpaceEntityById(4), nullptr);
}

// If we can't fetch everything, we shouldn't mistake what's missing for having been removed.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, MergeFailureTest)
{
    auto Engine = MakePrecachedEngine(*SignalRMock, { MakeMergeMessage(1, "Entity"), MakeMergeMessage(2, "Entity") });
    EnterPrecachedEngine(*SignalRMock, *Engine, { { { MakeMergeMessage(1, "NewName") } }, std::nullopt }, 2, 0);

    EXPECT_EQ(Engine->GetNumEntities(), 2);
    EXPECT_EQ(Engine->FindSpaceEntityById(1)->GetName(), "Entity");
}

// Leaving and re-entering shouldn't be noticed by entities that haven't changed, including those with properties the server has never been told
// about.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, ReturnToPrecachedTest)
{
    const auto MakeTransient = [](uint64_t Id, uint64_t OwnerId)
    { return mcs::ObjectMessage { Id, static_cast<uint64_t>(SpaceEntityType::Avatar), true, false, OwnerId, std::nullopt, std::nullopt }; };

    // Only has a type, so all of its other properties are defaults. The last isn't a type that we know.
    const MCSComponents Components { { 0, MakeMergeComponent(ComponentType::Audio) }, { 1, MakeMergeComponent(static_cast<ComponentType>(60000)) },
        { static_cast<uint16_t>(SpaceEntityComponentKey::Position), mcs::ItemComponentData { std::vector<float> { 1.0f, 2.0f, 3.0f } } },
        { static_cast<uint16_t>(SpaceEntityComponentKey::LockType), mcs::ItemComponentData { static_cast<uint64_t>(0) } } };
    const std::vector<mcs::ObjectMessage> Objects { MakeMergeMessage(1, "Parent", std::nullopt, Components), MakeMergeMessage(2, "Child", 1),
        MakeMergeMessage(3, "Renamed") };

    // Must outlive the engine, as destroying it calls the destroy callbacks.
    std::vector<uint64_t> Updated;
    std::vector<uint64_t> Destroyed;

    auto Engine = MakePrecachedEngine(*SignalRMock, Objects);
    EXPECT_FALSE(Engine->HasFetchedEntities());

    Engine->SetRemoteEntityCreatedCallback([](SpaceEntity*) { });
    const uint64_t ClientId = csp::systems::SystemsManager::Get().GetMultiplayerConnection()->GetClientId();
    EnterPrecachedEngine(
        *SignalRMock, *Engine, { { { Objects[0], Objects[1], Objects[2], MakeTransient(4, ClientId), MakeTransient(5, ClientId + 1) } } }, 5, 5);
    EXPECT_TRUE(Engine->HasFetchedEntities());
    EXPECT_EQ(Engine->GetNumAvatars(), 2);

    for (SpaceEntity* Entity : *Engine->GetAllEntities())
    {
        const uint64_t Id = Entity->GetId();
        Entity->SetUpdateCallback(
            [&Updated, Id](SpaceEntity*, SpaceEntityUpdateFlags, csp::common::Array<ComponentUpdateInfo>&) { Updated.push_back(Id); });
        Entity->SetDestroyCallback([&Destroyed, Id](bool) { Destroyed.push_back(Id); });
    }

    // Our avatar has to be removed from the server. Hold the response, to check that it's waited for.
    std::function<void(const signalr::value&, std::exception_ptr)> Respond;
    EXPECT_CALL(*SignalRMock, Invoke(std::string { "SendObjectPatches" }, ::testing::_, ::testing::_))
        .WillOnce(
            [&Respond](const std::string&, const signalr::value&, std::function<void(const signalr::value&, std::exception_ptr)> Callback)
            {
                Respond = Callback;
                return async::make_task(std::make_tuple(signalr::value { }, std::exception_ptr { }));
            });

    int NumResponses = 0;
    Engine->ReturnToPrecached(
        [&NumResponses](bool Success)
        {
            EXPECT_TRUE(Success);
            ++NumResponses;
        });
    EXPECT_EQ(NumResponses, 0);
    ASSERT_TRUE(Respond);
    Respond(signalr::value { }, nullptr);
    EXPECT_EQ(NumResponses, 1);

    EXPECT_TRUE(Engine->IsPrecached());
    EXPECT_FALSE(Engine->IsLeaderElectionEnabled());
    EXPECT_EQ(std::set<uint64_t>(Destroyed.begin(), Destroyed.end()), (std::set<uint64_t> { 4, 5 }));
    EXPECT_EQ(Destroyed.size(), 2);
    EXPECT_EQ(Engine->GetNumEntities(), 3);
    EXPECT_EQ(Engine->GetNumAvatars(), 0);

    // Mustn't send anything whilst we're elsewhere.
    ::testing::Mock::VerifyAndClearExpectations(SignalRMock);
    EXPECT_CALL(*SignalRMock, Invoke).Times(0);
    Engine->TickEntities();
    ::testing::Mock::VerifyAndClearExpectations(SignalRMock);

    EnterPrecachedEngine(*SignalRMock, *Engine, { { { Objects[0], Objects[1], MakeMergeMessage(3, "NewName") } } }, 3, 3);
    EXPECT_EQ(Updated, std::vector<uint64_t> { 3 });
    EXPECT_EQ(Engine->FindSpaceEntityById(3)->GetName(), "NewName");
    EXPECT_EQ(Engine->FindSpaceEntityById(2)->GetParentEntity(), Engine->FindSpaceEntityById(1));
    EXPECT_EQ(Destroyed.size(), 2);
}

// Scripts should stop when we leave, and start from scratch when we return.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, ReturnToPrecachedScriptTest)
{
    const mcs::ItemComponentData Source { std::string {
        "globalThis.runs = (globalThis.runs || 0) + 1; ThisEntity.position = [globalThis.runs, 0, 0];" } };
    const std::vector<mcs::ObjectMessage> Messages { MakeMergeMessage(1, "Entity", std::nullopt,
        { { 0, MakeMergeComponent(ComponentType::ScriptData, { { static_cast<uint16_t>(ScriptComponentPropertyKeys::ScriptSource), Source } }) } }) };

    auto Engine = MakePrecachedEngine(*SignalRMock, Messages);
    SpaceEntity* Entity = Engine->FindSpaceEntityById(1);
    const auto GetPendingRuns = [Entity]()
    {
        const auto Properties = Entity->GetStatePatcher()->GetDirtyProperties();
        const auto It = Properties.find(SpaceEntityComponentKey::Position);
        return It != Properties.end() ? It->second.GetVector3().X : 0.0f;
    };

    EnterPrecachedEngine(*SignalRMock, *Engine, { Messages }, 1, 1);
    EXPECT_EQ(GetPendingRuns(), 1.0f);

    // Leave without sending the script's change, so that the server doesn't need to be mocked.
    Entity->SetPosition(Entity->GetPosition());
    EXPECT_EQ(GetPendingRuns(), 0.0f);
    bool Returned = false;
    Engine->ReturnToPrecached([&Returned](bool Success) { Returned = Success; });
    EXPECT_TRUE(Returned);
    EXPECT_EQ(GetPendingRuns(), 0.0f);

    EnterPrecachedEngine(*SignalRMock, *Engine, { Messages }, 1, 1);
    EXPECT_EQ(GetPendingRuns(), 1.0f);
}
