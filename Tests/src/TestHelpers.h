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
#pragma once

#include "Awaitable.h"
#include "CSP/CSPFoundation.h"
#include "CSP/Common/Interfaces/IAuthContext.h"
#include "CSP/Multiplayer/OnlineRealtimeEngine.h"
#include "CSP/Systems/SystemsManager.h"
#include "CSP/Systems/WebService.h"
#include "PublicTestBase.h"

#include <chrono>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <functional>
#include <future>
#include <gtest/gtest.h>
#include <iostream>
#include <random>
#include <thread>

using namespace std::chrono_literals;

inline const char* TESTS_CLIENT_SKU = "CPPTest";

// https://bitbucket.org/CadActive/workspace/snippets/GrBakB/macro-to-enable-namespaces-in-google-test

// A copy of GTEST_TEST_CLASS_NAME_, but with handling for namespace name.

#define NAMESPACE_GTEST_TEST_CLASS_NAME_(namespace_name, test_case_name, test_name) namespace_name##_##test_case_name##_##test_name##_Test

// A copy of GTEST_TEST_, but with handling for namespace name.

#define NAMESPACE_GTEST_TEST_(namespace_name, test_case_name, test_name, parent_class, parent_id)                                                    \
    class NAMESPACE_GTEST_TEST_CLASS_NAME_(namespace_name, test_case_name, test_name)                                                                \
        : public parent_class                                                                                                                        \
    {                                                                                                                                                \
    public:                                                                                                                                          \
        NAMESPACE_GTEST_TEST_CLASS_NAME_(namespace_name, test_case_name, test_name)() { }                                                            \
                                                                                                                                                     \
    private:                                                                                                                                         \
        virtual void TestBody();                                                                                                                     \
        static ::testing::TestInfo* const test_info_ GTEST_ATTRIBUTE_UNUSED_;                                                                        \
        GTEST_DISALLOW_COPY_AND_ASSIGN_(NAMESPACE_GTEST_TEST_CLASS_NAME_(namespace_name, test_case_name, test_name));                                \
    };                                                                                                                                               \
                                                                                                                                                     \
    ::testing::TestInfo* const NAMESPACE_GTEST_TEST_CLASS_NAME_(namespace_name, test_case_name, test_name)::test_info_                               \
        = ::testing::internal::MakeAndRegisterTestInfo(#namespace_name "." #test_case_name, #test_name, NULL,                                        \
            NULL, /* <-- Defines the test as "Namespace.Classname" */                                                                                \
            ::testing::internal::CodeLocation(__FILE__, __LINE__), (parent_id), parent_class::SetUpTestCase, parent_class::TearDownTestCase,         \
            new ::testing::internal::TestFactoryImpl<NAMESPACE_GTEST_TEST_CLASS_NAME_(namespace_name, test_case_name, test_name)>);                  \
    void NAMESPACE_GTEST_TEST_CLASS_NAME_(namespace_name, test_case_name, test_name)::TestBody()

// Custom macro for our unit tests so that we can declare the namespace needed in Visual Studio 2019 Test Explorer

#define CSP_PUBLIC_TEST(namespace_name, test_case_name, test_name)                                                                                   \
    NAMESPACE_GTEST_TEST_(namespace_name, test_case_name, test_name, ::PublicTestBase, ::testing::internal::GetTypeId<::PublicTestBase>())

#define CSP_PUBLIC_TEST_WITH_MOCKS(namespace_name, test_case_name, test_name)                                                                        \
    NAMESPACE_GTEST_TEST_(                                                                                                                           \
        namespace_name, test_case_name, test_name, ::PublicTestBaseWithMocks, ::testing::internal::GetTypeId<::PublicTestBaseWithMocks>())

#define CSP_INTERNAL_TEST(namespace_name, test_case_name, test_name)                                                                                 \
    NAMESPACE_GTEST_TEST_(namespace_name, test_case_name, test_name, ::testing::Test, ::testing::internal::GetTestTypeId())

/// Wait for a response from an aync event with a timeout
class ResponseWaiter
{
public:
    /// @brief Wait for an event to occur
    /// @param IsDone Functional (function or lambda) that return true when an event occurs
    /// @param TimeOutInSeconds Maximum time to wait in Seconds
    /// @param SleepTimeMs (Optional) Millseconds to sleep for while waiting (default 100 ms)
    /// @return True if event occured or False if timeout period expired
    static bool WaitFor(std::function<bool(void)> IsDone, const std::chrono::seconds& TimeOutInSeconds,
        const std::chrono::milliseconds SleepTimeMs = std::chrono::milliseconds(100))
    {
        using clock = std::chrono::system_clock;

        auto Start = clock::now();
        clock::duration Elapsed = clock::now() - Start;

        const std::chrono::duration TimeOut = TimeOutInSeconds;

        while (!IsDone() && (Elapsed < TimeOut))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(SleepTimeMs));
            Elapsed = clock::now() - Start;
        }

        // Returns True if done event occured or False if we timeout
        return IsDone();
    }
};

