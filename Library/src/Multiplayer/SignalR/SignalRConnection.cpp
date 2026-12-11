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
#include "SignalRConnection.h"

#include "CSP/Common/Interfaces/IAuthContext.h"
#include "CSP/Common/LoginState.h"
#include "CSP/Common/Systems/Log/LogSystem.h"
#include "Common/LoginStateData.h"
#include "SignalRClient.h"

#ifdef CSP_WASM
#include "Multiplayer/SignalR/EmscriptenSignalRClient/EmscriptenSignalRClient.h"
#else
#include "Multiplayer/SignalR/POCOSignalRClient/POCOSignalRClient.h"
#endif

#include <fmt/format.h>
#include <memory>
#include <signalrclient/signalr_exception.h>

// Needs broken ... it's just for profiling we could probably just remove

#if ENABLE_SIGNALR_LOGGING
#include <iostream>

#if SIGNALR_LOG_TO_DEBUGGER
#define WIN32_LEAN_AND_MEAN
#define VC_EXTRALEAN
#include <debugapi.h>
#include <windows.h>
#endif
#endif

using namespace signalr;

namespace csp::multiplayer
{

#if ENABLE_SIGNALR_LOGGING
class stdout_log_writer : public log_writer
{
public:
    void write(const std::string& entry) override
    {
        std::cerr << entry << std::endl;

#if SIGNALR_LOG_TO_DEBUGGER
        if (IsDebuggerPresent())
        {
            OutputDebugString(entry.c_str());
            OutputDebugString("\n");
        }
#endif
    }
};
#endif

static std::unique_ptr<IWebSocketClient> MakePlatformWebSocketClient([[maybe_unused]] const std::string& MultiplayerUri,
    const csp::common::IAuthContext& AuthContext, [[maybe_unused]] csp::common::LogSystem& LogSystem)
{
    const auto Data = AuthContext.GetLoginState().GetSnapshotThreadSafe();

    // You will notice that the Emscripten webclient doesn't take the Uri into its constructor.
    // This is because it uses the url passed into its Start function, which gets modified by SignalR.
    // This modified version isn't compatible with our POCO implementation, so we need to directly use the MultiplayerUri.
#ifdef CSP_WASM
    return std::make_unique<CSPWebSocketClientEmscripten>(Data->AccessToken.c_str(), Data->DeviceId.c_str());
#else
    return std::make_unique<CSPWebSocketClientPOCO>(MultiplayerUri, Data->AccessToken.c_str(), Data->DeviceId.c_str(), LogSystem);
#endif
}

SignalRConnection::SignalRConnection(const std::string& BaseUri, const uint32_t KeepAliveSeconds, csp::common::IAuthContext& AuthContext,
    csp::common::LogSystem& LogSystem, std::string_view DeviceId)
    : SignalRConnection(BaseUri, KeepAliveSeconds, AuthContext, DeviceId,
          [BaseUri, &AuthContext, &LogSystem]() { return MakePlatformWebSocketClient(BaseUri, AuthContext, LogSystem); })
{
}

SignalRConnection::SignalRConnection(const std::string& BaseUri, const uint32_t KeepAliveSeconds, csp::common::IAuthContext& AuthContext,
    std::string_view DeviceId, WebSocketClientFactory MakeWebSocketClient)
    : config(
          [KeepAliveSeconds, DeviceId]
          {
              auto clientConfig = signalr_client_config();
              clientConfig.set_keepalive_interval(std::chrono::seconds(KeepAliveSeconds));
              clientConfig.set_http_headers({ { "X-DeviceUDID", DeviceId.data() } });
              return clientConfig;
          }())
    , Connection(hub_connection_builder::create(BaseUri)
              .with_config(config)
              .with_http_client_factory([&AuthContext](const signalr_client_config&) { return std::make_shared<CSPHttpClient>(AuthContext); })
              .with_websocket_factory([MakeWebSocketClient = std::move(MakeWebSocketClient)](const signalr_client_config&)
                  { return std::make_unique<CSPWebsocketClient>(MakeWebSocketClient()); })
              .skip_negotiation(true)
              .with_messagepack_hub_protocol()
#if ENABLE_SIGNALR_LOGGING
              .with_logging(std::make_shared<stdout_log_writer>(), trace_level::verbose)
#else
              .with_logging(nullptr, trace_level::error)
#endif
              .build())
    , PendingInvocations(0)
{
}

SignalRConnection::~SignalRConnection() { }

void SignalRConnection::Start(std::function<void(std::exception_ptr)> Callback) { Connection.start(Callback); }

void SignalRConnection::Stop(std::function<void(std::exception_ptr)> Callback)
{
    if (PendingInvocations == 0)
    {
        PendingStopCallback = nullptr;
        Connection.stop(Callback);
    }
    else
    {
        PendingStopCallback = Callback;
    }
}

SignalRConnection::ConnectionState SignalRConnection::GetConnectionState() const { return (ConnectionState)Connection.get_connection_state(); }

std::string SignalRConnection::GetConnectionId() const { return Connection.get_connection_id(); }

void SignalRConnection::SetDisconnected(const std::function<void(std::exception_ptr)>& DisconnectedCallback)
{
    Connection.set_disconnected(DisconnectedCallback);
}

bool SignalRConnection::On(const std::string& EventName, const SignalRConnection::MethodInvokedHandler& Handler, csp::common::LogSystem& LogSystem)
{
    // A bit of a hack, the signalr lib can neither unbind events, nor handle duplicate events being bound
    // This checks if an event has been bound, and dosen't attempt to bind if it has.
    // By doing this, we can move some of the api to be instantiable and not on SystemsManager without having to move the connection with it, (as
    // connection rebinds every time we login as though it's a fresh object ... which it should be!) Non-ideal, but okay.
    try
    {
        Connection.on(EventName, Handler);
        return true;
    }
    catch (const signalr::signalr_exception& exception)
    {
        // If you register an event twice, you'll throw. Very hard to debug if this happens off thread, which it does with re-logging in.
        // Not really an error though, expected behaviour for our flow, just log to help in debugability
        LogSystem.LogMsg(csp::common::LogLevel::Verbose,
            fmt::format("Caught SignalR error, ignoring 'On' registration for {}. : {}", EventName, exception.what()).c_str());
        return false;
    }
}

async::task<std::tuple<signalr::value, std::exception_ptr>> SignalRConnection::Invoke(
    const std::string& MethodName, const signalr::value& Arguments, std::function<void(const signalr::value&, std::exception_ptr)> Callback)
{
    auto InvokeOnCompleteEvent = std::make_shared<async::event_task<std::tuple<signalr::value, std::exception_ptr>>>();
    auto InvokeOnCompleteContinuation = InvokeOnCompleteEvent->get_task();

    std::function<void(const signalr::value&, std::exception_ptr)> InvocationCallback
        = [Callback, this, CompleteContinuation = std::move(InvokeOnCompleteEvent)](const signalr::value& Value, std::exception_ptr ExceptionPtr)
    {
        if (Callback)
        {
            Callback(Value, ExceptionPtr);
        }
        CompleteContinuation->set(std::make_tuple(Value, ExceptionPtr));

        PendingInvocations--;
        if (PendingStopCallback && PendingInvocations == 0)
        {
            Connection.stop(
                [this, ExceptionPtr](auto /*Exception*/)
                {
                    // making a copy of the PendingStopCallback in case the SignalRConnection object gets deleted inside the callback itself
                    auto _PendingStopCallback = PendingStopCallback;
                    PendingStopCallback = nullptr;

                    _PendingStopCallback(ExceptionPtr);
                });
        }
    };

    PendingInvocations++;
    Connection.invoke(MethodName, Arguments, InvocationCallback);
    return InvokeOnCompleteContinuation;
}

void SignalRConnection::Send(const std::string& MethodName, const signalr::value& Arguments, std::function<void(std::exception_ptr)> Callback)
{
    Connection.send(MethodName, Arguments, Callback);
}

const std::map<std::string, std::string>& SignalRConnection::HTTPHeaders() const { return config.get_http_headers(); }

} // namespace csp::multiplayer
