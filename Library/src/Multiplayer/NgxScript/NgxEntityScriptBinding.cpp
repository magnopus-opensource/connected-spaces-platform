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
#include "Multiplayer/NgxScript/NgxEntityScriptBinding.h"

#include "CSP/CSPFoundation.h"
#include "CSP/Common/Interfaces/IJSScriptRunner.h"
#include "CSP/Common/Interfaces/IRealtimeEngine.h"
#include "CSP/Systems/SystemsManager.h"

#include "fmt/format.h"
#include "CSP/Common/Vector.h"
#include "CSP/Multiplayer/ComponentBase.h"
#include "CSP/Multiplayer/OnlineRealtimeEngine.h"
#include "CSP/Multiplayer/SpaceEntity.h"
#include "Multiplayer/Script/EntityScriptBinding.h"
#include "Multiplayer/Script/EntityScriptInterface.h"
#include "Multiplayer/Script/ScriptHelpers.h"
#include "quickjspp.hpp"

namespace
{
class ScopedEntityUpdateLock
{
public:
    explicit ScopedEntityUpdateLock(csp::common::IRealtimeEngine& InEntitySystem)
        : EntitySystem(InEntitySystem)
    {
        EntitySystem.LockEntityUpdate();
    }

    ~ScopedEntityUpdateLock() { EntitySystem.UnlockEntityUpdate(); }

private:
    csp::common::IRealtimeEngine& EntitySystem;
};

class SingleContextScriptRunner final : public csp::common::IJSScriptRunner
{
public:
    SingleContextScriptRunner(qjs::Context* InContext, qjs::Context::Module* InModule)
        : Context(InContext)
        , Module(InModule)
    {
    }

    void* GetContext(int64_t) override { return Context; }
    void* GetModule(int64_t, const csp::common::String&) override { return Module; }

private:
    qjs::Context* Context;
    qjs::Context::Module* Module;
};
} // namespace

