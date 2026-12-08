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

#include "Awaitable.h"
#include "CSP/Common/ReplicatedValue.h"
#include "CSP/Multiplayer/NetworkEventBus.h"
#include "CSP/Systems/Spaces/Space.h"
#include "CSP/Systems/SystemsManager.h"
#include "CSP/Systems/Users/UserSystem.h"
#include "Multiplayer/MCS/MCSTypes.h"
#include "MultiplayerTestRunnerProcess.h"
#include "RAIIMockLogger.h"
#include "SpaceSystemTestHelpers.h"
#include "TestHelpers.h"
#include "UserSystemTestHelpers.h"

#include "gtest/gtest.h"
#include <chrono>
#include <fmt/format.h>
#include <future>
#include <limits>

using namespace csp::multiplayer;
using namespace std::chrono_literals;

namespace
{

// Extracted because it's a lot of fluff that isn't the point of the test.
// You don't actually need to properly enter a space to use the event bus, just entering the scope of a space.
// If a space doesn't already exist entering the scope is rejected, I wonder if this is how we want this to work, is there
// no concept of sending an event to clients outside of a space? We already initialize the connection outside of the space
// for a similar reason. Perhaps there should be a "Not in space" scope, sort of like how everyone joins the chat lobby
// when you open the server browser in multiplayer games, (i'm thinking Starcraft II, but the concept is in a lot of places).
csp::systems::Space CreateTestSpaceAndEnterScope(csp::systems::SpaceSystem* SpaceSystem, csp::multiplayer::MultiplayerConnection* Connection)
{
    // Create space
    const char* TestSpaceName = "CSP_UNITTEST-SPACE-MAG";
    const char* TestSpaceDescription = "CSP_UNITTEST-SPACEDESC-MAG";

    const auto UniqueSpaceName = MakeUniqueName(TestSpaceName);

    csp::systems::Space Space;
    CreateSpace(SpaceSystem, UniqueSpaceName, TestSpaceDescription, csp::systems::SpaceAttributes::Public, nullptr, nullptr, nullptr, nullptr, Space);

    bool CallbackCalled = false;
    Connection->SetScopes(Space.Id).then(async::inline_scheduler(),
        [&CallbackCalled](std::tuple<signalr::value, std::exception_ptr> ResultPair)
        {
            EXPECT_TRUE(std::get<1>(ResultPair) == nullptr);
            CallbackCalled = true;
        });
    WaitForCallback(CallbackCalled);

    return Space;
}

mcs::EventMessage CreateAsyncCallCompleteEventMessage(const std::string& EventName, uint32_t SenderClientId,
    std::optional<uint32_t> RecipientClientId, const std::string& OperationName, std::map<std::string, mcs::ItemComponentData> References,
    std::optional<bool> Success, const std::string& StatusReason)
{
    std::map<uint16_t, mcs::ItemComponentData> Components;
    Components[1] = mcs::ItemComponentData { OperationName };
    Components[2] = mcs::ItemComponentData { References };
    Components[3] = mcs::ItemComponentData { Success };
    Components[4] = mcs::ItemComponentData { StatusReason };

    return mcs::EventMessage { EventName, SenderClientId, RecipientClientId, Components };
}

} // namespace

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, RegisterDeregister)
{
    using namespace csp::multiplayer;
    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const char* ReceiverId = "TestReceiverId";
    const char* EventName = "TestEventName";

    const csp::common::Array<NetworkEventRegistration> InitialRegisteredEvents = SystemsManager.GetEventBus()->AllRegistrations();
    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId, EventName, [](const csp::common::NetworkEventData& /*NetworkEventData*/) { });
    const csp::common::Array<NetworkEventRegistration> AddedRegistration = SystemsManager.GetEventBus()->AllRegistrations();

    EXPECT_TRUE(AddedRegistration.Size() == InitialRegisteredEvents.Size() + 1);
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, EventName }));

    SystemsManager.GetEventBus()->StopListenCustomNetworkEvent(ReceiverId, EventName);

    const csp::common::Array<NetworkEventRegistration> RemovedRegistration = SystemsManager.GetEventBus()->AllRegistrations();
    EXPECT_TRUE(RemovedRegistration.Size() == InitialRegisteredEvents.Size());
    EXPECT_FALSE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, EventName }));
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, RegisterDeregisterAsyncCallCompleted)
{
    using namespace csp::multiplayer;
    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const char* ReceiverId = "TestReceiverId";
    const char* OperationName = "DuplicateSpaceAsync";

    const csp::common::Array<NetworkEventRegistration> InitialRegisteredEvents = SystemsManager.GetEventBus()->AllRegistrations();

    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(
        ReceiverId, OperationName, [](const csp::common::AsyncCallCompletedEventData& /*NetworkEventData*/) { });
    const csp::common::Array<NetworkEventRegistration> AddedRegistration = SystemsManager.GetEventBus()->AllRegistrations();

    EXPECT_TRUE(AddedRegistration.Size() == InitialRegisteredEvents.Size() + 1);
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, OperationName }));

    SystemsManager.GetEventBus()->StopListenAsyncCallCompletedEvent(ReceiverId, OperationName);

    const csp::common::Array<NetworkEventRegistration> RemovedRegistration = SystemsManager.GetEventBus()->AllRegistrations();
    EXPECT_TRUE(RemovedRegistration.Size() == InitialRegisteredEvents.Size());
    EXPECT_FALSE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, OperationName }));
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, RegisterDeregisterMulti)
{
    using namespace csp::multiplayer;
    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const char* ReceiverId = "TestReceiverId";
    const char* EventName = "TestEventName";

    const char* ReceiverId2 = "TestReceiverId2";
    const char* EventName2 = "TestEventName2";

    const char* EventName3 = "TestEventName3";

    const csp::common::Array<NetworkEventRegistration> InitialRegisteredEvents = SystemsManager.GetEventBus()->AllRegistrations();
    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId, EventName, [](const csp::common::NetworkEventData& /*NetworkEventData*/) { });
    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId, EventName2, [](const csp::common::NetworkEventData& /*NetworkEventData*/) { });
    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId, EventName3, [](const csp::common::NetworkEventData& /*NetworkEventData*/) { });
    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId2, EventName, [](const csp::common::NetworkEventData& /*NetworkEventData*/) { });
    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(
        ReceiverId2, EventName2, [](const csp::common::NetworkEventData& /*NetworkEventData*/) { });
    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(
        ReceiverId2, EventName3, [](const csp::common::NetworkEventData& /*NetworkEventData*/) { });
    const csp::common::Array<NetworkEventRegistration> AddedRegistration = SystemsManager.GetEventBus()->AllRegistrations();

    EXPECT_TRUE(AddedRegistration.Size() == InitialRegisteredEvents.Size() + 6);
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, EventName }));
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, EventName2 }));
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, EventName3 }));
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId2, EventName }));
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId2, EventName2 }));
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId2, EventName3 }));

    SystemsManager.GetEventBus()->StopListenCustomNetworkEvent(ReceiverId, EventName);

    const csp::common::Array<NetworkEventRegistration> RemovedRegistration = SystemsManager.GetEventBus()->AllRegistrations();
    EXPECT_TRUE(RemovedRegistration.Size() == InitialRegisteredEvents.Size() + 5);
    EXPECT_FALSE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, EventName }));
    EXPECT_TRUE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, EventName2 }));
    EXPECT_TRUE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, EventName3 }));
    EXPECT_TRUE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId2, EventName }));
    EXPECT_TRUE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId2, EventName2 }));
    EXPECT_TRUE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId2, EventName3 }));

    SystemsManager.GetEventBus()->StopListenAllNetworkEvents(ReceiverId2);

    const csp::common::Array<NetworkEventRegistration> RemovedAllTestReceivedOneRegistrations = SystemsManager.GetEventBus()->AllRegistrations();
    EXPECT_TRUE(RemovedAllTestReceivedOneRegistrations.Size() == InitialRegisteredEvents.Size() + 2);
    EXPECT_FALSE(RemovedAllTestReceivedOneRegistrations.ToList().Contains(NetworkEventRegistration { ReceiverId, EventName }));
    EXPECT_TRUE(RemovedAllTestReceivedOneRegistrations.ToList().Contains(NetworkEventRegistration { ReceiverId, EventName2 }));
    EXPECT_TRUE(RemovedAllTestReceivedOneRegistrations.ToList().Contains(NetworkEventRegistration { ReceiverId, EventName3 }));
    EXPECT_FALSE(RemovedAllTestReceivedOneRegistrations.ToList().Contains(NetworkEventRegistration { ReceiverId2, EventName }));
    EXPECT_FALSE(RemovedAllTestReceivedOneRegistrations.ToList().Contains(NetworkEventRegistration { ReceiverId2, EventName2 }));
    EXPECT_FALSE(RemovedAllTestReceivedOneRegistrations.ToList().Contains(NetworkEventRegistration { ReceiverId2, EventName3 }));
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, RegisterDeregisterMultiAsyncCallCompleted)
{
    using namespace csp::multiplayer;
    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const char* ReceiverId = "TestReceiverId";
    const char* OperationName1 = "DuplicateSpaceAsync";

    const char* ReceiverId2 = "TestReceiverId2";
    const char* OperationName2 = "CreateSnapshotAsync";

    const char* OperationName3 = "OtherAsyncOperation";

    const csp::common::Array<NetworkEventRegistration> InitialRegisteredEvents = SystemsManager.GetEventBus()->AllRegistrations();

    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(
        ReceiverId, OperationName1, [](const csp::common::AsyncCallCompletedEventData& /*NetworkEventData*/) { });
    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(
        ReceiverId, OperationName2, [](const csp::common::AsyncCallCompletedEventData& /*NetworkEventData*/) { });
    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(
        ReceiverId, OperationName3, [](const csp::common::AsyncCallCompletedEventData& /*NetworkEventData*/) { });
    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(
        ReceiverId2, OperationName1, [](const csp::common::AsyncCallCompletedEventData& /*NetworkEventData*/) { });
    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(
        ReceiverId2, OperationName2, [](const csp::common::AsyncCallCompletedEventData& /*NetworkEventData*/) { });
    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(
        ReceiverId2, OperationName3, [](const csp::common::AsyncCallCompletedEventData& /*NetworkEventData*/) { });

    const csp::common::Array<NetworkEventRegistration> AddedRegistration = SystemsManager.GetEventBus()->AllRegistrations();

    EXPECT_TRUE(AddedRegistration.Size() == InitialRegisteredEvents.Size() + 6);
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, OperationName1 }));
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, OperationName2 }));
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, OperationName3 }));
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId2, OperationName1 }));
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId2, OperationName2 }));
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId2, OperationName3 }));

    SystemsManager.GetEventBus()->StopListenAsyncCallCompletedEvent(ReceiverId, OperationName1);

    const csp::common::Array<NetworkEventRegistration> RemovedRegistration = SystemsManager.GetEventBus()->AllRegistrations();

    EXPECT_TRUE(RemovedRegistration.Size() == InitialRegisteredEvents.Size() + 5);
    EXPECT_FALSE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, OperationName1 }));
    EXPECT_TRUE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, OperationName2 }));
    EXPECT_TRUE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, OperationName3 }));
    EXPECT_TRUE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId2, OperationName1 }));
    EXPECT_TRUE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId2, OperationName2 }));
    EXPECT_TRUE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId2, OperationName3 }));

    SystemsManager.GetEventBus()->StopListenAsyncCallCompletedEvent(ReceiverId2, OperationName1);

    const csp::common::Array<NetworkEventRegistration> RemovedAllTestReceivedOneRegistrations = SystemsManager.GetEventBus()->AllRegistrations();

    EXPECT_TRUE(RemovedAllTestReceivedOneRegistrations.Size() == InitialRegisteredEvents.Size() + 4);
    EXPECT_FALSE(RemovedAllTestReceivedOneRegistrations.ToList().Contains(NetworkEventRegistration { ReceiverId, OperationName1 }));
    EXPECT_TRUE(RemovedAllTestReceivedOneRegistrations.ToList().Contains(NetworkEventRegistration { ReceiverId, OperationName2 }));
    EXPECT_TRUE(RemovedAllTestReceivedOneRegistrations.ToList().Contains(NetworkEventRegistration { ReceiverId, OperationName3 }));
    EXPECT_FALSE(RemovedAllTestReceivedOneRegistrations.ToList().Contains(NetworkEventRegistration { ReceiverId2, OperationName1 }));
    EXPECT_TRUE(RemovedAllTestReceivedOneRegistrations.ToList().Contains(NetworkEventRegistration { ReceiverId2, OperationName2 }));
    EXPECT_TRUE(RemovedAllTestReceivedOneRegistrations.ToList().Contains(NetworkEventRegistration { ReceiverId2, OperationName3 }));
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, RegisterStopAll)
{
    using namespace csp::multiplayer;

    RAIIMockLogger MockLogger { };

    const char* ReceiverId = "TestReceiverId";
    const char* EventName = "TestEventName";

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const csp::common::String SuccessLog = fmt::format("Registering {} network event. EventReceiverId: {}.", EventName, ReceiverId).c_str();
    const csp::common::String VerboseLog
        = fmt::format("NetworkEventBus::StopListenAllNetworkEvents: Removed 1 network event registration/s with EventReceiverId: {}.", ReceiverId)
              .c_str();
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Verbose, SuccessLog)).Times(1);
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Verbose, VerboseLog)).Times(1);

    const csp::common::Array<NetworkEventRegistration> InitialRegisteredEvents = SystemsManager.GetEventBus()->AllRegistrations();
    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId, EventName, [](const csp::common::NetworkEventData& /*NetworkEventData*/) { });
    const csp::common::Array<NetworkEventRegistration> AddedRegistration = SystemsManager.GetEventBus()->AllRegistrations();

    EXPECT_TRUE(AddedRegistration.Size() == InitialRegisteredEvents.Size() + 1);
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, EventName }));

    SystemsManager.GetEventBus()->StopListenAllNetworkEvents(ReceiverId);

    const csp::common::Array<NetworkEventRegistration> RemovedRegistration = SystemsManager.GetEventBus()->AllRegistrations();
    EXPECT_TRUE(RemovedRegistration.Size() == InitialRegisteredEvents.Size());
    EXPECT_FALSE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId, EventName }));
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, RegisterMultiStopAll)
{
    using namespace csp::multiplayer;

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const char* ReceiverId1 = "TestReceiverId1";
    const char* EventName = "TestEventName";
    const char* OperationName = "TestEventName";

    const csp::common::Array<NetworkEventRegistration> InitialRegisteredEvents = SystemsManager.GetEventBus()->AllRegistrations();
    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId1, EventName, [](const csp::common::NetworkEventData& /*NetworkEventData*/) { });
    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(
        ReceiverId1, OperationName, [](const csp::common::AsyncCallCompletedEventData& /*NetworkEventData*/) { });
    const csp::common::Array<NetworkEventRegistration> AddedRegistration = SystemsManager.GetEventBus()->AllRegistrations();

    EXPECT_TRUE(AddedRegistration.Size() == InitialRegisteredEvents.Size() + 2);
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId1, EventName }));
    EXPECT_TRUE(AddedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId1, OperationName }));

    SystemsManager.GetEventBus()->StopListenAllNetworkEvents(ReceiverId1);

    const csp::common::Array<NetworkEventRegistration> RemovedRegistration = SystemsManager.GetEventBus()->AllRegistrations();
    EXPECT_TRUE(RemovedRegistration.Size() == InitialRegisteredEvents.Size());
    EXPECT_FALSE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId1, EventName }));
    EXPECT_FALSE(RemovedRegistration.ToList().Contains(NetworkEventRegistration { ReceiverId1, OperationName }));
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, RejectNullReceiverIdForEventRegistration)
{
    using namespace csp::multiplayer;

    RAIIMockLogger MockLogger { };

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const char* ReceiverId = "";
    const char* EventName = "TestEventName";

    const csp::common::String Error
        = fmt::format("NetworkEventBus: Expected non-empty EventReceiverId for event {}. Registration denied.", EventName).c_str();
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Error, Error)).Times(1);

    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId, EventName, [](const csp::common::NetworkEventData& /*NetworkEventData*/) { });
    auto AllRegistrations = SystemsManager.GetEventBus()->AllRegistrations();
    EXPECT_FALSE(std::any_of(AllRegistrations.begin(), AllRegistrations.end(),
        [ReceiverId](const NetworkEventRegistration& Registration) { return Registration.EventReceiverId == ReceiverId; }));
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, RejectNullCallback)
{
    using namespace csp::multiplayer;

    RAIIMockLogger MockLogger { };

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const char* ReceiverId = "TestReceiverId";
    const char* EventName = "TestEventName";

    const csp::common::String Error = fmt::format(
        "NetworkEventBus: Expected non-null callback for event {} with EventReceiverId: {}. Registration denied.", EventName, ReceiverId)
                                          .c_str();
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Error, Error)).Times(1);

    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId, EventName, nullptr);
    auto AllRegistrations = SystemsManager.GetEventBus()->AllRegistrations();
    EXPECT_FALSE(std::any_of(AllRegistrations.begin(), AllRegistrations.end(),
        [ReceiverId](const NetworkEventRegistration& Registration) { return Registration.EventReceiverId == ReceiverId; }));
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, RejectNullCallbackAsyncCallCompleted)
{
    using namespace csp::multiplayer;

    RAIIMockLogger MockLogger { };

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const char* ReceiverId = "TestReceiverId";
    const char* OperationName = "DuplicateSpaceAsync";

    const csp::common::String Error = fmt::format(
        "NetworkEventBus: Expected non-null callback for event {} with EventReceiverId: {}. Registration denied.", OperationName, ReceiverId)
                                          .c_str();
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Error, Error)).Times(1);

    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(ReceiverId, OperationName, nullptr);

    auto AllRegistrations = SystemsManager.GetEventBus()->AllRegistrations();

    EXPECT_FALSE(std::any_of(AllRegistrations.begin(), AllRegistrations.end(),
        [ReceiverId](const NetworkEventRegistration& Registration) { return Registration.EventReceiverId == ReceiverId; }));
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, RejectNoOperationNameAsyncCallCompleted)
{
    using namespace csp::multiplayer;

    RAIIMockLogger MockLogger { };

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const csp::common::String Error = "NetworkEventBus: Expected non-empty name for event registration. Registration denied.";
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Error, Error)).Times(1);

    const char* ReceiverId = "TestReceiverId";
    const char* InvalidOperationName = "";

    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(ReceiverId, InvalidOperationName, nullptr);

    auto AllRegistrations = SystemsManager.GetEventBus()->AllRegistrations();

    EXPECT_FALSE(std::any_of(AllRegistrations.begin(), AllRegistrations.end(),
        [ReceiverId](const NetworkEventRegistration& Registration) { return Registration.EventReceiverId == ReceiverId; }));
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, RejectDuplicateRegistration)
{
    using namespace csp::multiplayer;

    RAIIMockLogger MockLogger { };

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const char* ReceiverId = "TestReceiverId";
    const char* EventName = "TestEventName";

    const char* ReceiverId2 = "TestReceiverId2";
    const char* EventName2 = "TestEventName2";

    const csp::common::String Success1 = fmt::format("Registering {} network event. EventReceiverId: {}.", EventName, ReceiverId).c_str();
    const csp::common::String Success2 = fmt::format("Registering {} network event. EventReceiverId: {}.", EventName, ReceiverId2).c_str();
    const csp::common::String Success3 = fmt::format("Registering {} network event. EventReceiverId: {}.", EventName2, ReceiverId).c_str();
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Verbose, Success1)).Times(1);
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Verbose, Success2)).Times(1);
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Verbose, Success3)).Times(1);

    const csp::common::String Error = fmt::format("NetworkEventBus: Attempting to register a duplicate {} network event "
                                                  "with EventReceiverId: {}. Registration denied.",
        EventName, ReceiverId2)
                                          .c_str();
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Warning, Error)).Times(1);

    const auto StartSize = SystemsManager.GetEventBus()->AllRegistrations().Size();

    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId, EventName, [](const csp::common::NetworkEventData& /*NetworkEventData*/) { });
    EXPECT_EQ(SystemsManager.GetEventBus()->AllRegistrations().Size(), StartSize + 1);
    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId2, EventName, [](const csp::common::NetworkEventData& /*NetworkEventData*/) { });
    EXPECT_EQ(SystemsManager.GetEventBus()->AllRegistrations().Size(), StartSize + 2);
    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId, EventName2, [](const csp::common::NetworkEventData& /*NetworkEventData*/) { });
    EXPECT_EQ(SystemsManager.GetEventBus()->AllRegistrations().Size(), StartSize + 3);

    // This one should be rejected
    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId2, EventName, [](const csp::common::NetworkEventData& /*NetworkEventData*/) { });
    EXPECT_EQ(SystemsManager.GetEventBus()->AllRegistrations().Size(), StartSize + 3);
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, RejectDuplicateRegistrationAsyncCallCompleted)
{
    using namespace csp::multiplayer;

    RAIIMockLogger MockLogger { };

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const char* ReceiverId = "TestReceiverId";
    const char* OperationName1 = "DuplicateSpaceAsync";

    const char* ReceiverId2 = "TestReceiverId2";
    const char* OperationName2 = "CreateSnapshotAsync";

    const csp::common::String Success1 = fmt::format("Registering {} network event. EventReceiverId: {}.", OperationName1, ReceiverId).c_str();
    const csp::common::String Success2 = fmt::format("Registering {} network event. EventReceiverId: {}.", OperationName1, ReceiverId2).c_str();
    const csp::common::String Success3 = fmt::format("Registering {} network event. EventReceiverId: {}.", OperationName2, ReceiverId).c_str();

    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Verbose, Success1)).Times(1);
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Verbose, Success2)).Times(1);
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Verbose, Success3)).Times(1);

    const csp::common::String Error
        = fmt::format("NetworkEventBus: Attempting to register a duplicate {} network event with EventReceiverId: {}. Registration denied.",
            OperationName1, ReceiverId2)
              .c_str();
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Warning, Error)).Times(1);

    const auto StartSize = SystemsManager.GetEventBus()->AllRegistrations().Size();

    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(
        ReceiverId, OperationName1, [](const csp::common::AsyncCallCompletedEventData& /*NetworkEventData*/) { });
    EXPECT_EQ(SystemsManager.GetEventBus()->AllRegistrations().Size(), StartSize + 1);

    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(
        ReceiverId2, OperationName1, [](const csp::common::AsyncCallCompletedEventData& /*NetworkEventData*/) { });
    EXPECT_EQ(SystemsManager.GetEventBus()->AllRegistrations().Size(), StartSize + 2);

    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(
        ReceiverId, OperationName2, [](const csp::common::AsyncCallCompletedEventData& /*NetworkEventData*/) { });
    EXPECT_EQ(SystemsManager.GetEventBus()->AllRegistrations().Size(), StartSize + 3);

    // This one should be rejected
    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(
        ReceiverId2, OperationName1, [](const csp::common::AsyncCallCompletedEventData& /*NetworkEventData*/) { });
    EXPECT_EQ(SystemsManager.GetEventBus()->AllRegistrations().Size(), StartSize + 3);
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, RejectUnknownDeregistration)
{
    using namespace csp::multiplayer;

    RAIIMockLogger MockLogger { };

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const char* ReceiverId = "TestReceiverId";
    const char* EventName = "TestEventName";

    const csp::common::String Error
        = fmt::format("NetworkEventBus::StopListenCustomNetworkEvent: Could not find custom network event registration with Event ReceiverId: {}, "
                      "Event: {}. Deregistration denied.",
            ReceiverId, EventName)
              .c_str();
    const csp::common::String Error1
        = fmt::format("NetworkEventBus::StopListenAllNetworkEvents: Could not find any network events registered with EventReceiverId: {}. No "
                      "events were deregistered.",
            ReceiverId)
              .c_str();
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Verbose, Error)).Times(1);
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Log, Error1)).Times(1);

    SystemsManager.GetEventBus()->StopListenCustomNetworkEvent(ReceiverId, EventName);
    SystemsManager.GetEventBus()->StopListenAllNetworkEvents(ReceiverId);
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, RejectUnknownDeregistrationAsyncCallCompleted)
{
    using namespace csp::multiplayer;

    RAIIMockLogger MockLogger { };

    auto& SystemsManager = csp::systems::SystemsManager::Get();

    const char* ReceiverId = "TestReceiverId";
    const char* OperationName = "DuplicateSpaceAsync";

    const csp::common::String Error
        = fmt::format("NetworkEventBus::StopListenAsyncCallCompletedEvent: Could not find async call completed network event for registration with "
                      "Event ReceiverId: {} for Operation: {}. Deregistration denied.",
            ReceiverId, OperationName)
              .c_str();

    const csp::common::String Error1
        = fmt::format("NetworkEventBus::StopListenAllNetworkEvents: Could not find any network events registered with EventReceiverId: {}. No "
                      "events were deregistered.",
            ReceiverId)
              .c_str();

    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Verbose, Error)).Times(1);
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Log, Error1)).Times(1);

    SystemsManager.GetEventBus()->StopListenAsyncCallCompletedEvent(ReceiverId, OperationName);
    SystemsManager.GetEventBus()->StopListenAllNetworkEvents(ReceiverId);
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, SingleEventSingleReciever)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* UserSystem = SystemsManager.GetUserSystem();
    auto* Connection = SystemsManager.GetMultiplayerConnection();

    const char* ReceiverId = "TestReceiverId";
    const char* EventName = "TestEventName";

    const char* TestValValue = "TestVal";

    // Log in
    csp::common::String UserId;
    LogInAsNewTestUser(UserSystem, UserId);

    auto [FlagSetResult] = AWAIT(Connection, SetAllowSelfMessagingFlag, true);
    EXPECT_EQ(FlagSetResult, csp::multiplayer::ErrorCode::None);

    CreateTestSpaceAndEnterScope(SystemsManager.GetSpaceSystem(), Connection);

    auto ErrorCallback = [](ErrorCode Error) { ASSERT_EQ(Error, ErrorCode::None); };

    std::promise<csp::common::Array<csp::common::ReplicatedValue>> NetworkEventPromise;
    std::future<csp::common::Array<csp::common::ReplicatedValue>> NetworkEventFuture = NetworkEventPromise.get_future();

    const auto TestDoubleValue = 1.0 + std::numeric_limits<double>::epsilon();

    const csp::common::Array<csp::common::ReplicatedValue> ValsToSend = {
        csp::common::ReplicatedValue { TestValValue },
        csp::common::ReplicatedValue { 1.0f },
        csp::common::ReplicatedValue { TestDoubleValue },
    };

    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId, EventName,
        [&NetworkEventPromise](const csp::common::NetworkEventData& NetworkEventData)
        { NetworkEventPromise.set_value(NetworkEventData.EventValues); });

    SystemsManager.GetEventBus()->SendNetworkEventToClient(EventName, ValsToSend, Connection->GetClientId(), ErrorCallback);

    const csp::common::Array<csp::common::ReplicatedValue> ReceivedVals = NetworkEventFuture.get();
    EXPECT_EQ(ReceivedVals.Size(), 3);
    EXPECT_EQ(ReceivedVals[0].GetReplicatedValueType(), csp::common::ReplicatedValueType::String);
    EXPECT_EQ(ReceivedVals[1].GetReplicatedValueType(), csp::common::ReplicatedValueType::Float);
    EXPECT_EQ(ReceivedVals[2].GetReplicatedValueType(), csp::common::ReplicatedValueType::Double);
    EXPECT_EQ(ReceivedVals[0].GetString(), TestValValue);
    EXPECT_EQ(ReceivedVals[1].GetFloat(), 1.0f);
    EXPECT_EQ(ReceivedVals[2].GetDouble(), TestDoubleValue);
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, SingleEventSingleRecieverAsyncCallCompleted)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* UserSystem = SystemsManager.GetUserSystem();
    auto* Connection = SystemsManager.GetMultiplayerConnection();

    std::string ReceiverId = "TestReceiverId";
    std::string EventName = "AsyncCallCompleted";
    std::map<std::string, mcs::ItemComponentData> ReferencesStringMap { { std::string { "SpaceId" },
        mcs::ItemComponentData { std::string { "TestSpaceId" } } } };
    std::string OperationName = "DuplicateSpaceAsync";
    std::optional<bool> Success = true;
    std::string StatusReason = "";

    // Log in
    csp::common::String UserId;
    LogInAsNewTestUser(UserSystem, UserId);

    auto [FlagSetResult] = AWAIT(Connection, SetAllowSelfMessagingFlag, true);
    EXPECT_EQ(FlagSetResult, csp::multiplayer::ErrorCode::None);

    CreateTestSpaceAndEnterScope(SystemsManager.GetSpaceSystem(), Connection);

    std::promise<csp::common::AsyncCallCompletedEventData> NetworkEventPromise;
    std::future<csp::common::AsyncCallCompletedEventData> NetworkEventFuture = NetworkEventPromise.get_future();

    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(ReceiverId.c_str(), OperationName.c_str(),
        [&NetworkEventPromise](const csp::common::AsyncCallCompletedEventData& NetworkEventData)
        { NetworkEventPromise.set_value(NetworkEventData); });

    mcs::EventMessage Event = CreateAsyncCallCompleteEventMessage(EventName, static_cast<uint32_t>(Connection->GetClientId()),
        static_cast<uint32_t>(Connection->GetClientId()), OperationName, ReferencesStringMap, Success, StatusReason);

    SignalRSerializer Serializer;
    Serializer.WriteValue(Event);

    std::vector<signalr::value> Params { Serializer.Get() };

    Connection->GetSignalRConnection()->Send("SendEventMessage", Params);

    const csp::common::AsyncCallCompletedEventData ReceivedEvent = NetworkEventFuture.get();

    EXPECT_EQ(ReceivedEvent.OperationName, csp::common::String { OperationName.c_str() });
    ASSERT_EQ(ReceivedEvent.References.Size(), ReferencesStringMap.size());
    EXPECT_EQ(ReceivedEvent.References["SpaceId"], csp::common::String { std::get<std::string>(ReferencesStringMap["SpaceId"].GetValue()).c_str() });
    EXPECT_EQ(ReceivedEvent.Success, Success.value());
    EXPECT_EQ(ReceivedEvent.StatusReason, csp::common::String { StatusReason.c_str() });
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, SingleEventMultiReciever)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* UserSystem = SystemsManager.GetUserSystem();
    auto* Connection = SystemsManager.GetMultiplayerConnection();

    const char* ReceiverId = "TestReceiverId";
    const char* EventName = "TestEventName";
    const char* ReceiverId2 = "TestReceiverId2";
    const char* TestValValue = "TestVal";

    // Log in
    csp::common::String UserId;
    LogInAsNewTestUser(UserSystem, UserId);

    auto [FlagSetResult] = AWAIT(Connection, SetAllowSelfMessagingFlag, true);
    EXPECT_EQ(FlagSetResult, csp::multiplayer::ErrorCode::None);

    CreateTestSpaceAndEnterScope(SystemsManager.GetSpaceSystem(), Connection);

    auto ErrorCallback = [](ErrorCode Error) { ASSERT_EQ(Error, ErrorCode::None); };

    std::promise<csp::common::Array<csp::common::ReplicatedValue>> NetworkEventPromise;
    std::future<csp::common::Array<csp::common::ReplicatedValue>> NetworkEventFuture = NetworkEventPromise.get_future();

    const csp::common::Array<csp::common::ReplicatedValue> ValsToSend
        = { csp::common::ReplicatedValue { TestValValue }, csp::common::ReplicatedValue { 1.0f } };

    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId, EventName,
        [&NetworkEventPromise](const csp::common::NetworkEventData& NetworkEventData)
        { NetworkEventPromise.set_value(NetworkEventData.EventValues); });

    std::promise<csp::common::Array<csp::common::ReplicatedValue>> NetworkEventPromise1;
    std::future<csp::common::Array<csp::common::ReplicatedValue>> NetworkEventFuture1 = NetworkEventPromise1.get_future();

    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId2, EventName,
        [&NetworkEventPromise1](const csp::common::NetworkEventData& NetworkEventData)
        { NetworkEventPromise1.set_value(NetworkEventData.EventValues); });

    SystemsManager.GetEventBus()->SendNetworkEventToClient(EventName, ValsToSend, Connection->GetClientId(), ErrorCallback);

    // Both recievers should recieve this event
    const csp::common::Array<csp::common::ReplicatedValue> ReceivedVals = NetworkEventFuture.get();
    const csp::common::Array<csp::common::ReplicatedValue> ReceivedVals1 = NetworkEventFuture1.get();
    EXPECT_EQ(ReceivedVals.Size(), ReceivedVals1.Size());
    EXPECT_EQ(ReceivedVals[0].GetReplicatedValueType(), ReceivedVals1[0].GetReplicatedValueType());
    EXPECT_EQ(ReceivedVals[1].GetReplicatedValueType(), ReceivedVals1[1].GetReplicatedValueType());
    EXPECT_EQ(ReceivedVals[0].GetString(), ReceivedVals1[0].GetString());
    EXPECT_EQ(ReceivedVals[1].GetFloat(), ReceivedVals1[1].GetFloat());
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, SingleEventMultiRecieverAsyncCallCompleted)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* UserSystem = SystemsManager.GetUserSystem();
    auto* Connection = SystemsManager.GetMultiplayerConnection();

    std::string ReceiverId = "TestReceiverId";
    std::string EventName = "AsyncCallCompleted";
    std::string ReceiverId2 = "TestReceiverId2";
    std::string OperationName = "DuplicateSpaceAsync";
    std::map<std::string, mcs::ItemComponentData> ReferencesStringMap { { std::string { "SpaceId" },
        mcs::ItemComponentData { std::string { "TestSpaceId" } } } };
    std::optional<bool> Success = true;
    std::string StatusReason = "";

    // Log in
    csp::common::String UserId;
    LogInAsNewTestUser(UserSystem, UserId);

    auto [FlagSetResult] = AWAIT(Connection, SetAllowSelfMessagingFlag, true);
    EXPECT_EQ(FlagSetResult, csp::multiplayer::ErrorCode::None);

    CreateTestSpaceAndEnterScope(SystemsManager.GetSpaceSystem(), Connection);

    std::promise<csp::common::AsyncCallCompletedEventData> NetworkEventPromise;
    std::future<csp::common::AsyncCallCompletedEventData> NetworkEventFuture = NetworkEventPromise.get_future();

    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(ReceiverId.c_str(), OperationName.c_str(),
        [&NetworkEventPromise](const csp::common::AsyncCallCompletedEventData& NetworkEventData)
        { NetworkEventPromise.set_value(NetworkEventData); });

    std::promise<csp::common::AsyncCallCompletedEventData> NetworkEventPromise1;
    std::future<csp::common::AsyncCallCompletedEventData> NetworkEventFuture1 = NetworkEventPromise1.get_future();

    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(ReceiverId2.c_str(), OperationName.c_str(),
        [&NetworkEventPromise1](const csp::common::AsyncCallCompletedEventData& NetworkEventData)
        { NetworkEventPromise1.set_value(NetworkEventData); });

    mcs::EventMessage Event = CreateAsyncCallCompleteEventMessage(EventName, static_cast<uint32_t>(Connection->GetClientId()),
        static_cast<uint32_t>(Connection->GetClientId()), OperationName, ReferencesStringMap, Success, StatusReason);

    SignalRSerializer Serializer;
    Serializer.WriteValue(Event);

    std::vector<signalr::value> Params { Serializer.Get() };

    Connection->GetSignalRConnection()->Send("SendEventMessage", Params);

    // Both recievers should recieve this event
    const csp::common::AsyncCallCompletedEventData ReceivedEvent = NetworkEventFuture.get();
    const csp::common::AsyncCallCompletedEventData ReceivedEvent1 = NetworkEventFuture1.get();

    EXPECT_EQ(ReceivedEvent.OperationName, ReceivedEvent1.OperationName);
    ASSERT_EQ(ReceivedEvent.References.Size(), ReceivedEvent1.References.Size());
    EXPECT_EQ(ReceivedEvent.References["SpaceId"], ReceivedEvent1.References["SpaceId"]);
    EXPECT_EQ(ReceivedEvent.Success, ReceivedEvent1.Success);
    EXPECT_EQ(ReceivedEvent.StatusReason, ReceivedEvent1.StatusReason);
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, MultiEventSingleReceiver)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* UserSystem = SystemsManager.GetUserSystem();
    auto* Connection = SystemsManager.GetMultiplayerConnection();

    const char* ReceiverId = "TestReceiverId";
    const char* EventName = "TestEventName";

    const char* EventName2 = "TestEventName2";

    const char* TestValValue = "TestVal";

    // Log in
    csp::common::String UserId;
    LogInAsNewTestUser(UserSystem, UserId);

    auto [FlagSetResult] = AWAIT(Connection, SetAllowSelfMessagingFlag, true);
    EXPECT_EQ(FlagSetResult, csp::multiplayer::ErrorCode::None);

    CreateTestSpaceAndEnterScope(SystemsManager.GetSpaceSystem(), Connection);

    auto ErrorCallback = [](ErrorCode Error) { ASSERT_EQ(Error, ErrorCode::None); };

    std::promise<csp::common::Array<csp::common::ReplicatedValue>> NetworkEventPromise;
    std::future<csp::common::Array<csp::common::ReplicatedValue>> NetworkEventFuture = NetworkEventPromise.get_future();

    std::promise<csp::common::Array<csp::common::ReplicatedValue>> NetworkEventPromise1;
    std::future<csp::common::Array<csp::common::ReplicatedValue>> NetworkEventFuture1 = NetworkEventPromise1.get_future();

    const csp::common::Array<csp::common::ReplicatedValue> ValsToSend
        = { csp::common::ReplicatedValue { TestValValue }, csp::common::ReplicatedValue { 1.0f } };

    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId, EventName,
        [&NetworkEventPromise](const csp::common::NetworkEventData& NetworkEventData)
        { NetworkEventPromise.set_value(NetworkEventData.EventValues); });
    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId, EventName2,
        [&NetworkEventPromise1](const csp::common::NetworkEventData& NetworkEventData)
        { NetworkEventPromise1.set_value(NetworkEventData.EventValues); });

    SystemsManager.GetEventBus()->SendNetworkEventToClient(EventName, ValsToSend, Connection->GetClientId(), ErrorCallback);

    const csp::common::Array<csp::common::ReplicatedValue> ReceivedVals = NetworkEventFuture.get();
    EXPECT_EQ(ReceivedVals.Size(), 2);
    EXPECT_EQ(ReceivedVals[0].GetReplicatedValueType(), csp::common::ReplicatedValueType::String);
    EXPECT_EQ(ReceivedVals[1].GetReplicatedValueType(), csp::common::ReplicatedValueType::Float);
    EXPECT_EQ(ReceivedVals[0].GetString(), TestValValue);
    EXPECT_EQ(ReceivedVals[1].GetFloat(), 1.0f);

    // The other event should not have been recieved as it has not been fired
    EXPECT_TRUE(NetworkEventFuture1.wait_for(std::chrono::milliseconds { 0 }) != std::future_status::ready);

    SystemsManager.GetEventBus()->SendNetworkEventToClient(EventName2, ValsToSend, Connection->GetClientId(), ErrorCallback);
    const csp::common::Array<csp::common::ReplicatedValue> ReceivedVals1 = NetworkEventFuture1.get();
    EXPECT_EQ(ReceivedVals1.Size(), 2);
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, MultiAsyncCallCompletedEventSingleReceiver)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* UserSystem = SystemsManager.GetUserSystem();
    auto* Connection = SystemsManager.GetMultiplayerConnection();

    std::string ReceiverId = "TestReceiverId";
    std::string EventName = "AsyncCallCompleted";
    std::map<std::string, mcs::ItemComponentData> ReferencesStringMap { { std::string { "SpaceId" },
        mcs::ItemComponentData { std::string { "TestSpaceId" } } } };
    std::string OperationName1 = "DuplicateSpaceAsync";
    std::string OperationName2 = "CreateSnapshotAsync";
    std::optional<bool> Success = true;
    std::string StatusReason = "";

    // Log in
    csp::common::String UserId;
    LogInAsNewTestUser(UserSystem, UserId);

    auto [FlagSetResult] = AWAIT(Connection, SetAllowSelfMessagingFlag, true);
    EXPECT_EQ(FlagSetResult, csp::multiplayer::ErrorCode::None);

    CreateTestSpaceAndEnterScope(SystemsManager.GetSpaceSystem(), Connection);

    std::promise<csp::common::AsyncCallCompletedEventData> NetworkEventPromise;
    std::future<csp::common::AsyncCallCompletedEventData> NetworkEventFuture = NetworkEventPromise.get_future();

    std::promise<csp::common::AsyncCallCompletedEventData> NetworkEventPromise1;
    std::future<csp::common::AsyncCallCompletedEventData> NetworkEventFuture1 = NetworkEventPromise1.get_future();

    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(ReceiverId.c_str(), OperationName1.c_str(),
        [&NetworkEventPromise](const csp::common::AsyncCallCompletedEventData& NetworkEventData)
        { NetworkEventPromise.set_value(NetworkEventData); });

    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(ReceiverId.c_str(), OperationName2.c_str(),
        [&NetworkEventPromise1](const csp::common::AsyncCallCompletedEventData& NetworkEventData)
        { NetworkEventPromise1.set_value(NetworkEventData); });

    {
        mcs::EventMessage Event = CreateAsyncCallCompleteEventMessage(EventName, static_cast<uint32_t>(Connection->GetClientId()),
            static_cast<uint32_t>(Connection->GetClientId()), OperationName1, ReferencesStringMap, Success, StatusReason);

        SignalRSerializer Serializer;
        Serializer.WriteValue(Event);

        std::vector<signalr::value> Params { Serializer.Get() };

        Connection->GetSignalRConnection()->Send("SendEventMessage", Params);
    }

    const csp::common::AsyncCallCompletedEventData ReceivedEvent = NetworkEventFuture.get();

    EXPECT_EQ(ReceivedEvent.OperationName, csp::common::String { OperationName1.c_str() });
    ASSERT_EQ(ReceivedEvent.References.Size(), ReferencesStringMap.size());
    EXPECT_EQ(ReceivedEvent.References["SpaceId"], csp::common::String { std::get<std::string>(ReferencesStringMap["SpaceId"].GetValue()).c_str() });
    EXPECT_EQ(ReceivedEvent.Success, Success.value());
    EXPECT_EQ(ReceivedEvent.StatusReason, csp::common::String { StatusReason.c_str() });

    // The other event should not have been recieved as it has not been fired
    EXPECT_TRUE(NetworkEventFuture1.wait_for(std::chrono::milliseconds { 0 }) != std::future_status::ready);

    {
        mcs::EventMessage Event = CreateAsyncCallCompleteEventMessage(EventName, static_cast<uint32_t>(Connection->GetClientId()),
            static_cast<uint32_t>(Connection->GetClientId()), OperationName2, ReferencesStringMap, Success, StatusReason);

        SignalRSerializer Serializer;
        Serializer.WriteValue(Event);

        std::vector<signalr::value> Params { Serializer.Get() };

        Connection->GetSignalRConnection()->Send("SendEventMessage", Params);
    }

    const csp::common::AsyncCallCompletedEventData ReceivedEvent1 = NetworkEventFuture1.get();

    EXPECT_EQ(ReceivedEvent1.OperationName, csp::common::String { OperationName2.c_str() });
    ASSERT_EQ(ReceivedEvent1.References.Size(), ReferencesStringMap.size());
    EXPECT_EQ(ReceivedEvent1.References["SpaceId"], csp::common::String { std::get<std::string>(ReferencesStringMap["SpaceId"].GetValue()).c_str() });
    EXPECT_EQ(ReceivedEvent1.Success, Success.value());
    EXPECT_EQ(ReceivedEvent1.StatusReason, csp::common::String { StatusReason.c_str() });
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, TestNoConnectionRegistration)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();

    RAIIMockLogger MockLogger { };

    const csp::common::String NoConnectionError = "Error : Multiplayer connection is unavailable, NetworkEventBus cannot start listening to events.";
    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Error, NoConnectionError)).Times(1);

    // Bit of a cheat. The internal logic (at point of writing test), is more interested in whether Connection->SignalRConnection() is null, however
    // we inject the Connection object so we just use the check against that as a proxy for whether the error is emitted. Good enough!
    csp::multiplayer::NetworkEventBus NoConnectionEventBus { nullptr, *SystemsManager.GetLogSystem() };
    EXPECT_FALSE(NoConnectionEventBus.StartEventMessageListening());
}

