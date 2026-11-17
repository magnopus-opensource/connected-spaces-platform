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
#include "CSP/Systems/SystemsManager.h"

#include "CSP/CSPFoundation.h"
#include "CSP/Common/Systems/Log/LogSystem.h"
#include "CSP/Multiplayer/MultiPlayerConnection.h"
#include "CSP/Multiplayer/OfflineRealtimeEngine.h"
#include "CSP/Multiplayer/OnlineRealtimeEngine.h"
#include "CSP/Systems/Analytics/AnalyticsSystem.h"
#include "CSP/Systems/Assets/AssetSystem.h"
#include "CSP/Systems/Assets/RuntimeMaterialSystem.h"
#include "CSP/Systems/ECommerce/ECommerceSystem.h"
#include "CSP/Systems/EventTicketing/EventTicketingSystem.h"
#include "CSP/Systems/ExternalServices/ExternalServiceProxySystem.h"
#include "CSP/Systems/GraphQL/GraphQLSystem.h"
#include "CSP/Systems/HotspotSequence/HotspotSequenceSystem.h"
#include "CSP/Systems/Maintenance/MaintenanceSystem.h"
#include "CSP/Systems/Multiplayer/MultiplayerSystem.h"
#include "CSP/Systems/Script/ScriptSystem.h"
#include "Multiplayer/NgxScript/NgxCodeComponentRuntime.h"
#include "Multiplayer/NgxScript/NgxScriptSystem.h"
#include "CSP/Systems/Sequence/SequenceSystem.h"
#include "CSP/Systems/Settings/ApplicationSettingsSystem.h"
#include "CSP/Systems/Settings/SettingsSystem.h"
#include "CSP/Systems/Spaces/SpaceSystem.h"
#include "CSP/Systems/Spatial/AnchorSystem.h"
#include "CSP/Systems/Users/UserSystem.h"
#include "ECommerce/ECommerceSystemHelpers.h"
#include "Multiplayer/SignalR/SignalRClient.h"
#include "Multiplayer/SignalR/SignalRConnection.h"
#include "Systems/Conversation/ConversationSystemInternal.h"
#include "Systems/Spatial/PointOfInterestInternalSystem.h"
#include "signalrclient/signalr_value.h"

#ifdef CSP_WASM
#include "Common/Web/EmscriptenWebClient/EmscriptenWebClient.h"
#else
#include "Common/Web/POCOWebClient/POCOWebClient.h"
#endif

