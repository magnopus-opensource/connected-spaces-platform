/*
 * Copyright 2026 Magnopus LLC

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

#include "TestHelpers.h"

#include "Multiplayer/MCS/MCSTypes.h"
#include "Multiplayer/SignalRSerializer.h"
#include "sole.hpp"

#include <cstdint>

std::string GetUniqueString()
{
    const auto uuid = sole::uuid4();
    return uuid.str();
}

namespace
{
template <typename Message> signalr::value ToServerParamsInternal(const Message& InMessage)
{
    csp::multiplayer::SignalRSerializer Serializer;
    Serializer.WriteValue(std::vector<Message> { InMessage });
    return Serializer.Get();
}
}

signalr::value ToServerParams(const csp::multiplayer::mcs::ObjectMessage& Message) { return ToServerParamsInternal(Message); }

signalr::value ToServerParams(const csp::multiplayer::mcs::ObjectPatch& Patch) { return ToServerParamsInternal(Patch); }

signalr::value ToServerParams(const csp::multiplayer::mcs::EventMessage& Event) { return ToServerParamsInternal(Event); }

namespace
{

// The largest possible type ID. MCS numbers its types upwards from 0, so neither MCS nor CSP will ever use this one.
constexpr uint64_t UnsupportedItemComponentDataType = UINT64_MAX;

// ItemComponentData is serialized as [type, [value]].
signalr::value MakeUnsupportedItemComponentData()
{
    return signalr::value { std::vector<signalr::value> {
        signalr::value { UnsupportedItemComponentDataType }, signalr::value { std::vector<signalr::value> { signalr::value { int64_t { 0 } } } } } };
}
}

signalr::value AddUnsupportedComponent(const signalr::value& ServerParams)
{
    std::vector<signalr::value> MessageFields = ServerParams.as_array()[0].as_array();

    // Components are the last field of every MCS message. (ObjectMessage, ObjectPatch, EventMessage)
    std::map<uint64_t, signalr::value> Components = MessageFields.back().as_uint_map();
    const uint64_t NextKey = Components.empty() ? 0 : Components.rbegin()->first + 1;
    // Insert the unsupported component into the next key of the components map
    Components[NextKey] = MakeUnsupportedItemComponentData();

    // Set the components map, now with the now unsupported component, as the last field (ie, components), of the message
    MessageFields.back() = signalr::value { std::move(Components) };

    // All this nesting is because we're mirroring a signalR reciever, which recieves an argument list of unknown length, which is itself wrapped in a
    // signalr::value. I'd like this to be factored to be clearer if we could, but I dunno, is just test code.
    return signalr::value { std::vector<signalr::value> { signalr::value { std::move(MessageFields) } } };
}