CSP_PUBLIC_TEST(DISABLED_CSPEngine, EventBusTests, TestMulticastEventToAllClients)
{
    // Spin up 2 other clients
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* UserSystem = SystemsManager.GetUserSystem();
    auto* Connection = SystemsManager.GetMultiplayerConnection();
    auto* SpaceSystem = SystemsManager.GetSpaceSystem();

    // Log in
    csp::common::String UserId;
    LogInAsNewTestUser(UserSystem, UserId);

    // Create users
    auto TestRunnerUser1 = CreateTestUser();
    auto TestRunnerUser2 = CreateTestUser();

    csp::systems::Space TestSpace = CreateTestSpaceAndEnterScope(SpaceSystem, Connection);

    MultiplayerTestRunnerProcess EventBusPingRunner1
        = MultiplayerTestRunnerProcess(MultiplayerTestRunner::TestIdentifiers::TestIdentifier::EVENT_BUS_PING)
              .SetSpaceId(TestSpace.Id.c_str())
              .SetLoginEmail(TestRunnerUser1.Email.c_str())
              .SetPassword(GeneratedTestAccountPassword)
              .SetEndpoint(EndpointBaseURI())
              .SetTimeoutInSeconds(30);

    MultiplayerTestRunnerProcess EventBusPingRunner2
        = MultiplayerTestRunnerProcess(MultiplayerTestRunner::TestIdentifiers::TestIdentifier::EVENT_BUS_PING)
              .SetSpaceId(TestSpace.Id.c_str())
              .SetLoginEmail(TestRunnerUser2.Email.c_str())
              .SetPassword(GeneratedTestAccountPassword)
              .SetEndpoint(EndpointBaseURI())
              .SetTimeoutInSeconds(30);

    std::future<void> RunnerListening1 = EventBusPingRunner1.ReadyForAssertionsFuture();
    std::future<void> RunnerListening2 = EventBusPingRunner2.ReadyForAssertionsFuture();

    EventBusPingRunner1.StartProcess();
    EventBusPingRunner2.StartProcess();

    // Wait for the runners to both be listening
    RunnerListening1.wait();
    RunnerListening2.wait();

    // Register interest in the ping response
    std::promise<void> TwoPingsResponsePromise;
    std::future<void> TwoPingsResponseFuture = TwoPingsResponsePromise.get_future();
    std::atomic<int> ReceivedPings = 0;

    const char* ReceiverId = "TestReceiverId";
    const char* PintRequestEventName = "EventPingRequest";
    const char* PingResponseEventName = "EventPingResponse";

    SystemsManager.GetEventBus()->ListenCustomNetworkEvent(ReceiverId, PingResponseEventName,
        [&ReceivedPings, &TwoPingsResponsePromise](const csp::common::NetworkEventData& /*NetworkEventData*/)
        {
            std::cout << "Received Event Bus Ping." << std::endl;
            // fetch_add returns the old value for thready reasons. (std::latch would be better here given c++20)
            if (ReceivedPings.fetch_add(1) + 1 == 2)
            {
                TwoPingsResponsePromise.set_value();
            }
        });

    // Send the ping event to all clients
    SystemsManager.GetEventBus()->SendNetworkEvent(PintRequestEventName, { }, [](ErrorCode Error) { ASSERT_EQ(Error, ErrorCode::None); });

    // Expect to have had two responses
    auto Status = TwoPingsResponseFuture.wait_for(30s);
    EXPECT_EQ(Status, std::future_status::ready) << "TwoPingsResponsePromise was never set";
}

