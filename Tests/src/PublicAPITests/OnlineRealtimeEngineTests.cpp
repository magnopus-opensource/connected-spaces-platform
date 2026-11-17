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
#include "CSP/Multiplayer/ContinuationUtils.h"
#include "CSP/Multiplayer/MultiPlayerConnection.h"
#include "CSP/Multiplayer/SpaceEntity.h"
#include "CSP/Systems/Script/ScriptSystem.h"
#include "CSP/Systems/SystemsManager.h"
#include "CSP/Systems/Users/UserSystem.h"
#include "Debug/Logging.h"
#include "Mocks/SignalRConnectionMock.h"
#include "Multiplayer/ComponentSchema.h"
#include "Multiplayer/MCS/MCSTypes.h"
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

class MockScriptRunner : public csp::common::IJSScriptRunner
{
    bool RunScript(int64_t, const csp::common::String&) override { return false; }
    void RegisterScriptBinding(csp::common::IScriptBinding*) override { }
    void UnregisterScriptBinding(csp::common::IScriptBinding*) override { }
    bool BindContext(int64_t) override { return false; }
    bool ResetContext(int64_t) override { return false; }
    void* GetContext(int64_t) override { return nullptr; }
    void* GetModule(int64_t, const csp::common::String&) override { return nullptr; }
    bool CreateContext(int64_t) override { return false; }
    bool DestroyContext(int64_t) override { return false; }
    void SetModuleSource(csp::common::String, csp::common::String) override { }
    void ClearModuleSource(csp::common::String) override { }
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
        .then(async::inline_scheduler(),
            [](async::task<void> CheckForErrorsTask)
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
            [](const std::string& /**/, const signalr::value& /**/, std::function<void(const signalr::value&, std::exception_ptr)> /**/) {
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
        .then(async::inline_scheduler(),
            [](async::task<void> CheckForErrorsTask)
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
        .then(async::inline_scheduler(),
            [](async::task<void> CheckForErrorsTask)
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
                std::function<void(const signalr::value&, std::exception_ptr)> /**/) -> async::task<std::tuple<signalr::value, std::exception_ptr>> {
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
        .then(async::inline_scheduler(),
            [](async::task<void> CheckForErrorsTask)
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

    async::spawn(async::inline_scheduler(),
        []()
        { return async::make_task(uint64_t { 55 }); }) // This continuation takes the ID (and another void return from a when_all branch) as its input
        .then(async::inline_scheduler(),
            RealtimeEngine->CreateNewLocalAvatar(Username, LoginState.GetUserId(), UserTransform, IsVisible, AvatarId, AvatarState, AvatarPlayMode,
                LocomotionModel, MockCallback.AsStdFunction()));
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, TestErrorLoggedFromWholeCreateAvatarChain)
{
    RAIIMockLogger MockLogger {};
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
    RAIIMockLogger MockLogger {};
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
                    signalr::value Value {};
                    const auto ExceptionPtr = std::make_exception_ptr(std::runtime_error{ "fail" });

                    Callback(signalr::value {}, ExceptionPtr);

                    return async::make_task(std::make_tuple(Value, ExceptionPtr));
                }
                else
                {
                    signalr::value Value {};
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
    RAIIMockLogger MockLogger {};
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
                    signalr::value Value {};
                    const auto ExceptionPtr = std::make_exception_ptr(std::runtime_error { "fail" });

                    Callback(signalr::value {}, ExceptionPtr);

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
    RAIIMockLogger MockLogger {};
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
                    MockScriptRunner Runner;
                    SpaceEntity Entity { RealtimeEngine.get(), Runner, csp::systems::SystemsManager::Get().GetLogSystem() };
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
                    signalr::value Value {};
                    const auto ExceptionPtr = std::make_exception_ptr(std::runtime_error { "fail" });

                    Callback(signalr::value {}, ExceptionPtr);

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
    RAIIMockLogger MockLogger {};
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
                    signalr::value Value {};
                    const auto ExceptionPtr
                        = std::make_exception_ptr(csp::common::continuations::ErrorCodeException { csp::multiplayer::ErrorCode::Unknown, "fail" });

                    Callback(Value, ExceptionPtr);
                    return async::make_task(std::make_tuple(Value, ExceptionPtr));
                }
                else
                {
                    signalr::value Value {};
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
    RAIIMockLogger MockLogger {};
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
                    signalr::value Value {};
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

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, CreateLocalEntityDoesNotCallRemoteCreate)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* Connection = SystemsManager.GetMultiplayerConnection();

    std::unique_ptr<csp::multiplayer::OnlineRealtimeEngine> RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };

    EXPECT_CALL(
        *SignalRMock, Invoke(Connection->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::GENERATE_OBJECT_IDS), ::testing::_, ::testing::_))
        .Times(0);
    EXPECT_CALL(
        *SignalRMock, Invoke(Connection->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::SEND_OBJECT_MESSAGE), ::testing::_, ::testing::_))
        .Times(0);

    const SpaceTransform Transform = { csp::common::Vector3::Zero(), csp::common::Vector4::Identity(), csp::common::Vector3::One() };
    SpaceEntity* CreatedEntity = nullptr;
    RealtimeEngine->CreateLocalEntity("Local Entity", Transform, csp::common::Optional<uint64_t> {},
        [&CreatedEntity](SpaceEntity* Entity) { CreatedEntity = Entity; });

    ASSERT_NE(CreatedEntity, nullptr);
    EXPECT_TRUE(CreatedEntity->IsLocal());
    EXPECT_EQ(RealtimeEngine->GetNumObjects(), size_t(1));
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, DestroyLocalEntityDoesNotSendRemoteDeletePatch)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* Connection = SystemsManager.GetMultiplayerConnection();