template <class ResultType> class ServiceResponseReceiver : public ResponseWaiter
{
public:
    ServiceResponseReceiver(csp::systems::EResultCode InExpectedResult = csp::systems::EResultCode::Success)
        : ExpectedResult(InExpectedResult)
        , ResponseReceived(false)
    {
    }

    void OnResult(const ResultType& InResult)
    {
        if (InResult.GetResultCode() == csp::systems::EResultCode::InProgress)
            return;

        EXPECT_TRUE(InResult.GetResultCode() == ExpectedResult);
        ResponseReceived = true;
    }

    bool WaitForResult()
    {
        return WaitFor([this] { return IsResponseReceived(); }, std::chrono::seconds(20));
    }

    bool IsResponseReceived() const { return ResponseReceived; }

private:
    csp::systems::EResultCode ExpectedResult;
    std::atomic<bool> ResponseReceived;
};

class TestAuthContext : public csp::common::IAuthContext
{
public:
    const csp::common::LoginState& GetLoginState() const override { return State; }
    void RefreshToken(std::function<void(bool)> Success) override { Success(true); }

private:
    csp::common::LoginState State;
};

inline void PrintProgress(float Progress)
{
    unsigned int ProgressPercent = (unsigned int)(Progress + 0.5f);

    const auto ProgressString = fmt::format("Progress={}%\n", ProgressPercent);

    for (size_t i = 0; i < ProgressString.size(); ++i)
        std::cerr << "\b";

    std::cerr << ProgressString;
}

inline void SetRandSeed() { std::srand(static_cast<unsigned int>(std::time(nullptr))); }

inline double RandomUniformDouble()
{
    std::uniform_real_distribution<double> UniformDouble;

    // Seed using the current time.
    std::mt19937_64 Rand;
    auto CurrentTime = std::chrono::high_resolution_clock::now();
    auto CurrentNanoseconds = std::chrono::time_point_cast<std::chrono::nanoseconds>(CurrentTime);
    Rand.seed(CurrentNanoseconds.time_since_epoch().count());
    return UniformDouble(Rand);
}

inline double RandomRangeDouble(double Min, double Max)
{
    const double RandomUniform = RandomUniformDouble();
    const double Range = Max - Min;

    return (RandomUniform * Range) + Min;
}

// This function creates a unique string by randomly selecting a values from a epoch time stamp and random values from a string
std::string GetUniqueString();

// Returns "<Prefix>-<unique string>", for naming resources created during a test so they don't collide with existing ones
inline csp::common::String MakeUniqueName(const char* Prefix) { return fmt::format("{}-{}", Prefix, GetUniqueString()).c_str(); }

inline void LogFatal(std::string Message)
{
    std::cerr << "[ ERROR    ] " << Message << std::endl;
    exit(1);
}

inline const csp::ClientUserAgent& GetDefaultClientUserAgentInfo()
{
    static csp::ClientUserAgent ClientHeaderInfo;
    ClientHeaderInfo.CSPVersion = csp::CSPFoundation::GetVersion();
    ClientHeaderInfo.ClientOS = "CPPTestsOS";
    ClientHeaderInfo.ClientSKU = TESTS_CLIENT_SKU;
    ClientHeaderInfo.ClientVersion = csp::CSPFoundation::GetVersion();
    ClientHeaderInfo.ClientEnvironment = "ODev";
    ClientHeaderInfo.CHSEnvironment = "oDev";
    return ClientHeaderInfo;
}

inline csp::common::Optional<csp::common::String> GetWAFBypassEnv()
{
    const auto WAFBypassEnv = std::getenv("MCS_X_WAF_BYPASS");
    return (WAFBypassEnv != nullptr) ? csp::common::Optional<csp::common::String> { WAFBypassEnv } : nullptr;
}

inline void InitialiseFoundationWithUserAgentInfo(
    const csp::common::String& EndpointRootURI, SignalRConnectionMock* SignalRMock = nullptr, csp::web::WebClient* WebClient = nullptr)
{
    csp::CSPFoundation::InitialiseWithInject(EndpointRootURI, "OKO_TESTS", GetDefaultClientUserAgentInfo(), SignalRMock, WebClient, nullptr);
    csp::systems::SystemsManager::Get().__SetWAFBypass(GetWAFBypassEnv());
}

inline void InitialiseFoundationWithUserAgentInfoAndFeatureFlags(const csp::common::String& EndpointRootURI,
    const csp::common::Optional<csp::common::Array<csp::FeatureFlag>>& FeatureFlags, SignalRConnectionMock* SignalRMock = nullptr,
    csp::web::WebClient* WebClient = nullptr)
{
    csp::CSPFoundation::InitialiseWithInject(EndpointRootURI, "OKO_TESTS", GetDefaultClientUserAgentInfo(), SignalRMock, WebClient, FeatureFlags);
    csp::systems::SystemsManager::Get().__SetWAFBypass(GetWAFBypassEnv());
}