CSP_PUBLIC_TEST(CSPEngine, EventBusTests, EventDispatchReplicatedValueException)
{
    auto& SystemsManager = csp::systems::SystemsManager::Get();
    auto* UserSystem = SystemsManager.GetUserSystem();
    auto* Connection = SystemsManager.GetMultiplayerConnection();

    RAIIMockLogger MockLogger { };
    // Ensure the MockLogger will ignore all logs except the one we care about
    EXPECT_CALL(MockLogger.MockLogCallback, Call(::testing::_, ::testing::_)).Times(::testing::AnyNumber());

    const char* ReceiverId = "TestReceiverId";
    const char* EventName = "AsyncCallCompleted";

    const csp::common::String Error
        = fmt::format("NetworkEventBus: Failed to deserialize event '{}'. Registered events will not be fired.", EventName).c_str();

    std::promise<void> LogCallPromise;
    std::future<void> LogCallFuture = LogCallPromise.get_future();

    EXPECT_CALL(MockLogger.MockLogCallback, Call(csp::common::LogLevel::Error, Error))
        .Times(1)
        .WillOnce([&LogCallPromise]() { LogCallPromise.set_value(); });

    int64_t TestValue = 5;

    // Log in
    csp::common::String UserId;
    LogInAsNewTestUser(UserSystem, UserId);

    auto [FlagSetResult] = AWAIT(Connection, SetAllowSelfMessagingFlag, true);
    EXPECT_EQ(FlagSetResult, csp::multiplayer::ErrorCode::None);

    CreateTestSpaceAndEnterScope(SystemsManager.GetSpaceSystem(), Connection);

    auto ErrorCallback = [](ErrorCode Error) { ASSERT_EQ(Error, ErrorCode::None); };

    std::promise<void> NetworkEventPromise;
    std::future<void> NetworkEventFuture = NetworkEventPromise.get_future();

    // The AsyncCallCompleted event is expected to be sent with the following payload:
    // - csp::common::String OperationName
    // - csp::common::Map<csp::common::String, csp::common::String> References
    // - bool Success
    // - csp::common::String StatusReason
    // The following data is invalid and will result in a ReplicatedValueException being thrown.
    // Note: There is currently no way to observe the error with the current api and so we are having to check for the error log instead.
    const csp::common::Array<csp::common::ReplicatedValue> EventData = { csp::common::ReplicatedValue { TestValue } };

    SystemsManager.GetEventBus()->ListenAsyncCallCompletedEvent(ReceiverId, EventName,
        [&NetworkEventPromise](const csp::common::AsyncCallCompletedEventData& /* NetworkEventData */) { NetworkEventPromise.set_value(); });

    SystemsManager.GetEventBus()->SendNetworkEventToClient(EventName, EventData, Connection->GetClientId(), ErrorCallback);

    std::future_status LogStatus = LogCallFuture.wait_for(std::chrono::seconds(30));
    ASSERT_EQ(LogStatus, std::future_status::ready)
        << "EventDispatchReplicatedValueException: Test timed out waiting for the deserialize-failure error log.";

    EXPECT_NE(NetworkEventFuture.wait_for(std::chrono::milliseconds(0)), std::future_status::ready)
        << "Network Event should not be dispatched since a ReplicatedValueException was thrown for the invalid ReplicatedValue type.";
}

