# Changelog

All notable changes to this project will be documented in this file. For compiled binaries, deployment packages, and version-specific artifacts, please visit our [GitHub Releases](https://github.com/magnopus-opensource/connected-spaces-platform/releases).

## [7.6.0]

### 🔥 ❗Breaking Changes

- [OF-1955] chore!: Remove unused stripe methods by @MAG-ElliotMorris.
  Removes : 
    - UserSystem::GetCustomerPortalUrl
    - UserSystem::GetcheckoutSessionUrl
  and associated support types.
  
- [NT-0] refac!: Remove SpaceEntity default constructor by @MAG-ElliotMorris

  This constructor always placed the SpaceEntity into an invalid state, but was neccesary due to the legacy wrapper generator. As that has been removed, so this can be too.

### 🍰 🙌 New Features

- [OF-1927] feat: Filter CHS paths by @MAG-AdamThorn
  Previously, in the `csp-services` repo, we were generating all endpoints and schemas described by the backend services swagger.json files, even though CSP is only using a small subset of them. This has been updated so only those we require will be generated. As part of that change an update was required to the `EventTicketingSystem::GetIsSpaceTicketed()` method, as it was incorrectly using a dto associated with an endpoint we do not use and that therefore will be filtered out.

- [OF-1781] feat: Codify reactions to invalid or unexpected component data by @MAG-ElliotMorris 
  CSP will now warn much more descriptively when recieving component data that is either not in, or incompatible with, the provided schema.
  
  This change preserves and codifies the pre-existing behaviour with tests and logs, but does not imply that this is the way things should be long term. Particularly, we suspect the pattern of not instantiating unknown components at all is not something we want to do long term.
  
  Deserialization behaviour is altered somewhat, as previously we were throwing away errors entirely without any notice to the user, or even allowing errors to propogate freely and potentially (althogh likely never actually) silently dropping the connection.
  
  The specific cases are : 
  
  #### Schema Validation
  
  For these categories, we have merely added more descriptive logging for the cases where incoming data diverges from schema expectatior. Behaviour in terms of entity/component instantiation or property setting remains unchanged.
  
  
  - When we recieve a component that is not in the schema, we now warn, and do not instantiate the component.
  - When we recieve a component that is known, but invalid (ie, usually a legacy deprecated component), we now warn more descriptively, and do not instantiate the component.
  - When we recieve property data on a known component that is incompatible with the schema, we now warn, but still instantiate the component or apply the patch.
  - When we recieve property data on a known component that is unknown to us, we now log at the verbose level, but still instantiate the component or apply the patch. This case is considered an expected happy path.
  
  
  #### Deserialisation
  
  Deserialisation failures imply structural errors in the data received. Behaviour has been changed to have a firmer reaction to this case, in addition to more descriptive logging behaviour.
  
  
  - When we fail to deserialise a message during entity creation due to a malformed data source, we now error, and do not instantiate the entity. Previously, we silently dropped the failing component and all subsequent components.
  - When we fail to deserialise a patch during entity update due to a malformed data source, we now error, and do not apply the patch. Previously, we silently dropped the failing component and all subsequent components in the patch.
  - When we fail to deserialise an eventmessage due to a malformed data souce, we now error in all cases, registered events will not be fired. Previously, custom events would still dispatch registered events with missing values and no log.
  
  
  In addition, when we do not instantiate a component for whatever reason, we now exclude that component ID from subsequent component instantiations, preventing us from reusing an ID that exists on an upstream data source, preventing a situation where we could accidentally overwrite unknown data.
  
### 🐛 🔨 Bug Fixes

- [OF-1781] fix: fix an issue where component `OnCreated` callbacks were emitted for each property when recieving initial Entity creation events, rather than only once per component as it should be by @MAG-ElliotMorris

- [NT-0] fix: Change default `color` value in `LightSpaceComponent` from `[255,255,255]` to `[1,1,1]`, which is the correct range. By @MAG-ElliotMorris

### 💫 💥 Code Refactors

- [NT-0] refac: Convert fake wrapper gen interfaces to real abstract interfaces by @MAG-ElliotMorris. 
  Previously, we had faked abstract interfaces due to wrapper generator limitations, which are no longer a problem.
  
- [NT-0] refac: Remove error prone or incorrect code based on clang-tidy static analysis by @MAG-ElliotMorris

  This makes no public API changes. Clang-tidy static analysis on all 3 major platform is now part of CI checks.

## [7.5.0]

### 🍰 🙌 New Features

- [OW-2620] feat: Add IsVisible flag to cinematic cameras by @MAG-ME
  Added a new property to cinematic cameras that allows their visibility in space to be controlled. The default value is `true`.

## [7.4.0]

### 🔥 ❗Breaking Changes

- [OF-1913] refac!: Move ScriptSystem into the multiplayer module and make it owned by the RealtimeEngine by @MAG-mv
  The script system is only used by the realtime engines, so each `OnlineRealtimeEngine` and `OfflineRealtimeEngine`
  now creates and owns its own script system. It is no longer owned by the `SystemsManager`.

  The following breaking changes have been made:
  - `SystemsManager::GetScriptSystem()` has been removed. Use `IRealtimeEngine::GetScriptSystem()` instead, which returns
    a reference to the engine's `csp::multiplayer::ScriptSystem`. The reference is only valid for the lifetime of the engine.
  - `csp::systems::ScriptSystem` is now `csp::multiplayer::ScriptSystem` (`CSP/Multiplayer/Script/ScriptSystem.h`).
  - The `IJSScriptRunner` interface has been removed.
  - The `OnlineRealtimeEngine` and `OfflineRealtimeEngine` constructors no longer take an `IJSScriptRunner&`.
  - The `SpaceEntity(IRealtimeEngine*, IJSScriptRunner&, LogSystem*)` constructor now takes a `ScriptSystem&`. Pass
    `RealtimeEngine->GetScriptSystem()`.
  - `ScriptErrorData` and `ScriptErrorCallbackHandler` have moved from `csp::systems` to `csp::multiplayer`, alongside `ScriptSystem`.
  - Script error callbacks, module sources and script contexts have now been moved to multiplayer module/namespace.

### 💫 💥 Code Refactors

- [OF-1919] refac: Stop using the `LogSystem` through the `SystemsManager` singleton internally by @mag-lt
  A step towards CSP not relying on global state, so it can be used more broadly, e.g. with more than one instance at a time. Internally, logging now goes through a `LogSystem` passed in rather than one fetched from the `SystemsManager` singleton, and the logging and profiling macros have been removed. A handful of minor logs and the internal profiling markers were dropped along the way. The old macros also quietly skipped logging once CSP had shut down, so callbacks for requests still in flight at shutdown, which was already fragile, may now fail in slightly different ways.

### 🔨 🔨 Chore
- [NT-0] chore: Remove legacy wrapper generator by @MAG-ElliotMorris
  Interop functionality is now provided by two downstream bindings repos, for [unity](https://github.com/magnopus-opensource/connected-spaces-platform-unity) and [web](https://github.com/magnopus-opensource/connected-spaces-platform-web).
  Also removes the in-repo wasm tests, as these are provided by the downstream web bindings repo.

### 🔩 🔧 Ci
- [NT-0] ci: Trigger tests as part of nightly builds by @MAG-AdamThorn
  We recently started running automated nightly builds. These were initially configured to not run tests. However, we hope to soon be in a position to promote these builds to full publishes instead of relying on a separate publish workflow. It is therefore important that tests are run as part of this automation. This change updates the skip_tests flag.
  
- [OF-1939] ci: Introduce feature branch builds by @MAG-AdamThorn
  Prior to our migration to GitHub Actions for our CICD, we had the concept of Feature Releases. This allowed developers to build their branch for a specific set of build targets for testing. This change adds support for that using our existing `Publish CSP` workflow.

- [OF-1946] ci: Remove VisionOS builds from our CI by @MAG-AdamThorn
  Our internal client teams recently dropped support for a VisionOS client. As our clients no-longer require a CSP VisionOS build target we have elected to remove it from our CI. This will remove 6 builds from the desktop builds matrix.

- [OF-1935] ci: Run tests when linux dependency ready by @MAG-AdamThorn
  Prior to this change, both `pr-check` and `publish` workflows would wait until the entire desktop build matrix of 18 legs were completed before triggering the tests. This change introduces a new `linux-test-build` workflow which builds the `linux relWithDebugInfo static` test target independantly, with tests now only waiting on that to complete.
  In addition, the `desktop-builds` workflow used to compile `csp-tests` for all nine static builds. The `preset_postfix` that triggered that behaviour has now been removed, so the static builds generated by the desktop-builds workflow now use the plain "-static" presets and no longer build tests.

## [7.3.0]

### 🍰 🙌 New Features

- [OF-1613] feat Provide richer error logging for scripts by @MAG-AdamThorn
  Prior to this change, errors thrown by the scripting system were not helpful and it was not clear that the error even originated from a script. This ticket provides richer error logs, as well as a dedicated method by which clients can register a callback to receive them. when an error is thrown from a script the following is now output:
  - it is made clear that the error comes from a script.
  - the user is told from which script the script error comes from.
  - the stack frames are provided with line number.
  
  As part of the changes made, a new `ScriptSystem::SetScriptErrorCallback()` method has been introduced to allow clients to set a callback to be fired when a script error occurs. In addition the existing `EntityScript::GetErrorText()` method now returns something sensible in the case that a QuickJS exception is thrown.

- [OW-2602] Add support for blend modes and alpha masking to image component by @MAG-me
    - BlendType which controls the way the image is blended into the scene. It has three values:
        - Opaque, which is the current setting, is where images are rendered into the scene and write to the depth buffer.
        - Blend is where images are rendered to the scene but don't write to the depth buffer so blend with existing scene content. This is used with image formats that support an alpha channel such as PNG.
        - Mask is where the decision to render a pixel or not is determined from the alpha channel of the image and is used in conjunction with AlphaTest. This is used with image formats that support an alpha channel such as PNG.
    - AlphaTest is used when BlendType is set to Mask and is compared with values from the image's alpha channel. Alpha channel values less than this value are considered transparent and not rendered. The default value is zero making the whole image opaque.

### 🐛 🔨 Bug Fixes

- [NT-0] fix: Fix longitude range check in `GeoLocation::IsValid` by @MAG-ThomasGreenhalgh
  `GeoLocation::IsValid` was incorrectly checking that latitude was <= 180 instead of longitude, so geo-locations with longitude values > 180 were passing the validity check.
  
### 🔩 🔧 Ci

- [OF-1948] ci: Add a new nightly build GH workflow by @MAG-AdamThorn
  Add a new `nightly-build` workflow that will be triggered each morning at 05:10 UTC Monday - Friday, to create a publish of CSP using the existing `publish` workflow. Tests will not be run as part of nightly builds.

## [7.2.0]

### 🔥 ❗Breaking Changes

- [NT-0] refac!: Remove the sinkhole Quota System by @MAG-AdamThorn
  The QuotaSystem was a sinkhole system, in that it wrapped backend service endpoints without adding any business logic at the CSP level.
  Now that client teams are making quota requests directly to the backend services, we can safely remove this sinkhole system and its tests.
  
  The following breaking changes have been made:
  - The `Quota` and `QuotaSystem` classes have been removed.
  - The `UserSystem::GetCheckoutSessionUrl()` method signature has changed to take a Tiername String as the first argument rather than a TierNames enum.
  - The `SystemsManager::GetQuotaSystem()` method has been removed.
  
- [OF-1942] refac!: Remove the Voip System by @MAG-AdamThorn
  The `VoipSystem` is not being used by client applications and there are no plans to make use of it in the future. All clients manage Voip themselves directly.  We are therefore removing this system.

- [OF-1923] fix!: Update ClientId to uint32 by @MAG-mv
  Usage of ClientId has been changed from uint64_t to uint32_t to match mcs.
  This affects MultiplayerConnection::GetClientId and NetworkEventBus::SendNetworkEventToClient.
  No client changes should have to be made to account for this.

### 📔 📔 Documentation

- [OB-3918] docs: Make Global/Local space statements in entity/component docs consistent and correct by @MAG-ElliotMorris.

### 💫 💥 Code Refactors

- [OB-6121] refac: Un-deprecate `ExternalResourceAssetId` for animated and static model components by @MAG-ThomasGreenhalgh
  Un-deprecate `GetExternalResourceAssetId` and `SetExternalResourceAssetId` for both `AnimatedModelSpaceComponent` and `StaticModelSpaceComponent`.
  Clients should continue to set the `ExternalResourceAssetId` to the id of the original model asset even when LODs are generated or set for the LOD chain of the collection.

## [7.1.0]

### 🔥 ❗Breaking Changes

- [OF-1902] refac!: Remove redundant SSO flows by @MAG-AdamThorn
  Now that we have federated login, we no-longer require a means by which users can authenticate directly using third party SSO.
  
  The following public UserSystem methods have been removed.
  - `UserSystem::GetThirdPartyProviderAuthorizeURL()`
  - `UserSystem::LoginToThirdPartyAuthenticationProvider()`

- [OF-1894] build!: Remove the legacy premake build system by @mag-lt
  Removes the premake scripts and `generate_solution*`, along with premake-only tooling, all submodules, and the
  vendored dependencies CMake doesn't use. CMake + Conan is now the only way to build CSP, see the
  [build system guide](Library/docs/source/manual/building/build-system.md).

- [OF-1864] feat!: Upgrade to C++20 by @mag-lt.
  The CMake build now compiles CSP as C++20, which is now the minimum standard required to build and consume CSP.
  The premake build has not been updated, as it is being phased out.

  If you consume CSP via CMake, you should not need to do anything. `cxx_std_20` is a public usage requirement of the
  library target, so your targets are moved to C++20 automatically. Otherwise, you need to compile any code that
  includes CSP's headers as C++20.

  No C++20 features are used yet, in the public headers or internally, but we intend to start using them soon.

- [OF-1666] feat!: Refactor CSP event deserialization by @MAG-mv
  This is mostly an internal refactor of the way CSP deserializes server events.
  This also removes the NetworkEventData base class from our events (e.g AssetDetailBlobChangedNetworkEventData), making this a breaking change. The data that was removed is technically unneeded, as it gets deserialized into the strongly typed values on the event.
  Internal event types have also been changed, due to this, events are now incompatible for older clients.

### 🔩 🔧 Ci

- [OF-1894] ci: Remove the remaining TeamCity scripts and workflows by @mag-lt
  These relied on premake, so they're retired alongside it. CSP is now built and packaged only with GitHub Actions.

### 🐛 🔨 Bug Fixes

- [OF-1885] fix: CSP no longer crashes when entity fetching internally fails with an exception by @MAG-mv
  We found this issue specifically when a space is deleted before SetEntityFetchCompleteCallback had complete. However, if this call failed internally for other reasons,
  CSP could still crash. If a failure is found SetEntityFetchCompleteCallback will be called with 0 entities passed, and an error log callback will be fired.

- [OB-5497] fix: Introduce mutex to control access to PocoWebSocket ptr by @MAG-AdamThorn
  Fix an issue whereby one thread may be trying to Send on the `PocoWebSocket` while it is being teared down by another thread. This was caused by `connection_impl::send()` only checking `connection_state == connected` before calling Send. However, it is only after the call to `CSPWebsocketClient::Stop()` returns that the connection state is changed. However, `ScopeLeadershipManager::SendHeartbeatIfElectedScopeLeader()` and entity creation both use the main thread via `CSPFoundation::Tick()`. The issue occurs when the connection state check made via send() passes while ReceiveThread is mid teardown.

  To fix this issue I have introduced a new mutex (PocoWebSocketMutex) to control access to the PocoWebSocket pointer.

  A regression test has also been added (`SendStopRaceConditionRegressionTest`) which replicates the behaviour by having multiple threads call Send in a loop and then calling Stop, which ultimately deletes and nulls the `PocoWebSocket`. This test was failing as expected, but after making the changes to ensure Send/Stop coordinate their access to `PocoWebSocket`, it now passes reliably.
  
### 💫 💥 Code Refactors

- [NT-0] refac: Remove logger.h by @MAG-AdamThorn
  The CSP_LOG macro was used internally by the LogSystem to log to the debugger output on Windows and logcat on Android as well as to write the log to disk. As all clients register a logging callback, debugger output is not necessary and no-one was using the log file. In addition one of the internal teams encountered an issue whereby their deadline render machines were trying to write the logs to somewhere they did not have access and failing as a result. After removing the call to `SaveLogToFile()` and working it through it became clear we did not need the `logger.h` file at all so it has been removed.

## [6.49.0] / [7.0.0]

### 🔩 🔧 Ci

- Completed the migration of our build pipeline from TeamCity to GitHub Actions.
  - `v6.49.0` is the final release produced via TeamCity.
  - `v7.0.0` is the first release produced via GitHub Actions.
  
  Both releases contain identical changes.

### 🔥 ❗Breaking Changes

- [NT-0] chore!: Remove SpaceID args from SiteInfo functions by @ElliotMorris
           - `AddSiteInfo(const SpaceId&, SiteInfo&, Callback)` now `AddSiteInfo(const SiteInfo&, Callback)`
           - `RemoveSiteInfo(const SpaceId&, SiteInfo&, Callback)` now `RemoveSiteInfo(const SiteInfo&, Callback)` 
        The mutable input param was confusing and breaking const correctness assumptions, we always just put the spaceID provided
        into the siteinfo anyway. Callers should now populate the space ID field in the site info object before passing to the function.           

### 🍰 🙌 New Features

- [OF-1890] feat: Two step material retrieval. By @mag-lt.
  Clients already fetch most asset data themselves, from an `Asset`'s `Uri`. Materials were the exception, where CSP
  did the downloading and the parsing on their behalf. This brings materials in line with the rest.

  Retrieving a material is now a two step process. `AssetSystem::GetMaterialInfo` and `AssetSystem::GetMaterialInfos`
  report where materials can be downloaded from, as a `MaterialInfo`. Clients fetch those uris themselves, and pass
  the data to `AssetSystem::ParseMaterial` along with the info it came from, to get a `Material`.

  The payload is passed back as a `BufferAssetDataSource`, as used elsewhere in the asset APIs. It is opaque to
  clients, who only need to hand back the bytes they fetched.

  Migrating from the material APIs, all of which are deprecated:
  - `GetMaterial` becomes `GetMaterialInfo`, a fetch of the info's `Uri`, then `ParseMaterial`. In languages with
    async/await that is two lines either side of the fetch, otherwise it is another level of nested callbacks.
  - `GetMaterials` becomes `GetMaterialInfos`, then that same fetch and parse for each info. This one is more
    involved, as CSP previously ran every download and joined the results. Clients now decide how to run them, and
    get finer control over failures, which were previously logged and silently dropped from the results.
  - `GetMaterialFromUri` becomes a fetch of the uri, then `ParseMaterialFromAssetCollection`. That covers material
    data located without asking CSP, such as from a scene description, where there is no `MaterialInfo` to be had.

  Separately, CSP is getting out of downloading asset data altogether, so the remaining APIs that do it are
  deprecated too:
  - `DownloadAssetData` and `DownloadAssetDataEx` become a fetch of `Asset::Uri`.
  - `GetAssetDataSize` becomes a HEAD request for `Asset::Uri`, reading its content-length.

  Everything deprecated here will be removed in a future release.

- [OF-1896] feat!: Add double support to `ReplicatedValue`. By @mag-lt.
  `ReplicatedValue` can now hold a `double` as well as a `float`, via `SetDouble`/`GetDouble` and a new `Double`
  case on the `ReplicatedValueType` enum. Component schemas can declare `double` properties, which behave as the
  other primitive types do.

  This is a **breaking change** to custom events sent via the `NetworkEventBus`. Float event arguments were previously
  sent using the wire type for doubles, leaving no way to tell the two apart. Each is now sent using the
  corresponding wire type.
  Clients need to be updated together. Entity and component replication are unaffected.
  
### 🐛 🔨 Bug Fixes

- [OB-2824] fix: Retry failing requests on web platforms by @ElliotMorris
  CSP has a retry mechanism for certain failing requests, but it appears on web platforms, that mechanism has not been working since 2023,
  ater [this](https://github.com/magnopus-opensource/connected-spaces-platform/commit/a73e98d559eb16771f1b8bf6254704ad082161e0) commit. 
  Re-enable the retry mechanism as intended for web platforms. Non-web platforms are not effected, and have always had a retry mechanism.
  
  Codes that are retried are : 
    - 0 (Network error)
    - 429
    - 408
    - Anything above 500.
  
  This is historical, and could probably use some refinement.

###  🔨 🔨 Chore
  
- [NT-0] chore: Various bindings-motivated const correctness changes by @ElliotMorris
    - `Array<AssetCollection>&` arg made `const Array<AssetCollections>&` in `DeleteMultipleAssetCollections` and `CopyAssetcollectionsToSpace`
    - `Map<String,String>&` arg made const `Map<String,String>`& in `CreateMaterial`
    - `const String& GraphQLResult::GetResponse()` made `const String& GraphQLResult::GetResponse() const`

- [NT-0] feat: PDB files are now installed for Debug and RelWithDebInfo builds by @MAG-mv

## [6.48.0]

### 🍰 🙌 New Features

- [OF-1888] feat!: Extend component schemas with value constraints, string map properties, scripting opt-out, and an API to export built-in schemas as JSON. By @mag-lt.

  Added to component schema:
  - `range` (`min`/`max`) on `int` and `float` properties, and `options` (distinct set of named values) on `int`, `float` and `string` properties, which provides a way of expressing enum cases in a more general way. These constraints are checked by `ComponentBase::SetProperty`, and non-conforming values are rejected (with a warning in the log)
  - `stringToStringMap` property type, bound into scripting as a plain JS object (which facilitates exposing `materialOverrides` to scripting).
  - `scriptable` flag on components and properties to opt out of automatically binding into the script system, true when unspecified. False on a component opts the whole component out.

  Added to public API:
  - `csp::GetComponentSchemasJson()`, which dumps the built-in schemas as pretty printed JSON.

  Breaking API changes:
  - Removed `IRealtimeEngine::GetComponentSchemaRegistry()` and `IComponentSchemaRegistry`. 
  - `ComponentSchema` and `ComponentProperty` are no longer public types. Schema types are now internal. JSON is the only way to define a component schema.
  - The realtime engine constructors taking `Array<ComponentSchema>` are now `CSP_NO_EXPORT`. Use the `List<String>` JSON overloads instead.
  - No clients had adopted the above, so this shouldn't have any practical impact

### 🐛 🔨 Bug Fixes
  
- [OB-5315] fix: Route remote script updates through the same binding path as local script updates go through. (OnSourceChanged). By @MAG-ElliotMorris
  Prior to this, we were not clearing the `MessageMap` or `PropertyMap` containers as we should, which meant any `subscribeToMessage`
  events would keep executing if the script was modified on a remote client.
  This also causes us to call `ResetContext` when the script is modified, which also seems like the right thing to be doing.
  
- [OF-1882] fix: Guard RealtimeEngine destruction pathway against null NetworkEventBus, which could cause crashes on out-of-order teardown in GC'd langauges. By @MAG-ElliotMorris

###  🔨 🔨 Chore

- [NT-0] chore: Remove unreferenced `multiplayer::ExternalLinkActions`, `multiplayer::VideoPlayerActions` and `multiplayer::AnimatedModelActions` enums. By @MAG-ElliotMorris

## [6.47.0]

### 🐛 🔨 Bug Fixes

- [OB-5754] fix!: Expose base component name vs deprecated name to scripting for Image, ExternalLink, FiducialMarker, and VideoPlayer components. @mag-lt.
  This addresses a regression introduced in 6.38.0 made in the context of binding components created w/ Schemas into scripts automatically.
  The `name` property in scripts accidentally switched back to the older deprecated name property on the video player vs the name corresponding
  to `ComponentBase::GetComponentName()`/`ComponentBase::SetComponentName()`. This has now been rectified.
  Additionally, `Image`, `ExternalLink`, and `FiducialMarker` have also been updated to return the `ComponentName` vs the deprecated name in scripts,
  as these were never updated to do so. This is technically a breaking change (without doing a data migration on the server), but should be low impact
  in practice.

###  🔨 🔨 Chore

- [OF-1835] chore: Remove handling for old AsyncCallCompleted event data structure. By@MAG-AdamThorn
  Remove backwards compatibility logic for legacy `AsyncCallCompleted` event data structure.
  
- [NT-0] chore: Add -fstandalone-debug to Emscripten Debug builds. By @MAG-ElliotMorris
  This should improve symbol availability when debugging in the browser.
  
📔 📔 Documentation

- [NT-0] doc: Add additional clarifying docs to EventBus deregistration. By @MAG-ElliotMorris
  Clarify that these methods immediately delete the callback, and should not be called whilst in the callback.

## [6.46.0]

### 🔌 API Changes

#### NetworkEventBus
- 🔄 **Updated:** `ListenNetworkEvent(NeworkEventRegistration Registration, NetworkEventCallback Callback)` → `ListenCustomNetworkEvent(String EventReceiverId, String EventName, NetworkEventCallback Callback)`
- 🔄 **Updated:** `StopListenNetworkEvent(NeworkEventRegistration Registration)` → `StopListenCustomNetworkEvent(String EventReceiverId, String EventName)`

- ➕ **Added:** `ListenAccessControlChangedEvent(String EventReceiverId, AccessControlChangedEventCallback Callback)`
- ➕ **Added:** `ListenAssetDetailBlobChangedEvent(String EventReceiverId, AssetDetailBlobChangedEventCallback Callback)`
- ➕ **Added:** `ListenAsyncCallCompletedEvent(String EventReceiverId, String OperationName, AsyncCallCompletedEventCallback Callback)`
- ➕ **Added:** `ListenConversationEvent(String EventReceiverId, ConversationEventCallback Callback)`
- ➕ **Added:** `ListenSequenceChangedEvent(String EventReceiverId, SequenceChangedEventCallback Callback)`
- ➕ **Added:** `StopListenAccessControlChangedEvent(String EventReceiverId)`
- ➕ **Added:** `StopListenAssetDetailBlobChangedEvent(String EventReceiverId)`
- ➕ **Added:** `StopListenAsyncCallCompletedEvent(String EventReceiverId, String OperationName)`
- ➕ **Added:** `StopListenConversationEvent(String EventReceiverId)`
- ➕ **Added:** `StopListenSequenceChangedEvent(String EventReceiverId)`

#### SpaceSystem
- ➖ **Removed:** `SetAsyncCallCompletedCallback()`
- ➖ **Removed:** `OnAsyncCallCompletedEvent()`

### 🔥 ❗Breaking Changes

- [OF-1886] feat!: Expose event specializations via network event bus. By @MAG-AdamThorn
  Added new dedicated Listen and StopListen methods for our event specializations, as well as dedicated std::unordered_map containers and callbacks for each event type. The existing `ListenNetworkEvent` and `StopListenNetworkEvent` methods have been renamed to `ListenCustomNetworkEvent` and `StopListenNetworkEvent` to better reflect their purpose as a means for clients to register their own custom events. In addition, rather than take a NetworkEventRegistration as an argument they now take EventReceiverId and EventName strings directly. This aligns usage with the new event specialization methods.
  The `SpaceSystem` has a `DuplicateSpaceAsync` method which fires the AsyncCallCompleted event on completion of the operation. The SpaceSystem had dedicated API for registering a callback with this event and for responding to its firing. Now that the event specializations have been added to the NetworkEventBus, including Listen and StopListen methods for AsyncCallCompleted, the SpaceSystem no longer requires this functionality and it has been removed.
  The existing NetworkEventBus tests have been updated to reflect the change to the `ListenNetworkEvent` and `StopListenNetworkEvent` method signatures. Tests have also been added to verify that the new Event Specialization methods work correctly. I have elected to test just those related to `AsyncCallCompleted` as they all delegate to shared logic internally.
  Please see the API Changes section above for further details.


### 💫 💥 Code Refactors

- [NT-0] refac!: Rename `GetSchemaProperty`/`SetSchemaProperty` on `ComponentBase` to `GetProperty`/`SetProperty`. By @mag-lt.
  As clients haven't adopted data driven components yet, there shouldn't be any impact as a result of these changes,
  but it is still technically a breaking change.
  The protected `GetProperty`/`SetProperty` overloads previously used by derived component classes have been
  renamed to `GetPropertyDirect`/`SetPropertyDirect` to avoid ambiguity and make way for these.
  Developers making changes within CSP should use `GetPropertyDirect`/`SetPropertyDirect` in the cases they'd
  traditionally have used the original methods.

- [OF-1681] feat: Add SystemsManager::__SetWAFBypass to allow csp devs to bypass firewall restrictions in tests. By @MAG-mv
  This is an internal Magnopus org function and shouldn't be used by third party clients. 
  If set, this will cause the csp web client to send an additional header in requests.

## [6.45.0]

### 🍰 🙌 New Features

- [OF-1884] feat: Support injecting updated schemas for built-in components. By @mag-lt.
  Clients can now register updated schemas for built-in component types, adding properties beyond those defined
  in the built-in class, with compatibility enforced while the schema-driven and hardcoded component APIs coexist.
  The `GetSchemaProperty` and `SetSchemaProperty` methods on `ComponentBase` can then be used to access/mutate those
  additional properties.

### 🔨 🔨 Chore

- [NT-0] chore: Initialize pointer value in material result to nullptr. By @MAG-ElliotMorris

- [NT-0] chore: Remove redundant `RealtimeEngine` shared_ptr in `SystemsManager`. By @MAG-ElliotMorris

### 🔥 ❗Breaking Changes

- [OF-1785] refac!: Remove legacy leadership election logic. By @MAG-AdamThorn
  Now that server-side script leader election has been operating as the default election model for ~6 months, it is time to remove the legacy client-side leader election logic.  The `ClientProxy.h/.cpp` and `ClientElectionManager.h/.cpp` files have been removed and references to them cleared up. All temporary branching logic that allowed for both election models has been removed.
  
  Breaking change:
  - The public methods `OnlineRealtimeEngine::EnableLeaderElection()` and `OnlineRealtimeEngine::DisableLeaderElection()` have been made `CSP_NO_EXPORT` and will no-longer be available to those consuming CSP via the C# or Javascript generated interop APIs.

## [6.44.0]

### 🐛 🔨 Bug Fixes

- [OB-5522] fix: Setup entity script component accessors to use correct instance. @mag-lt.
  This addresses a regression introduced in 6.38.0 made in the context of binding components created w/ Schemas into scripts automatically.
  Those changes accidentally made it so component accessors called on entities that are looked up by name or id returned the wrong information
  i.e. they returned the information of the entity that owns the script instead.

- [NT-0] fix: Fix Download asset calls failing. By @MAG-mv
  Cookies are now handled better by only sending them to hosts that match. DownloadAsset is using a different host than other calls,
  so sending cookies to this endpoint was causing calls to be rejected.

## [6.43.0]

### 🍰 🙌 New Features

- [OF-1867] feat: Support injecting custom component schemas via JSON at engine construction time. By @mag-lt.
  Both `OfflineRealtimeEngine` and `OnlineRealtimeEngine` now accept a `List<String>` of JSON documents at
  construction, allowing custom component schemas to be registered in the engine-wide schema registry alongside
  the built-in schemas. Each document should be a JSON array of schema objects, invalid entries are skipped with
  a warning. The `List<String>` parameter is a wrapper generator workaround for passing large strings, in
  practice a single element containing the full JSON array is expected. Equivalent constructors accepting
  `Array<ComponentSchema>` directly are also provided.

- [OF-1878] feat: Add support for federated login. @MAG-AdamThorn & @MAG-mv
  A new federated login flow is being added that will allow client applications to authenticate directly with MCS. They will not be authenticating through CSP as they currently do. This creates a problem, as with our current login flows we create the LoginState object via `LoginState::OnResponse`. This data is then used to; refresh the token, for secure asset download, when starting the Multiplayer Connection among other things. To support federated login CSP has added a new `UserSystem::FederatedLogin()` method that clients can call to pass the base64 encoded AuthDto json object to CSP.

- [OF-1880] feat: Add `x-auth-token` header to asset download methods by @mag-lt.
  This ensures we set `x-auth-token` headers for the requests that are sent when calling the asset
  download related methods on the `AssetSystem` (i.e. `DownloadAssetData`, `DownloadAssetDataEx`).
  Most of the work for this was done in a prior release (6.34.0 as part of [OF-1844]), this just
  updates the header set for auth (`x-auth-token` vs `Authorization` that we use for all other requests).

### 🔥 ❗Breaking Changes

- [OB-5368] fix!: Guard access to LoginState data with a mutex. By @MAG-AdamThorn.
  The Login, Logout and Refresh Token response handlers access the LoginState object on different threads which was resulting in loginstate data race conditions. In addition the LoginState object was being passed to the response handlers by value, which resulted in the LoginState being destroyed when CSP was torn down while callbacks were still in flight. To resolve this issue the LoginState data members have been moved to a new LoginStateData class, and access to it is controlled via a mutex guard. In addition a copy of the LoginState shared_ptr is now captured by the response handler callbacks to ensure it's lifetime persists for the duration of the callback.

### 🔨 🔨 Chore

- [OB-5464] chore: Removed backwards compatibility parsing of AvatarData `identifierType`. All identifiers are strings now, data has been migrated. By @MAG-ElliotMorris

## [6.42.0]

### 🍰 🙌 New Features

- [OF-1850] feat: Updated initialization process to fail if directories fail to create. By @MAG-mv.

- [OF-1866] feat: Add public API for interacting with Components defined in terms of a Schema description. By @mag-lt.
  This adds the following public methods:
  - `IRealtimeEngine::GetComponentSchemaRegistry()`: Returns a "registry" instance, a read-only type describing the Components known by the engine. This can be used to interrogate the shape of a Component at runtime. Currently this is populated by CSP with a corresponding Schema for each of the hardcoded Component types in the library. It is still not possible to register a new schema externally, but this will come in a future release.
  - `SpaceEntity::AddComponentByTypeId(uint64_t TypeId)`: Allows adding a component that corresponds to a Schema with the given TypeId.
  - `ComponentBase::GetTypeId()`: This returns the unique integer ID representing the component type. For traditional hardcoded components, this corresponds to casting the `ComponentType` to its underlying integer value. This supersedes `GetComponentType` in that it allows for representing an open vs closed set of components. Details of allocating these IDs in a unique fashion is still to be defined.
  - `ComponentBase::GetSchemaProperty(uint16_t Key)`: Get the value of a property corresponding to the one declared with the given Key in the Schema. The Key must be in the Schema, or null is returned. This supersedes the hardcoded wrapper methods typically written, trading off static typing for the flexibility of defining components externally.
  - `ComponentBase::SetSchemaProperty(uint16_t Key, const csp::common::ReplicatedValue& Value)`: Set the value of a property corresponding to the one declared with the given Key in the Schema. The Key must be in the Schema, and the value must match the type declared there or it is ignored. This supersedes the hardcoded wrapper methods typically written, trading off static typing for the flexibility of defining components externally.

- [OW-2438] feat: Properties to support cinematic camera depth of field. By @MAG-ThomasGreenhalgh.
  Adds focus distance and depth of field enabled properties to the cinematic camera space component.
  
- [OF-1071] feat: Add support for third party auth with token. By @MAG-AdamThorn.
  Add support for third party authentication using a token provided by the third party provider. This is an alternate path for SSO to the one already provided, in that it expects the application to request the authorization token from the third party provider directly before passing it to CSP.

## [6.39.0 - 6.41.0]

- Note: Versions 6.39.0 to 6.41.0 were skipped due to a CI deployment issue. All planned changes are included in release 6.42.0.

## [6.38.0]

### 🍰 🙌 New Features

- [OF-1849] feat: Bind components created w/ Schemas into scripts automatically. By @mag-lt.
  Components defined in terms of a schema description will have their properties bound into the
  scripting system automatically where possible. This moves a large portion of CSP's own components
  over to this pattern, with only a handful still being registered manually due to some remaining
  edge cases.

- [OF-1831] feat: Add Linux support to new build system. by @MAG-mv.
  At this point, the CSP project builds on Linux for both gcc and clang. We have yet to test if this runs.

- [OF-1850] feat: CSP tests now run on Linux platforms by @MAG-mv.
  This includes code changes used by the new buld system to run tests on Linux.
  This still isn't officially public, but noting here due to changes to List::Append.

## [6.37.0]

- Note: Version 6.37.0 was skipped due to a CI deployment issue. All planned changes are included in release 6.38.0.

## [6.36.0]

### 🐛 🔨 Bug Fixes

- [NT-0] fix: Incorrect client argument used for Social Login by @MAG-AdamThorn

## [6.35.0]

### 🍰 🙌 New Features

- [OF-1830] feat: Inital integration of new build system by MAG-mv
  This adds the start of our new build system that uses conan and cmake.
  At this point, only support for local Windows and Mac builds has been added, and had only been tested on 1 machine.
  This should currently not replace our current build system, feel free to use for testing.

- [OF-5310] feat: Added Volume and AudioType properties to `VideoPlayerSpaceComponent`. By @MAG-ME.

- [OF-1846] feat: Setup new csp build system to support wasm builds by @MAG-mv.
  This isn't currently a public-facing change. However, it includes internal changes to the internal usage of tinyspline. This should not have any effect on behaviour.

### 🐛 🔨 Bug Fixes

- [OB-4980] fix!: Address issues with third party authorization flow. By @MAG-AdamThorn
  The third party authorization flow is divided into three parts, with two of those handled via calls to CSP. This change addresses an issue whereby a call to the first CSP method would leave you in an invalid login state if you did not complete the authorization flow. In addition, the backend services are constructing the authorization URL that users require directly, rather than CSP constructing it from data returned. This will allow the services to account for changes required to the URL depending on client type and provider. This change introduces the following breaking changes:
  1. Spelling of method `UserSystem::GetThirdPartyProviderAuthoriseURL()` Americanised to `UserSystem::GetThirdPartyProviderAuthorizeURL()`.
  2. Method `UserSystem::GetThirdPartyProviderAuthorizeURL()` now takes an additional optional ClientType argument.
  3. The values of enum `EThirdPartyPlatform` are now capitalized rather than upper case and the value `Web` has been added.

## [6.34.0]

### 🍰 🙌 New Features

- [OF-1844] feat: Add `Authorization` header to asset requests. By @MAG-AdamThorn
  This change adds content security to our S3 Assets, by ensuring asset requests are authorized. An `Authorization` header has been added to our file Web Requests with the authenticated users bearer token.

### 🙈 🙉 🙊 Test Changes

- [NT-0] test: Address issue with flackey ValidExpiryLengthInTokenOptionsTest by MAG-AdamThorn
  The test ValidExpiryLengthInTokenOptionsTest was failing when run against live services on our CI due to network latency. Adressed the flackiness and also removed calls to `NotifyRefreshTokenHasChanged()` from the UserSystem as this is already being done within the `LoginStateResult::OnResponse()`, resulting in the `UserSystem NewLoginTokenReceivedCallback` callback being fired twice.

## [6.33.0]

### 🍰 🙌 New Features

- [OF-1625] feat: Add enabled property to `CollisionSpaceComponent`. By @mag-lt.

###💫 💥 Code Refactors

- [OF-1848] refac: Add internal constructor to `ComponentBase` for constructing from a `Schema` structure. By @mag-lt
  This is an internal refactor step towards more easily defining new components. All existing components
  have been refactored to specify their properties this way and delegate to this new constructor.

- [OF-1848] refac!: Change underlying type of `ComponentType` and all `PropertyKey` enums to ensure compatibility with SignalR wire representation. By @mag-lt
  This is technically a breaking change, but it shouldn't force any client code changes. Explicitly defining the underlying type encodes
  the existing constaints into the type system.

### 🐛 🔨 Bug Fixes

- [NT-0] fix: Fix tasks dropping in signalR scheduler by @MAG-ElliotMorris
  Address issue where signalR scheduler can drop tasks in rare instances where scheduler threads are almost completely busy.
- [OF-1822] fix: Remove several redundant SignalR threads by @MAG-ElliotMorris
  The SignalR threading library by default, constructs several instances of the scheduler,
  (and thus several sets of threads) during initialization. These are never cleared on WASM,
  as emscripten pools all its workers, leading to high memory usage. Also reduce thread count
  generally under a similar motivation, as we don't need 5 threads.

## [6.31.0]

###🔥 ❗Breaking Changes

- [OF-1771] refac!: Remove `username` as an option for account management by @MAG-ElliotMorris
  Login has traditionally accepted either an email or a username, but username
  has rarely/never been used, and dealing with both creates some complexity in
  the error handling behaviour which we can just do without. Login with email
  now, you probably already are.
  Removes username as an option from public api:
  - UserSystem::Login
  - UserSystem::CreateUser
  - UserSystem::UpgradeGuestAccount

### 🐛 🔨 Bug Fixes

- [NT-0] fix: Add validation for optional fields in PointOfInterest DTO. by mag-lt
  Recent changes to MCS, which resulted in only sending fields that are populated
  (instead of default initialised values), exposed that CSP was naively assuming
  that various optional fields are always set, resulting in `bad_optional_access`
  exceptions being thrown.

## [6.30.0]

###🔥 ❗Breaking Changes

- [OF-1843] chore!: Remove mutable `csp::common::String& GetUri()` from `UriResult`. The const getter remains available. By @MAG-ElliotMorris

### 🐛 🔨 Bug Fixes

- [OB-5254] fix: Reconciling the lifetimes of ScopeLeadershipManager and SignalRConnection by MAG-SamBirley
  Resolving a potential crash that can occur when callbacks are executed in response to heartbeat invocations by the ScopeLeadershipManager.

- [NT-0] fix: Fixed logs firing that state the scope already has a leader when thw first client joins. by MAG-mv
  Uninitialized memory was causing the leader election system to think there is a leader.

### 🙈 🙉 🙊 Test Changes

- [NT-0] fix: Fixing UpdateScopeByIdTest + temporarily disabling GetScopeLeaderTest" by MAG-mv
  Disabling GetScopeLeaderTest means we can't verify this function is working as intended.
  However, this function is currently only used for CSP internal testing, and is likely failing due to timing, rather than broken logic.

## [6.29.0]

### 🐛 🔨 Bug Fixes

- [OB-5232] fix: Clean up HttpClientSession after use by MAG-AdamThorn
  As reported in the OB-5232, CSP were not correctly cleaning up HttpClientSession objects after performing Http Methods. This meant the HTTPSession objects were not being destroyed and their sockets closed. The poco/Net/src/HTTPSessionInstantiator.cpp class creates and returns a raw pointer to the HTTPClientSession, it does not own the memory. The fix is to use a unique_ptr to ensure the session is correctly cleaned up after use.

## [6.28.0]

### 🐛 🔨 Bug Fixes

- [OF-1836] fix: Log errors when parsing malformed JSON by magnopus-swifty
  This is a partial fix to log errors when parsing malformed JSON strings and avoid hitting unwanted assertions.
  A more complete fix will implement error handling logic so calling code can correctly report failures.

### 🍰 🙌 New Features

- [OF-1818] feat: Update AsyncCompletedEventCallback format by MAG-AdamThorn
  The structure of the AsyncCallCompletedEvent has been updated by the backend services to include additional properties. `ReferenceId` and `ReferenceType` are being replaced by a new `References` Map, and new `Status` and `StatusReason` properties have been added. This change is being made to enable the backend services to communicate more information about the async call. For example in the case of `DuplicateSpaceAsync`, the new References map will contain both the Id of the old space as well as the newly duplicated one. This change is currently behind a backend feature flag. As this will be a breaking change we have added these new properties to the event, but will temporarily be keeping the old ones. We are populating both the old and new properties when we deserialise the SignalR event values, which means that Clients will continue to be able to consume the event as before. Once this CSP change has been adopted by clients we will remove the old properties and transition logic.

### 🐛 🔨 Bug Fixes

- [OB-5070] fix: `GetMaterials` no longer bails out after first failure
  Previously this method was designed such that if any material failed to download, it would effectively cancel all the other in-flight downloads. This has now changed to allow all other downloads to run to completion. This doesn't currently change the result type such that the failed materials are reported back to the caller in any way, but they are logged. Partial success is reported as success.

## [6.27.0]

### 🙈 🙉 🙊 Test Changes

- [NT-0] chore: Remove analytics flush log by MAG-ElliotMorris
  A verbose log was added to the AnalyticsSystem::FlushAnalyticsEventsQueue method for instances where the method was called when the queue was empty. However, this method is called on Tick once a given period of time has elapsed since the queue was last sent, which resulted in log spamming. The log has been removed.

## [6.26.0]

### 🐛 🔨 Bug Fixes

- [NT-0] fix: Fixed crash when loading older materials by MAG-mv
  We weren't checking if a property existed before deserializing which was causing a crash with older materials.

- [OB-4151] fix: Address AnalyticsSystem hang after flush of empty queue by MAG-AdamThorn
  Ensure that if the `AnalyticsSystem::FlushAnalyticsEventsQueue()` method is called with an empty queue, that the method fires the passed callback with a valid response.

## [6.25.0]

### 🍰 🙌 New Features

- [OPE-3119] feat: Add equality and inequality operators to several types, in support of explicitly instantiating template container exports by MAG-ElliotMorris.
  This has been done because of a single sticky Map<T, Array<U>> type, which obviously needs equality for Array<U>, which means
  all U's need equality. All equality operations are standard memberwise == comparison, of the like a c++20 =default would generate.
  The following types have been given new operators:
  - MessageInfo
  - ComponentUpdateInfo
  - Asset
  - AssetCollection
  - CurrencyInfo
  - ProductMediaInfo
  - VariantOptionInfo
  - ProductVariantInfo
  - ProductInfo
  - CartLine
  - ShopifyStoreInfo
  - TicketedEvent
  - HotspotGroup
  - Scope
  - FeatureLimitInfo
  - UserTierInfo
  - FeatureQuotaInfo
  - Sequence
  - VersionMetadata
  - ServiceStatus
  - ServicesDeploymentStatus
  - Site
  - BasicSpace
  - Space
  - UserRoleInfo
  - InviteUserRoleInfo
  - OlyAnchorPosition
  - OlyRotation
  - Anchor
  - AnchorResolution
  - PointOfInterest
  - BasicProfile
  - Profile
  - Array<T>

## [6.24.0]

### 🍰 🙌 New Features

- [NT-0] feat: Add isStereoFlipped property to Video component and texture material by MAG-JamesEdgeworth
  This property allows users to specify whether the left and right eye videos should be flipped when rendering stereoscopic video. This is useful for supporting videos that may have been encoded with different stereo formats, ensuring correct playback in the appropriate format.

### 💫 💥 Code Refactors

- [NT-0] refac: Moved enum StereoVideoType to SharedEnums StereoVideoType by MAG-JamesEdgeworth
  This change moves the StereoVideoType enum from the VideoComponent to the SharedEnums header, making it more accessible for use across different components and systems that may need to reference stereo video types.

### 🔥 ❗Breaking Changes

- [OF-1821] feat!: Pass `LocomotionModel` on init via `CreateAvatar` by mag-lt
  When creating an Avatar, a `csp::multiplayer::LocomotionModel` must now be passed. This is a breaking change.
  To obtain the same behaviour as before, `csp::multiplayer::LocomotionModel::Grounded` should be provided.

## [6.23.0]

### 🐛 🔨 Bug Fixes

- [OB-5015] fix: Leader election fixes by MAG-mv
  This addresses both OB-5015 and OB-5019. OB-5019 - We were always passing the local client id when registering the default scope, so local client always assumed it was the leader. OB-5015 - We were not deregistering the remote script event when leader election was disabled, which was causing the event to attempt to access a dangling realtimeengine pointer.

## [6.22.0]

### 🔥 ❗ Breaking Changes

- [OB-4350] fix!: Improved log output for unmodifiable entities by MAG-mav
  This improves the clarity of logs that are output when an unmodifiable entity is attempted to be modified.
  SpaceEntity::IsModifiable now returns an enum, specifying the reason.
  Also adds IRealtimeEngine::IsEntityModifiable and derived functions in all realtime engine implementations.
  Also adds SpaceEntity::IsModifiableWithReason which acts as a wrapper around the above functions.

### 💫 💥 Code Refactors

- [NT-0] refac: Remove use of metadata for storing Hotspot Sequence keys by MAG-AdamThorn
  When creating a new HotspotGroup, the name property has the sequence type ("Hotspots") and SpaceId appended. The original name was also being stored in the sequence metadata. This was causing issues with renaming Hotspot sequences or when retrieving on Space entry. This change removes use of metadata. As part of this change `StartsWith`, `EndsWith` and `SubString` String utility methods have also be added.

## [6.21.0]

### 🍰 🙌 New Features

- [NT-0] feat: Add `SetUserTier` method to `QuotaSystem` by MAG-ElliotMorris
  This method provides a means of changing a users tier (basic, pro, enterprise, etc)
  through the api. This method will only succeed when logged in as an admin user.
  This method is mostly for internal testing, but there is no harm allowing public use.

  This method provides a means of changing a users tier (basic, pro, enterprise, etc) through the api. This method will only succeed when logged in as an admin user. This method is mostly for internal testing, but there is no harm allowing public use.

### 🔨 🔨 Chore

- [OPE-3056] chore: Add exported symbols, equality operators, and hash implementation
  for types required for the common modules in the C# SWIG wrapper. This will be a
  common theme going forward.
  - Exported Map<String,ReplicatedValue>, and a gamut of Optional<T> arithmetic type instantiations
  - Add `iterator` and `reverse_iterator` typedefs and implementation to `List`
  - Add `std::hash` specializations for `String`, `Array<T>`, `List<T>`, `Map<T>`, `ReplicatedValue`, `ApplicationSettings` and `SettingsCollection`.

### 🐛 🔨 Bug Fixes

- [OB-5015] fix: Fixed crash with server-side leader election after exiting space by MAG-MV
  Internal CSP event was not being deregistered when exiting a space, sometimes causing a crash.

- [OB-5019] fix: Fixed server-side leader election leader change when a new client enters space by MAG-mv
  An incorrect client id was being used internally, causing the new client to always think it is leader.

## [6.20.0]

### 🔥 ❗ Breaking Changes

- [OB-4154] fix!: Improve how Hotspot sequence event data is handled by MAG-AdamThorn
  The existing implementation of `HotspotSequenceChangedNetworkEventData` was unnecessarily complex and confusing to developers. This event type has now been removed and new `SpaceId` and `SequenceType` properties have been added to the `SequenceChangedNetworkEventData`.
  This is a breaking change:
  - `SequenceChangedNetworkEventData` no longer has a `HotspotData` member.
  - `SequenceChangedNetworkEventData` has two new members, `SpaceId` (String) and `SequenceType` (ESequenceType enum).
  - When renaming a Hotspot Sequence, access to the old and new names has been updated as follows:
    - SequenceChangedNetworkEventData.HotspotData.Name > SequenceChangedNetworkEventData.Key
    - SequenceChangedNetworkEventData.HotspotData.NewName > SequenceChangedNetworkEventData.NewKey

## [6.19.0]

### 🍰 🙌 New Features

- [NT-0] feat: Exposed equality and inequality operators for `Vector2`, `Vector3`, `Vector4` and `Map` by MAG-ElliotMorris.
  Also added hash functions in the `std` namespace for the Vector types.

### 🐛 🔨 Bug Fixes

- [OB-4123] fix: Fix some text rendering as black/unreadable in generated docs.

## [6.17.0]

### 🐛 🔨 Bug Fixes

- [NT-0] fix: Address rare race condition in legacy leadership election by MAG-ElliotMorris
  It was possible to trigger a memory race using `EnableLeaderElection` or `DisableLeaderElection` after having returned from `EnterSpace` in the OnlineRealtimeEngine.
  This is due to the leader election being performed in the all entities retreived function, which can come back asyncronously to enable asset streaming, giving a chance for threading syncronisation error.
  Solved with a mutex for now, although the best solve is to move leader election elsewhere.

- [OW-2312] fix: Add select_account for authorise URL prompt parameter.
  Google made changes to the way the oauth URL works, so we need to set prompt to select_account rather than none to restore the functionality. This change updates that parameter in the GetThirdPartyProviderAuthoriseURL function.
- [OPE-2982] fix: Unity Android debug builds crash on login. Caused by Android not being able to find the CSP library file.

## [6.15.0]

### 🔥 ❗Breaking Changes

- [OB-4579] fix!: Issues around renaming hotspot groups by MAG-ChristopherAtkinson
  Rename event has been deprecated and removed at the services level. This is a breaking change due to the removal of the csp::common::ESequenceUpdateType::Rename.

### 🍰 🙌 New Features

- [OF-1758] feat: replace assertion in token expiration with meaningful log to notify users by MAG-ChristopherAtkinson
  RefreshIfExpired invokes a fatal log message in place of the existing assert as asserting on a refresh token failure is too aggressive.

### 🙈 🙉 🙊 Test Changes

- [NT-0] test: Await exiting spaces in certain realtime engine tests by MAG-ElliotMorris.
  Correct usage of the realtime engine requires that the exit space call returns fully before deleting the memory, these tests did not do that.

## [6.14.0]

### 🔥 ❗Breaking Changes

- [OF-1806] refac!: Add a new URL property and deprecate others in the AvatarSpaceComponent in https://github.com/magnopus-opensource/connected-spaces-platform/pull/872
  Simplify the setting and getting of the mesh URL for the avatar component. This is a breaking change due to the removal of the getters and setters for CustomAvatarUrl and AvatarMeshIndex.

## [6.13.0]

### 🔥 ❗Breaking Changes

- [NT-0] feat!: expose refresh token expiry length by MAG-ChristopherAtkinson in https://github.com/magnopus-opensource/connected-spaces-platform/pull/863
  Expose RefreshTokenExpiryLength to the token options to support clients configuring custom durations.

### 🔨 🔨 Chore

- [NT-0] chore: Change 'Dirty components map already contains key' log to very verbose by MAG-ThomasGreenhalgh in https://github.com/magnopus-opensource/connected-spaces-platform/pull/874
  Changed the log level of the _'Dirty components map already contains key'_ message emitted from `SpaceEntityStatePatcher::SetDirtyComponent` to `VeryVerbose`.

## [6.12.0]

### 🍰 🙌 New Features

- [NT-0] feat: Add non-exported iterators to Map by MAG-ElliotMorris in https://github.com/magnopus-opensource/connected-spaces-platform/pull/859
  Add non-exported iterators in support of the SWIG generated interop API work.

### 🐛 🔨 Bug Fixes

- [OB-4761] fix: unreal crashes on oko asset drag and drop without internet connection by MAG-ChristopherAtkinson in https://github.com/magnopus-opensource/connected-spaces-platform/pull/860
  Ensures the correct return path when attempting to create an entity in OnlineRealtimeEngine.

### 🙈 🙉 🙊 Test Changes

- [NT-0] test: Update QuotaSystem test by MAG-AdamThorn in https://github.com/magnopus-opensource/connected-spaces-platform/pull/862
  Updated the QuotaSystem `GetTierFeaturesQuota` test to account for the addition of the new `GoogleGenAI` Quota tier feature in MCS.

## [6.11.0]

### 🍰 🙌 New Features

- [OF-1807] feat: support text asset type to support ai chatbot by MAG-ChristopherAtkinson in https://github.com/magnopus-opensource/connected-spaces-platform/pull/853
  Introduce a new TEXT EAssetType to support storage of prompt and guardrail assets for the AI chatbot component.
- [OF-1784] feat: Multiplayer System by MAG-mv in https://github.com/magnopus-opensource/connected-spaces-platform/pull/842
  Part 1 of the server-side leader election work. Addition of a new Multiplayer System which exposes the necessary functionality for leader election from the mcs MultiplayerServices api.

### 🐛 🔨 Bug Fixes

- [NT-0] fix: List::Insert erasing 0th element by MAG-ElliotMorris in https://github.com/magnopus-opensource/connected-spaces-platform/pull/857
  Inserting elements into a List was always adding them as the 0th index rather than at the position specified.
- [OB-4723] fix: exceptions in continuations return incorrect result by MAG-ChristopherAtkinson in https://github.com/magnopus-opensource/connected-spaces-platform/pull/846
  In the continuation flow, we would return an invalid result and therefore lose the associated result data. This change ensures the result data from the exception is preserved.
- [NT-0] fix: Use const string ref for return type by MAG-AlessioRegalbuto in https://github.com/magnopus-opensource/connected-spaces-platform/pull/856
  As part of ongoing Unity interop API work, we updated the 'MimeTypeHelper' to return a const ref string for the mime type to ensure correct SWIG code generation.
- [OF-1524] fix: Wasm callbacks are now automatically forwarded to the main thread by MAG-mv in https://github.com/magnopus-opensource/connected-spaces-platform/pull/806
  This fixes crashes with the log callback if UserSystem::Login fails, and also the MultiplayerConnection::ConnectionInterrupted callback on wasm builds.
- [OB-4961] fix: Some spaces could not find the default scope. by MAG-mv in https://github.com/magnopus-opensource/connected-spaces-platform/pull/886
  Fixes issue with EnterSpace with older spaces using an unexpected format for the scope name.

### 🔨 🔨 Chore

- [NT-0] chore: Finish NO_EXPORT heirarchy by MAG-ElliotMorris in https://github.com/magnopus-opensource/connected-spaces-platform/pull/848
  Adds NO_EXPORT blocks to symbols that derive from, or are dependent on, base constructs that also have NO_EXPORT. Done in service of the Unity Interop API SWIG initiative.

## Historical releases

In November 2025 we migrated to continuous nightly deployments. Please see the [releases](https://github.com/magnopus-opensource/connected-spaces-platform/releases) section of the `connected-spaces-platform` repo for changelogs associated with earlier releases.

## Changelog categories

Changelog categories are listed below. Please use the appropriate unicode symbol and heading for your change.

🔥 ❗Breaking Changes

🍰 🙌 New Features

🐛 🔨 Bug Fixes

💫 💥 Code Refactors

🙈 🙉 🙊 Test Changes

📔 📔 Documentation

🔨 🔨 Chore

🔩 🔧 Ci