namespace csp::multiplayer
{

NgxEntityScriptBinding::NgxEntityScriptBinding(csp::common::IRealtimeEngine* InEntitySystem, csp::common::LogSystem& InLogSystem, bool LocalScope,
    const schema::ComponentSchemaRegistry* Registry)
    : EntitySystem(InEntitySystem)
    , LegacyBinding(std::make_unique<EntityScriptBinding>(InEntitySystem, InLogSystem, LocalScope, Registry))
{
}

NgxEntityScriptBinding::~NgxEntityScriptBinding() = default;

void NgxEntityScriptBinding::Bind(int64_t ContextId, csp::common::IJSScriptRunner& ScriptRunner)
{
    auto* Context = static_cast<qjs::Context*>(ScriptRunner.GetContext(ContextId));
    if (Context == nullptr)
    {
        return;
    }
    BindToContext(*Context, ContextId);
}

void NgxEntityScriptBinding::BindToContext(qjs::Context& Context, int64_t ContextId)
{
    if (EntitySystem == nullptr)
    {
        return;
    }

    // Reuse legacy binding registration for Entity / EntitySystem APIs in this context.
    auto& LegacyModule = Context.addModule(csp::systems::SCRIPT_NAMESPACE);
    SingleContextScriptRunner ScriptRunnerBridge(&Context, &LegacyModule);
    LegacyBinding->Bind(ContextId, ScriptRunnerBridge);

    const bool bHasBoundThisEntity = (ContextId != 0) && (EntitySystem->FindSpaceEntityById(static_cast<uint64_t>(ContextId)) != nullptr);
    if (!bHasBoundThisEntity)
    {
        Context.eval("globalThis.ThisEntity = null;", "<ngx-entity-script-binding-reset-this-entity>", JS_EVAL_TYPE_GLOBAL);
    }

    Context.global()["__ngxGetEntityIsLocal"] = [entitySystem = EntitySystem](int64_t EntityId) -> bool
    {
        auto* Entity = entitySystem->FindSpaceEntityById(static_cast<uint64_t>(EntityId));
        return Entity != nullptr && Entity->IsLocal();
    };

    Context.global()["__ngxSetEntityIsLocal"] = [entitySystem = EntitySystem](int64_t EntityId, bool InIsLocal) -> bool
    {
        auto* Entity = entitySystem->FindSpaceEntityById(static_cast<uint64_t>(EntityId));
        if (Entity == nullptr)
        {
            return false;
        }

        Entity->SetLocal(InIsLocal);
        return true;
    };

    Context.global()["__ngxFireEntityEvent"] = [entitySystem = EntitySystem](int64_t EntityId, const std::string& EventName, qjs::Value Payload)
    {
        auto* Entity = entitySystem->FindSpaceEntityById(static_cast<uint64_t>(EntityId));
        if (Entity == nullptr)
        {
            auto* LogSystem = csp::systems::SystemsManager::Get().GetLogSystem();
            LogSystem->LogMsg(csp::common::LogLevel::Error,
                fmt::format("NgxScript: __ngxFireEntityEvent('{}') — entity {} not found in entity system.",
                    EventName, EntityId).c_str());
            return;
        }
        Entity->GetScriptInterface()->Fire(EventName, std::move(Payload));
    };

    Context.global()["__ngxCreateLocalEntity"] = [entitySystem = EntitySystem](const std::string& Name) -> EntityScriptInterface*
    {
        if (entitySystem == nullptr || entitySystem->GetRealtimeEngineType() != csp::common::RealtimeEngineType::Online)
        {
            return nullptr;
        }
        auto* OnlineEngine = static_cast<csp::multiplayer::OnlineRealtimeEngine*>(entitySystem);

        const csp::multiplayer::SpaceTransform DefaultTransform
            = { csp::common::Vector3::Zero(), csp::common::Vector4::Identity(), csp::common::Vector3::One() };

        SpaceEntity* CreatedEntity = nullptr;
        OnlineEngine->CreateLocalEntity(
            Name.c_str(), DefaultTransform, csp::common::Optional<uint64_t> {}, [&CreatedEntity](SpaceEntity* Entity) { CreatedEntity = Entity; });

        if (CreatedEntity == nullptr)
        {
            return nullptr;
        }

        auto* ScriptInterface = CreatedEntity->GetScriptInterface();
        if (ScriptInterface != nullptr)
        {
            ScriptInterface->SetLocalScope(true);
        }

        return ScriptInterface;
    };

    Context.global()["__ngxDestroyLocalEntity"] = [entitySystem = EntitySystem](int64_t EntityId) -> bool
    {
        if (entitySystem == nullptr)
        {
            return false;
        }

        auto* Entity = entitySystem->FindSpaceEntityById(static_cast<uint64_t>(EntityId));
        if (Entity == nullptr || !Entity->IsLocal())
        {
            return false;
        }

        bool bDestroyed = false;
        Entity->Destroy([&bDestroyed](bool bSuccess) { bDestroyed = bSuccess; });
        return bDestroyed;
    };

    // Resolve and invoke the player-controller host entirely in native code.
    // The previous JS implementation walked entity/component wrapper arrays
    // with Array.find(), crossing JS <-> WASM for every tag/property lookup.
    // That nested bridge chain could exceed V8's WASM frame budget when an
    // NGX script invoked ThePlayerController while entering Play mode.
    Context.global()["__ngxInvokePlayerControllerAction"]
        = [entitySystem = EntitySystem](const std::string& ActionId, const std::string& ActionParams) -> bool
    {
        if (entitySystem == nullptr)
        {
            return false;
        }

        csp::multiplayer::ComponentBase* HostComponent = nullptr;
        {
            ScopedEntityUpdateLock EntityLock(*entitySystem);

            for (size_t EntityIndex = 0; EntityIndex < entitySystem->GetNumEntities() && HostComponent == nullptr; ++EntityIndex)
            {
                auto* Entity = entitySystem->GetEntityByIndex(EntityIndex);
                if (Entity == nullptr || !Entity->HasTag("player-controller-config"))
                {
                    continue;
                }

                const auto* Components = Entity->GetComponents();
                const std::unique_ptr<const csp::common::Array<uint16_t>> ComponentIds(Components->Keys());
                for (size_t ComponentIndex = 0; ComponentIndex < ComponentIds->Size(); ++ComponentIndex)
                {
                    auto* Component = Entity->GetComponent((*ComponentIds)[ComponentIndex]);
                    if (Component != nullptr && Component->GetComponentType() == csp::multiplayer::ComponentType::Code)
                    {
                        HostComponent = Component;
                        break;
                    }
                }
            }
        }

        if (HostComponent == nullptr)
        {
            return false;
        }

        HostComponent->InvokeAction(ActionId.c_str(), ActionParams.c_str());
        return true;
    };

    constexpr const char* NgxCompatibilityPatch = R"JS(

function __ngxInvokePlayerControllerAction(actionId, params) {
  return typeof globalThis.__ngxInvokePlayerControllerAction === "function" &&
    globalThis.__ngxInvokePlayerControllerAction(actionId, JSON.stringify(params));
}

if (typeof globalThis.__cspPlayerController === "undefined" || globalThis.__cspPlayerController === null) {
  globalThis.__cspPlayerController = {};
}

globalThis.__cspPlayerController.moveCharacter = (x, y, z, jump = false, isFlying = false) => {
  return __ngxInvokePlayerControllerAction(
    "moveCharacter",
    { x: Number(x), y: Number(y), z: Number(z), jump: !!jump, isFlying: !!isFlying }
  );
};

globalThis.__cspPlayerController.teleportCharacter = (x, y, z) => {
  const invoked = __ngxInvokePlayerControllerAction(
    "teleportCharacter",
    { x: Number(x), y: Number(y), z: Number(z) }
  );
  if (!invoked) {
    console.warn("NgxScript: Teleportation requested but no entity with \"player-controller-config\" found.");
  }
  return invoked;
};

globalThis.__cspPlayerController.setCharacterRotation = (x, y, z, w) => {
  return __ngxInvokePlayerControllerAction(
    "setCharacterRotation",
    { x: Number(x), y: Number(y), z: Number(z), w: Number(w) }
  );
};

globalThis.__cspPlayerController.setFirstPersonEnabled = (enabled) => {
  return __ngxInvokePlayerControllerAction("setFirstPersonEnabled", { enabled: !!enabled });
};

globalThis.__cspPlayerController.getCameraPosition = () =>
  (globalThis.csp && typeof globalThis.csp.__getLocalPlayerCameraPosition === "function")
    ? globalThis.csp.__getLocalPlayerCameraPosition()
    : [0, 0, 0];

globalThis.__cspPlayerController.getCameraRotation = () =>
  (globalThis.csp && typeof globalThis.csp.__getLocalPlayerCameraRotation === "function")
    ? globalThis.csp.__getLocalPlayerCameraRotation()
    : [0, 0, 0, 1];

globalThis.__cspPlayerController.getCameraForward = () =>
  (globalThis.csp && typeof globalThis.csp.__getLocalPlayerCameraForward === "function")
    ? globalThis.csp.__getLocalPlayerCameraForward()
    : [0, 0, -1];

globalThis.__cspPlayerController.getCameraForwardFlat = () =>
  (globalThis.csp && typeof globalThis.csp.__getLocalPlayerCameraForwardFlat === "function")
    ? globalThis.csp.__getLocalPlayerCameraForwardFlat()
    : [0, 0, -1];

globalThis.__cspPlayerController.getCameraRight = () =>
  (globalThis.csp && typeof globalThis.csp.__getLocalPlayerCameraRight === "function")
    ? globalThis.csp.__getLocalPlayerCameraRight()
    : [1, 0, 0];

globalThis.__cspPlayerController.getCameraRightFlat = () =>
  (globalThis.csp && typeof globalThis.csp.__getLocalPlayerCameraRightFlat === "function")
    ? globalThis.csp.__getLocalPlayerCameraRightFlat()
    : [1, 0, 0];

globalThis.__cspPlayerController.getCameraUp = () =>
  (globalThis.csp && typeof globalThis.csp.__getLocalPlayerCameraUp === "function")
    ? globalThis.csp.__getLocalPlayerCameraUp()
    : [0, 1, 0];

globalThis.__cspPlayerController.isVrActive = () =>
  (globalThis.csp && typeof globalThis.csp.__isXrActive === "function")
    ? !!globalThis.csp.__isXrActive()
    : false;

async function __ngxWaitForMaterial(material) {
  for (;;) {
    if (!material || material.status !== "loading") {
      if (material) {
        __ngxInstallRuntimeMaterialTextureCaching(Object.getPrototypeOf(material));
      }
      return material;
    }
    await new Promise((resolve) => requestAnimationFrame(resolve));
  }
}

function __ngxInstallRuntimeMaterialTextureCaching(proto) {
  if (!proto || proto.__ngxTextureCachingInstalled) {
    return;
  }

  const texturePropertyNames = [
    "baseColorTexture",
    "metallicRoughnessTexture",
    "normalTexture",
    "occlusionTexture",
    "emissiveTexture",
    "colorTexture",
  ];

  for (const propertyName of texturePropertyNames) {
    const descriptor = Object.getOwnPropertyDescriptor(proto, propertyName);
    if (!descriptor || typeof descriptor.get !== "function") {
      continue;
    }

    const originalGet = descriptor.get;
    Object.defineProperty(proto, propertyName, {
      configurable: descriptor.configurable !== false,
      enumerable: descriptor.enumerable === true,
      get: function() {
        if (!Object.prototype.hasOwnProperty.call(this, "__ngxTextureInterfaceCache")) {
          Object.defineProperty(this, "__ngxTextureInterfaceCache", {
            value: Object.create(null),
            configurable: true,
          });
        }

        const cache = this.__ngxTextureInterfaceCache;
        if (Object.prototype.hasOwnProperty.call(cache, propertyName)) {
          return cache[propertyName];
        }

        const textureInterface = originalGet.call(this);
        if (textureInterface) {
          __ngxInstallRuntimeMaterialTextureVectorCompatibility(Object.getPrototypeOf(textureInterface));
        }
        cache[propertyName] = textureInterface ?? null;
        return cache[propertyName];
      },
    });
  }

  Object.defineProperty(proto, "__ngxTextureCachingInstalled", {
    value: true,
    configurable: true,
  });
}

function __ngxInstallRuntimeMaterialTextureVectorCompatibility(proto) {
  if (!proto || proto.__ngxVectorCompatibilityInstalled) {
    return;
  }

  const installVectorProperty = (propertyName, internalSetterName) => {
    const descriptor = Object.getOwnPropertyDescriptor(proto, propertyName);
    if (!descriptor || typeof descriptor.get !== "function") {
      return;
    }

    const originalGet = descriptor.get;
    const originalSet = typeof descriptor.set === "function" ? descriptor.set : null;

    Object.defineProperty(proto, propertyName, {
      configurable: descriptor.configurable !== false,
      enumerable: descriptor.enumerable === true,
      get: function() {
        return originalGet.call(this);
      },
      set: function(value) {
        if (
          Array.isArray(value) &&
          value.length >= 2 &&
          typeof this[internalSetterName] === "function"
        ) {
          this[internalSetterName](Number(value[0]) || 0, Number(value[1]) || 0);
          return;
        }

        if (originalSet) {
          originalSet.call(this, value);
        }
      },
    });
  };

  installVectorProperty("uvOffset", "__setUVOffsetXY");
  installVectorProperty("uvScale", "__setUVScaleXY");

  Object.defineProperty(proto, "__ngxVectorCompatibilityInstalled", {
    value: true,
    configurable: true,
  });
}

function __ngxInstallMaterialHelpersOnPrototype(proto) {
  if (!proto) {
    return;
  }

  if (typeof proto.getMaterial !== "function") {
    proto.getMaterial = async function(materialPath) {
      if (typeof this.__getMaterial !== "function") {
        return null;
      }
      return await __ngxWaitForMaterial(this.__getMaterial(String(materialPath ?? "")));
    };
  }

  if (typeof proto.getMaterials !== "function") {
    proto.getMaterials = async function() {
      if (typeof this.__getMaterialPaths !== "function") {
        return [];
      }
      const paths = this.__getMaterialPaths();
      const result = [];
      for (const path of Array.isArray(paths) ? paths : []) {
        result.push(await this.getMaterial(path));
      }
      return result;
    };
  }
}

function __ngxPatchComponentArray(components) {
  if (!Array.isArray(components) || components.length === 0) {
    return components;
  }

  const sample = components[0];
  if (sample && typeof sample.__getMaterial === "function" && typeof sample.__getMaterialPaths === "function") {
    __ngxInstallMaterialHelpersOnPrototype(Object.getPrototypeOf(sample));
  }
  return components;
}

function __ngxWrapEntityComponentGetter(name) {
  if (!globalThis.ThisEntity) {
    return;
  }

  const entityProto = Object.getPrototypeOf(globalThis.ThisEntity);
  if (!entityProto || typeof entityProto[name] !== "function" || entityProto[`__ngxWrapped_${name}`]) {
    return;
  }

  const original = entityProto[name];
  entityProto[name] = function(...args) {
    return __ngxPatchComponentArray(original.apply(this, args));
  };
  entityProto[`__ngxWrapped_${name}`] = true;
}

__ngxWrapEntityComponentGetter("getStaticModelComponents");
__ngxWrapEntityComponentGetter("getAnimatedModelComponents");

function __ngxPatchEntity(entity) {
  if (!entity) {
    return entity;
  }

  const entityProto = Object.getPrototypeOf(entity);
  if (!entityProto) {
    return entity;
  }

  for (const name of ["getStaticModelComponents", "getAnimatedModelComponents"]) {
    if (typeof entityProto[name] !== "function" || entityProto[`__ngxWrapped_${name}`]) {
      continue;
    }

    const original = entityProto[name];
    entityProto[name] = function(...args) {
      return __ngxPatchComponentArray(original.apply(this, args));
    };
    entityProto[`__ngxWrapped_${name}`] = true;
  }

  if (typeof entityProto.addComponent !== "function") {
    entityProto.addComponent = function(type) {
      const normalizedType = String(type ?? "").trim().toLowerCase().replace(/[\s_-]+/g, "");
      switch (normalizedType) {
        case "staticmodel":
        case "staticmodelspacecomponent":
          return typeof this.addStaticModelComponent === "function" ? this.addStaticModelComponent() : null;
        case "animatedmodel":
        case "animatedmodelspacecomponent":
          return typeof this.addAnimatedModelComponent === "function" ? this.addAnimatedModelComponent() : null;
        case "audio":
        case "audiospacecomponent":
          return typeof this.addAudioComponent === "function" ? this.addAudioComponent() : null;
        case "button":
        case "buttonspacecomponent":
          return typeof this.addButtonComponent === "function" ? this.addButtonComponent() : null;
        case "cinematiccamera":
        case "cinematiccameraspacecomponent":
          return typeof this.addCinematicCameraComponent === "function" ? this.addCinematicCameraComponent() : null;
        case "collision":
        case "collisionspacecomponent":
          return typeof this.addCollisionComponent === "function" ? this.addCollisionComponent() : null;
        case "externallink":
        case "externallinkspacecomponent":
          return typeof this.addExternalLinkComponent === "function" ? this.addExternalLinkComponent() : null;
        case "fog":
        case "fogspacecomponent":
          return typeof this.addFogComponent === "function" ? this.addFogComponent() : null;
        case "gaussiansplat":
        case "gaussiansplatspacecomponent":
          return typeof this.addGaussianSplatComponent === "function" ? this.addGaussianSplatComponent() : null;
        case "image":
        case "imagespacecomponent":
          return typeof this.addImageComponent === "function" ? this.addImageComponent() : null;
        case "light":
        case "lightspacecomponent":
          return typeof this.addLightComponent === "function" ? this.addLightComponent() : null;
        case "portal":
        case "portalspacecomponent":
          return typeof this.addPortalComponent === "function" ? this.addPortalComponent() : null;
        case "reflection":
        case "reflectionspacecomponent":
          return typeof this.addReflectionComponent === "function" ? this.addReflectionComponent() : null;
        case "spline":
        case "splinespacecomponent":
          return typeof this.addSplineComponent === "function" ? this.addSplineComponent() : null;
        case "text":
        case "textspacecomponent":
          return typeof this.addTextComponent === "function" ? this.addTextComponent() : null;
        case "video":
        case "videoplayer":
        case "videoplayerspacecomponent":
          return typeof this.addVideoComponent === "function" ? this.addVideoComponent() : null;
        case "script":
        case "scriptdata":
        case "scriptspacecomponent":
        case "code":
        case "codespacecomponent":
        case "codecomponent":
          return null;
        default:
          return null;
      }
    };
  }

  return entity;
}

if (globalThis.ThisEntity) {
  __ngxPatchEntity(globalThis.ThisEntity);
}

if (globalThis.TheEntitySystem) {
  // NGX-only entity creation API. The legacy EntitySystem class deliberately
  // does not register this method; it is installed only by this compatibility
  // patch in the dedicated NGX QuickJS context.
  if (typeof globalThis.__ngxCreateLocalEntity === "function" &&
      typeof globalThis.TheEntitySystem.createLocalEntity !== "function") {
    globalThis.TheEntitySystem.createLocalEntity = function(name) {
      return __ngxPatchEntity(globalThis.__ngxCreateLocalEntity(String(name ?? "")));
    };
  }

  if (typeof globalThis.__ngxDestroyLocalEntity === "function" &&
      typeof globalThis.TheEntitySystem.destroyLocalEntity !== "function") {
    globalThis.TheEntitySystem.destroyLocalEntity = function(entityOrId) {
      const id = (entityOrId !== null && typeof entityOrId === "object")
        ? entityOrId.id
        : entityOrId;
      if (typeof id !== "number" || !Number.isFinite(id)) {
        return false;
      }
      return globalThis.__ngxDestroyLocalEntity(id);
    };
  }

  for (const name of ["getEntityById", "getEntityByName"]) {
    if (typeof globalThis.TheEntitySystem[name] === "function" && !globalThis.TheEntitySystem[`__ngxWrapped_${name}`]) {
      const original = globalThis.TheEntitySystem[name];
      globalThis.TheEntitySystem[name] = function(...args) {
        return __ngxPatchEntity(original.apply(this, args));
      };
      globalThis.TheEntitySystem[`__ngxWrapped_${name}`] = true;
    }
  }

  for (const name of ["getEntities", "getObjects", "getAvatars", "getEntitiesByQuery", "getRootHierarchyEntities"]) {
    if (typeof globalThis.TheEntitySystem[name] === "function" && !globalThis.TheEntitySystem[`__ngxWrapped_${name}`]) {
      const original = globalThis.TheEntitySystem[name];
      globalThis.TheEntitySystem[name] = function(...args) {
        const entities = original.apply(this, args);
        if (Array.isArray(entities)) {
          for (const entity of entities) {
            __ngxPatchEntity(entity);
          }
        }
        return entities;
      };
      globalThis.TheEntitySystem[`__ngxWrapped_${name}`] = true;
    }
  }
}
)JS";

    Context.eval(NgxCompatibilityPatch, "<ngx-entity-script-binding>", JS_EVAL_TYPE_GLOBAL);
}

NgxEntityScriptBinding* NgxEntityScriptBinding::BindEntitySystem(
    csp::common::IRealtimeEngine* InEntitySystem, csp::common::LogSystem& LogSystem, csp::common::IJSScriptRunner& ScriptRunner, bool LocalScope,
    const schema::ComponentSchemaRegistry* Registry)
{
    auto* ScriptBinding = new NgxEntityScriptBinding(InEntitySystem, LogSystem, LocalScope, Registry);
    ScriptRunner.RegisterScriptBinding(ScriptBinding);
    return ScriptBinding;
}

void NgxEntityScriptBinding::RemoveBinding(NgxEntityScriptBinding* InEntityBinding, csp::common::IJSScriptRunner& ScriptRunner)
{
    if (csp::CSPFoundation::GetIsInitialised())
    {
        ScriptRunner.UnregisterScriptBinding(InEntityBinding);
    }
}

} // namespace csp::multiplayer