inline void WaitForCallback(bool& CallbackCalled, int MaxTextTimeSeconds = 20)
{
    // Wait for message
    auto Start = std::chrono::steady_clock::now();
    auto Current = std::chrono::steady_clock::now();
    int64_t TestTime = 0;

    while (CallbackCalled == false && TestTime < MaxTextTimeSeconds)
    {
        std::this_thread::sleep_for(50ms);

        Current = std::chrono::steady_clock::now();
        TestTime = std::chrono::duration_cast<std::chrono::seconds>(Current - Start).count();
    }

    if (CallbackCalled == false)
    {
        printf("Test timed out - Callback wasn't called\n");
    }
}

template <typename T> inline bool WaitForFuture(const std::future<T>& Future, int MaxWaitTimeSeconds = 20)
{
    auto Status = Future.wait_for(std::chrono::seconds(MaxWaitTimeSeconds));
    return Status == std::future_status::ready;
}

inline void ProcessPendingIfOnline(csp::common::IRealtimeEngine& RealtimeEngine)
{
    if (RealtimeEngine.GetRealtimeEngineType() == csp::common::RealtimeEngineType::Online)
    {
        static_cast<csp::multiplayer::OnlineRealtimeEngine&>(RealtimeEngine).ProcessPendingEntityOperations();
    }
}

inline void WaitForCallbackWithUpdate(bool& CallbackCalled, csp::common::IRealtimeEngine* EntitySystem, int MaxTextTimeSeconds = 20)
{
    // Wait for message
    auto Start = std::chrono::steady_clock::now();
    auto Current = std::chrono::steady_clock::now();
    int64_t TestTime = 0;

    // Call at least once
    ProcessPendingIfOnline(*EntitySystem);

    while (CallbackCalled == false && TestTime < MaxTextTimeSeconds)
    {
        ProcessPendingIfOnline(*EntitySystem);

        std::this_thread::sleep_for(50ms);

        Current = std::chrono::steady_clock::now();
        TestTime = std::chrono::duration_cast<std::chrono::seconds>(Current - Start).count();
    }

    if (CallbackCalled == false)
    {
        printf("Test timed out - Callback wasn't called\n");
    }
}

inline csp::multiplayer::SpaceEntity* CreateTestObject(csp::common::IRealtimeEngine* EntitySystem, csp::common::String Name = "Object")
{
    csp::multiplayer::SpaceTransform ObjectTransform { csp::common::Vector3::Zero(), csp::common::Vector4::Zero(), csp::common::Vector3::One() };
    auto [CreatedObject] = AWAIT(EntitySystem, CreateEntity, Name, ObjectTransform, csp::common::Optional<uint64_t> { });
    EXPECT_TRUE(CreatedObject != nullptr);
    return CreatedObject;
}

inline csp::common::String ToString(const std::filesystem::path& Path)
{
    const auto Utf8 = Path.u8string();
    return csp::common::String(reinterpret_cast<const char*>(Utf8.c_str()));
}

inline std::optional<std::vector<unsigned char>> OpenFile(const std::string& FilePath)
{
    auto AbsoluteFilePath = std::filesystem::absolute(FilePath);
    if (!std::filesystem::exists(AbsoluteFilePath))
    {
        return std::nullopt;
    }

    const auto FileSize = std::filesystem::file_size(AbsoluteFilePath);

    std::ifstream File(AbsoluteFilePath, std::ios::binary);
    if (!File)
    {
        return std::nullopt;
    }

    if (!std::filesystem::is_regular_file(AbsoluteFilePath))
    {
        return std::nullopt;
    }

    std::vector<unsigned char> FileData(static_cast<size_t>(FileSize));

    if (!File.read(reinterpret_cast<char*>(FileData.data()), static_cast<std::streamsize>(FileData.size())))
    {
        return std::nullopt;
    }

    return FileData;
}

namespace signalr
{
class value;
}

namespace csp::multiplayer::mcs
{
class ObjectMessage;
class ObjectPatch;
class EventMessage;
}

// Convert to SignalR value using the serialize , so we can call OnObjectMessage/OnObjectPatch/OnEventMessage directly in tests.
signalr::value ToServerParams(const csp::multiplayer::mcs::ObjectMessage& Message);
signalr::value ToServerParams(const csp::multiplayer::mcs::ObjectPatch& Patch);
signalr::value ToServerParams(const csp::multiplayer::mcs::EventMessage& Event);

// Add an unsupported component to the above ServerParam signalR value, so we can test failures.
signalr::value AddUnsupportedComponent(const signalr::value& ServerParams);