// A malformed event is dropped whole, so its listeners aren't called.
CSP_PUBLIC_TEST_WITH_MOCKS(CSPEngine, EventBusTestsWithMocks, MalformedEventIsNotDispatched)
{
    auto* EventBus = csp::systems::SystemsManager::Get().GetEventBus();

    RAIIMockLogger MockLogger { };
    EXPECT_CALL(MockLogger.MockLogCallback, Call).Times(::testing::AnyNumber());
    EXPECT_CALL(MockLogger.MockLogCallback,
        Call(csp::common::LogLevel::Error,
            csp::common::String { "NetworkEventBus: Error encountered during event deserialisation: Trying to deserialize unsupported "
                                  "ItemComponentDataType" }))
        .Times(1);

    // Capture the handler the event bus registers with SignalR, so we can deliver events to it as if they came from the server.
    ISignalRConnection::MethodInvokedHandler EventMessageHandler;
    EXPECT_CALL(*SignalRMock, On(std::string { "OnEventMessage" }, ::testing::_, ::testing::_))
        .WillOnce(
            [&EventMessageHandler](const std::string&, const ISignalRConnection::MethodInvokedHandler& Handler, csp::common::LogSystem&)
            {
                EventMessageHandler = Handler;
                return true;
            });

    ASSERT_TRUE(EventBus->StartEventMessageListening());
    ASSERT_TRUE(EventMessageHandler);

    // Only the well formed event reaches the listener.
    ::testing::MockFunction<void(const csp::common::NetworkEventData&)> EventCallback;
    EXPECT_CALL(EventCallback, Call).Times(1);
    EventBus->ListenCustomNetworkEvent("TestReceiverId", "TestEventName", EventCallback.AsStdFunction());

    const mcs::EventMessage Event { "TestEventName", 1, std::nullopt,
        std::map<uint16_t, mcs::ItemComponentData> { { 0, mcs::ItemComponentData { std::string { "TestValue" } } } } };

    // Send a well formed event
    EventMessageHandler(ToServerParams(Event));

    // Send a malformed event
    EventMessageHandler(AddUnsupportedComponent(ToServerParams(Event)));
}