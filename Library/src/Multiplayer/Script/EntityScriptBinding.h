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

#include "CSP/Common/Interfaces/IScriptBinding.h"

#include <memory>

namespace csp::common
{
class LogSystem;
class IJSScriptRunner;
class IRealtimeEngine;
}

namespace csp::multiplayer::schema
{
class ComponentSchemaRegistry;
}

namespace csp::multiplayer
{

class EntityScriptBinding : public csp::common::IScriptBinding
{
public:
    EntityScriptBinding(csp::common::IRealtimeEngine* InEntitySystem, csp::common::LogSystem& LogSystem, bool LocalScope = false,
        const schema::ComponentSchemaRegistry* Registry = nullptr);
    ~EntityScriptBinding();


    void Bind(int64_t ContextId, csp::common::IJSScriptRunner& ScriptRunner) override;

    static EntityScriptBinding* BindEntitySystem(csp::common::IRealtimeEngine* InEntitySystem, csp::common::LogSystem& LogSystem,
        csp::common::IJSScriptRunner& ScriptRunner, bool LocalScope = false, const schema::ComponentSchemaRegistry* Registry = nullptr);
    static void RemoveBinding(EntityScriptBinding* InEntityBinding, csp::common::IJSScriptRunner& ScriptRunner);

private:
    class SchemaCacheImpl;
    std::unique_ptr<SchemaCacheImpl> SchemaCache;

    csp::common::IRealtimeEngine* EntitySystem;
    const schema::ComponentSchemaRegistry* SchemaRegistry;
    csp::common::LogSystem& LogSystem;
    bool LocalScope;
};

} // namespace csp::multiplayer