namespace csp::systems
{

SystemsManager* SystemsManager::Instance = nullptr;

SystemsManager& SystemsManager::Get()
{
    assert(SystemsManager::Instance && "Please call csp::CSPFoundation::Initialize() before calling csp::services::GetSystemsManager().");

    return *SystemsManager::Instance;
}

UserSystem* SystemsManager::GetUserSystem() { return UserSystem; }

SpaceSystem* SystemsManager::GetSpaceSystem() { return SpaceSystem; }

AssetSystem* SystemsManager::GetAssetSystem() { return AssetSystem; }

RuntimeMaterialSystem* SystemsManager::GetRuntimeMaterialSystem() { return RuntimeMaterialSystem; }

ScriptSystem* SystemsManager::GetScriptSystem() { return ScriptSystem; }

PointOfInterestSystem* SystemsManager::GetPointOfInterestSystem() { return PointOfInterestSystem; }

AnchorSystem* SystemsManager::GetAnchorSystem() { return AnchorSystem; }

csp::common::LogSystem* SystemsManager::GetLogSystem() { return LogSystem; }

ApplicationSettingsSystem* SystemsManager::GetApplicationSettingsSystem() { return ApplicationSettingsSystem; }

SettingsSystem* SystemsManager::GetSettingsSystem() { return SettingsSystem; }

GraphQLSystem* SystemsManager::GetGraphQLSystem() { return GraphQLSystem; }

MaintenanceSystem* SystemsManager::GetMaintenanceSystem() { return MaintenanceSystem; }

EventTicketingSystem* SystemsManager::GetEventTicketingSystem() { return EventTicketingSystem; }

ECommerceSystem* SystemsManager::GetECommerceSystem() { return ECommerceSystem; }

SequenceSystem* SystemsManager::GetSequenceSystem() { return SequenceSystem; }

HotspotSequenceSystem* SystemsManager::GetHotspotSequenceSystem() { return HotspotSequenceSystem; }

AnalyticsSystem* SystemsManager::GetAnalyticsSystem() { return AnalyticsSystem; }

ExternalServiceProxySystem* SystemsManager::GetExternalServicesProxySystem() { return ExternalServiceProxySystem; }

MultiplayerSystem* SystemsManager::GetMultiplayerSystem() { return MultiplayerSystem; }

csp::multiplayer::MultiplayerConnection* SystemsManager::GetMultiplayerConnection() { return MultiplayerConnection; }

csp::multiplayer::NetworkEventBus* SystemsManager::GetEventBus() { return &MultiplayerConnection->GetEventBus(); }

NgxScriptSystem* SystemsManager::GetNgxScriptSystem() { return NgxScriptSystem; }

NgxCodeComponentRuntime* SystemsManager::GetNgxCodeComponentRuntime() { return NgxCodeComponentRuntime; }

csp::multiplayer::OnlineRealtimeEngine* SystemsManager::MakeOnlineRealtimeEngine()
{
    return new csp::multiplayer::OnlineRealtimeEngine { *GetMultiplayerConnection(), *GetLogSystem(), *GetEventBus(), *GetScriptSystem() };
}

csp::multiplayer::OfflineRealtimeEngine* SystemsManager::MakeOfflineRealtimeEngine()
{
    return new csp::multiplayer::OfflineRealtimeEngine { *GetLogSystem(), *GetScriptSystem() };
}

csp::common::IRealtimeEngine* SystemsManager::MakeRealtimeEngine(csp::common::RealtimeEngineType RealtimeEngineType)
{
    switch (RealtimeEngineType)
    {
    case RealtimeEngineType::Online:
        return MakeOnlineRealtimeEngine();
    case RealtimeEngineType::Offline:
        return MakeOfflineRealtimeEngine();
    default:
        throw std::runtime_error("Unknown Realtime Engine Type");
    }
}

void SystemsManager::__SetWAFBypass(const csp::common::Optional<csp::common::String>& Value)
{
    if (WebClient == nullptr)
    {
        throw std::logic_error("SystemsManager must be initialized before setting WAF bypass.");
    }

    WebClient->SetDefaultHeader("X-WAF-Bypass", Value.HasValue() ? std::make_optional(std::string { Value->c_str() }) : std::nullopt);
}

SystemsManager::SystemsManager()
    : WebClient(nullptr)
    , MultiplayerConnection(nullptr)
    , UserSystem(nullptr)
    , SpaceSystem(nullptr)
    , AssetSystem(nullptr)
    , RuntimeMaterialSystem(nullptr)
    , NgxScriptSystem(nullptr)
    , NgxCodeComponentRuntime(nullptr)
    , ScriptSystem(nullptr)
    , PointOfInterestSystem(nullptr)
    , AnchorSystem(nullptr)
    , LogSystem(nullptr)
    , ApplicationSettingsSystem(nullptr)
    , SettingsSystem(nullptr)
    , GraphQLSystem(nullptr)
    , MaintenanceSystem(nullptr)
    , EventTicketingSystem(nullptr)
    , ECommerceSystem(nullptr)
    , SequenceSystem(nullptr)
    , HotspotSequenceSystem(nullptr)
    , ConversationSystem(nullptr)
    , AnalyticsSystem(nullptr)
    , ExternalServiceProxySystem(nullptr)
    , MultiplayerSystem(nullptr)
{
}

SystemsManager::~SystemsManager() { DestroySystems(); }

ConversationSystemInternal* SystemsManager::GetConversationSystem() { return ConversationSystem; }

void SystemsManager::CreateSystems(const csp::EndpointURIs& Endpoints, const csp::common::String& ClientUserAgent,
    csp::multiplayer::ISignalRConnection* SignalRInject, csp::web::WebClient* WebClientInject)
{
    // Create Log system first, so we can log any startup issues in other systems
    LogSystem = new csp::common::LogSystem();

    if (WebClientInject)
    {
        WebClient = WebClientInject;
    }
    else
    {
#ifdef CSP_WASM
        WebClient = new csp::web::EmscriptenWebClient(LogSystem);
#else
        WebClient = new csp::web::POCOWebClient(LogSystem);
#endif
    }

    // Every request sends the client user agent (e.g. for backend logging and analytics). Not all browsers allow overriding
    // `User-Agent`, hence the custom header, which despite its name has nothing to do with `assets`.
    WebClient->SetDefaultHeader("X-AssetPlatform", ClientUserAgent.c_str());

    // Emergency Fix: We have a circular dependency issue here due to SignalR requiring the AuthContext for construction. To get around this
    // we pass nullptr for the NetworkEventBus and then set it after it has been constructed below.
    UserSystem = new csp::systems::UserSystem(WebClient, Endpoints.UserService, Endpoints.MultiplayerConnection.GetURI(), nullptr, *LogSystem);

    WebClient->SetAuthContext(UserSystem->GetAuthContext());

    ScriptSystem = new csp::systems::ScriptSystem();
    ScriptSystem->Initialise();

    // At the moment, the inject is for mocking behaviour. In the future this will probably not even be instantiated here at all.
    auto* SignalRConnection = (SignalRInject == nullptr)
        ? csp::multiplayer::MultiplayerConnection::MakeSignalRConnection(Endpoints.MultiplayerConnection.GetURI(), UserSystem->GetAuthContext())
        : SignalRInject;

    MultiplayerConnection = new csp::multiplayer::MultiplayerConnection(*LogSystem, *SignalRConnection);

    // Set the NetworkEventBus now that it has been initialized.
    UserSystem->SetNetworkEventBus(MultiplayerConnection->GetEventBus());

    // SystemBase inheritors

    SpaceSystem = new csp::systems::SpaceSystem(
        WebClient, Endpoints.UserService, Endpoints.AggregationService, MultiplayerConnection->GetEventBus(), UserSystem, *LogSystem);
    RuntimeMaterialSystem = new csp::systems::RuntimeMaterialSystem(*LogSystem);
    AssetSystem = new csp::systems::AssetSystem(
        WebClient, Endpoints.PrototypeService, MultiplayerConnection->GetEventBus(), UserSystem->GetAuthContext(), *LogSystem);
    AnchorSystem = new csp::systems::AnchorSystem(WebClient, Endpoints.SpatialDataService, *LogSystem);
    PointOfInterestSystem = new csp::systems::PointOfInterestInternalSystem(WebClient, Endpoints.SpatialDataService, *LogSystem);
    ApplicationSettingsSystem = new csp::systems::ApplicationSettingsSystem(WebClient, Endpoints.UserService, *LogSystem);
    SettingsSystem = new csp::systems::SettingsSystem(WebClient, Endpoints.UserService, *LogSystem);
    GraphQLSystem = new csp::systems::GraphQLSystem(WebClient, Endpoints.AggregationService, *LogSystem);
    MaintenanceSystem = new csp::systems::MaintenanceSystem(WebClient, Endpoints.AggregationService, *LogSystem);
    EventTicketingSystem = new csp::systems::EventTicketingSystem(WebClient, Endpoints.AggregationService, *LogSystem);
    ECommerceSystem = new csp::systems::ECommerceSystem(WebClient, Endpoints.AggregationService, *LogSystem);
    SequenceSystem = new csp::systems::SequenceSystem(WebClient, Endpoints.AggregationService, MultiplayerConnection->GetEventBus(), *LogSystem);
    HotspotSequenceSystem = new csp::systems::HotspotSequenceSystem(SequenceSystem, SpaceSystem, MultiplayerConnection->GetEventBus(), *LogSystem);
    ConversationSystem
        = new csp::systems::ConversationSystemInternal(AssetSystem, SpaceSystem, UserSystem, MultiplayerConnection->GetEventBus(), *LogSystem);
    AnalyticsSystem
        = new csp::systems::AnalyticsSystem(WebClient, Endpoints.UserService, &(csp::CSPFoundation::GetClientUserAgentInfo()), *LogSystem);
    ExternalServiceProxySystem = new csp::systems::ExternalServiceProxySystem(WebClient, Endpoints.AggregationService, *LogSystem);
    MultiplayerSystem = new csp::systems::MultiplayerSystem(WebClient, Endpoints.MultiplayerService, *SpaceSystem, *LogSystem);
    NgxScriptSystem = new csp::systems::NgxScriptSystem(*LogSystem);
    NgxCodeComponentRuntime = new csp::systems::NgxCodeComponentRuntime(*LogSystem, *NgxScriptSystem);
    LogSystem->LogMsg(csp::common::LogLevel::Log, "SystemsManager Trace: NgxScriptSystem created.");
    LogSystem->LogMsg(csp::common::LogLevel::Log, "SystemsManager Trace: NgxCodeComponentRuntime created.");
    SpaceSystem->SetMultiplayerSystem(*MultiplayerSystem);
}

void SystemsManager::DestroySystems()
{
    // Systems must be shut down in reverse order to CreateSystems() to ensure that any
    // dependencies continue to exist until each system is successfully shut down.
    delete ExternalServiceProxySystem;
    delete AnalyticsSystem;
    delete ConversationSystem;
    delete HotspotSequenceSystem;
    delete SequenceSystem;
    delete ECommerceSystem;
    delete EventTicketingSystem;
    delete MaintenanceSystem;
    delete GraphQLSystem;
    delete SettingsSystem;
    delete ApplicationSettingsSystem;
    delete PointOfInterestSystem;
    delete AnchorSystem;
    if (LogSystem != nullptr)
    {
        LogSystem->LogMsg(csp::common::LogLevel::Log, "SystemsManager Trace: Destroying NgxCodeComponentRuntime.");
    }
    delete NgxCodeComponentRuntime;
    if (LogSystem != nullptr)
    {
        LogSystem->LogMsg(csp::common::LogLevel::Log, "SystemsManager Trace: Destroying NgxScriptSystem.");
    }
    delete NgxScriptSystem;
    delete RuntimeMaterialSystem;
    delete AssetSystem;
    delete SpaceSystem;
    delete UserSystem;
    delete MultiplayerConnection; // Also deletes NetworkEventBus
    delete ScriptSystem;
    delete MultiplayerSystem;
    delete WebClient;
    delete LogSystem;
}

void SystemsManager::Instantiate(const csp::EndpointURIs& Endpoints, const csp::common::String& ClientUserAgent,
    csp::multiplayer::ISignalRConnection* SignalRInject, csp::web::WebClient* WebClientInject)
{
    Instance = new SystemsManager();
    Instance->CreateSystems(Endpoints, ClientUserAgent, SignalRInject, WebClientInject);
}

void SystemsManager::Destroy()
{
    assert(Instance && "Please call csp::CSPFoundation::Initialize() before calling csp::CSPFoundation::Shutdown().");
    delete (Instance);
    Instance = nullptr;
}

} // namespace csp::systems