    std::unique_ptr<csp::multiplayer::OnlineRealtimeEngine> RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };

    const SpaceTransform Transform = { csp::common::Vector3::Zero(), csp::common::Vector4::Identity(), csp::common::Vector3::One() };
    SpaceEntity* CreatedEntity = nullptr;
    RealtimeEngine->CreateLocalEntity("Local Entity", Transform, csp::common::Optional<uint64_t> {},
        [&CreatedEntity](SpaceEntity* Entity) { CreatedEntity = Entity; });

    ASSERT_NE(CreatedEntity, nullptr);
    ASSERT_TRUE(CreatedEntity->IsLocal());

    EXPECT_CALL(
        *SignalRMock, Invoke(Connection->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::SEND_OBJECT_PATCHES), ::testing::_, ::testing::_))
        .Times(0);

    bool DestroyResult = false;
    CreatedEntity->Destroy([&DestroyResult](bool Ok) { DestroyResult = Ok; });

    EXPECT_TRUE(DestroyResult);
    EXPECT_EQ(RealtimeEngine->GetNumObjects(), size_t(0));
}

CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, OnlineRealtimeEngineTests, LocalEntityBypassesPatchRateLimiterAndStillUpdatesLocally)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* Connection = SystemsManager.GetMultiplayerConnection();

    std::unique_ptr<csp::multiplayer::OnlineRealtimeEngine> RealtimeEngine { SystemsManager.MakeOnlineRealtimeEngine() };

    const SpaceTransform Transform = { csp::common::Vector3::Zero(), csp::common::Vector4::Identity(), csp::common::Vector3::One() };
    SpaceEntity* CreatedEntity = nullptr;
    RealtimeEngine->CreateLocalEntity("Local Entity", Transform, csp::common::Optional<uint64_t> {},
        [&CreatedEntity](SpaceEntity* Entity) { CreatedEntity = Entity; });

    ASSERT_NE(CreatedEntity, nullptr);
    ASSERT_TRUE(CreatedEntity->IsLocal());

    EXPECT_CALL(
        *SignalRMock, Invoke(Connection->GetMultiplayerHubMethods().Get(MultiplayerHubMethod::SEND_OBJECT_PATCHES), ::testing::_, ::testing::_))
        .Times(0);

    int UpdateCount = 0;
    CreatedEntity->SetUpdateCallback([&UpdateCount](SpaceEntity*, SpaceEntityUpdateFlags Flags, csp::common::Array<ComponentUpdateInfo>&)
        {
            if (Flags & SpaceEntityUpdateFlags::UPDATE_FLAGS_POSITION)
            {
                ++UpdateCount;
            }
        });

    EXPECT_TRUE(CreatedEntity->SetPosition(csp::common::Vector3(1.0f, 0.0f, 0.0f)));
    CreatedEntity->QueueUpdate();
    RealtimeEngine->ProcessPendingEntityOperations();

    EXPECT_TRUE(CreatedEntity->SetPosition(csp::common::Vector3(2.0f, 0.0f, 0.0f)));
    CreatedEntity->QueueUpdate();
    RealtimeEngine->ProcessPendingEntityOperations();

    EXPECT_EQ(CreatedEntity->GetPosition(), csp::common::Vector3(2.0f, 0.0f, 0.0f));
    EXPECT_EQ(UpdateCount, 2);
}

// This creates a function that can be used to mock `SignalRMock::Invoke`, specifically for tests that
// deal with entity creation (which is all it knows how to deal with, it'll explicitly fail in other
// scenarios).
static auto MakeSingleEntityCreationInvoker(uint64_t ObjectId = 42)
{
    return [ObjectId](const std::string& Method, const signalr::value& RequestParams,
               std::function<void(const signalr::value&, std::exception_ptr)> Callback)
    {
        const auto Respond = [&Callback](signalr::value Response, std::exception_ptr Error = {})
        {
            Callback(Response, Error);
            return async::make_task(std::make_tuple(std::move(Response), std::move(Error)));
        };

        const auto HubMethods = csp::multiplayer::MultiplayerHubMethodMap {};

        if (Method == HubMethods.Get(csp::multiplayer::MultiplayerHubMethod::GENERATE_OBJECT_IDS))
        {
            return Respond(std::vector<signalr::value> { { ObjectId } });
        }

        if (Method == HubMethods.Get(csp::multiplayer::MultiplayerHubMethod::SEND_OBJECT_MESSAGE))
        {
            const auto Messages = [&RequestParams]
            {
                auto Deserializer = csp::multiplayer::SignalRDeserializer { RequestParams };
                auto Messages = std::vector<mcs::ObjectMessage> {};
                Deserializer.ReadValue(Messages);
                return Messages;
            }();

            if (Messages.empty() || Messages.front().GetId() != ObjectId)
            {
                return Respond({}, std::make_exception_ptr(std::runtime_error { "Mock called with unexpected params." }));
            }

            return Respond({});
        }

        return Respond({}, std::make_exception_ptr(std::runtime_error { "Message type unhandled by mock." }));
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
        *SystemsManager.GetScriptSystem(),
        Components,
    };

    EXPECT_CALL(*SignalRMock, Invoke).WillRepeatedly(MakeSingleEntityCreationInvoker());

    auto [Entity] = AWAIT(&Engine, CreateEntity, "SchemaEntity", csp::multiplayer::SpaceTransform {}, csp::common::Optional<uint64_t> {});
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
        *SystemsManager.GetScriptSystem(),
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
