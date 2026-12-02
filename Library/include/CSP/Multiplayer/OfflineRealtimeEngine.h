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
#pragma once

#include "CSP/Common/Interfaces/IRealtimeEngine.h"

#include "CSP/CSPCommon.h"
#include "CSP/Common/Array.h"
#include "CSP/Common/Interfaces/IJSScriptRunner.h"
#include "CSP/Common/List.h"
#include "CSP/Common/SharedEnums.h"
#include "CSP/Common/String.h"

#include <memory>
#include <mutex>
#include <set>

class CSPEngine_OfflineRealtimeEngineTests_SelectEntity_Test;

namespace csp::common
{
class LoginState;
class LogSystem;
}

namespace csp::multiplayer::schema
{
struct ComponentSchema;
class ComponentSchemaRegistry;
}

namespace csp::multiplayer
{
class CSPSceneDescription;
class EntityScriptBinding;
class ScriptSystem;
class SpaceEntityStatePatcher;

/// @brief Class for creating and managing objects in an offline context.
///
/// This provides functionality to create and manage a player avatar and other objects while being offline.
/// The callbacks that are injected into functions are all synchronous, meaning they are called before the funciton ends.
class CSP_API OfflineRealtimeEngine : public csp::common::IRealtimeEngine
{
    CSP_START_IGNORE
    /** @cond DO_NOT_DOCUMENT */
    friend class ::CSPEngine_OfflineRealtimeEngineTests_SelectEntity_Test;
    /** @endcond */
    CSP_END_IGNORE

public:
    /// @brief OfflineRealtimeEngine constructor.
    /// Creates a realtime engine pre-populated from a scene description. (Usually parsed from a checkpoint file)
    /// @param SceneDescription CSPSceneDescription : The scene description containing entities within the scene.
    /// These entities will be populated in the RealtimeEngine.
    /// @param LogSystem csp::common::LogSystem : Logger such that this system can print status and debug output
    /// @param RemoteScriptRunner csp::common::IJSScriptRunner& : Object capable of running a script.
    CSP_NO_EXPORT OfflineRealtimeEngine(
        const CSPSceneDescription& SceneDescription, csp::common::LogSystem& LogSystem, csp::common::IJSScriptRunner& RemoteScriptRunner);

    /// @brief OfflineRealtimeEngine constructor
    /// Creates an empty realtime engine.
    /// @param LogSystem csp::common::LogSystem : Logger such that this system can print status and debug output
    /// @param RemoteScriptRunner csp::common::IJSScriptRunner& : Object capable of running a script.
    CSP_NO_EXPORT OfflineRealtimeEngine(csp::common::LogSystem& LogSystem, csp::common::IJSScriptRunner& RemoteScriptRunner);

    /// @brief OfflineRealtimeEngine constructor.
    /// Creates an empty realtime engine with additional component schemas.
    /// @param LogSystem Logger for status and debug output.
    /// @param RemoteScriptRunner Object capable of running a script.
    /// @param AdditionalComponents Component schemas to register alongside the built-in schemas in the engine-wide registry.
    CSP_NO_EXPORT OfflineRealtimeEngine(csp::common::LogSystem& LogSystem, csp::common::IJSScriptRunner& RemoteScriptRunner,
        const csp::common::Array<schema::ComponentSchema>& AdditionalComponents);

    /// @brief OfflineRealtimeEngine constructor.
    /// Creates an empty realtime engine, registering additional component schemas from JSON.
    /// @param LogSystem Logger for status and debug output.
    /// @param RemoteScriptRunner Object capable of running a script.
    /// @param JsonSchemas Component schemas to register alongside the built-in schemas in the engine-wide registry.
    /// The list is a wrapper generator workaround for passing large strings. In practice a single element is
    /// expected, containing a JSON array of schema objects. Multiple elements are supported for combining schemas
    /// from independent sources. Entries that fail to parse are skipped with a warning.
    CSP_NO_EXPORT OfflineRealtimeEngine(csp::common::LogSystem& LogSystem, csp::common::IJSScriptRunner& RemoteScriptRunner,
        const csp::common::List<csp::common::String>& JsonSchemas);

    /// @brief OfflineRealtimeEngine constructor.
    /// Creates a realtime engine pre-populated from a scene description, with additional component schemas from JSON.
    /// @param SceneDescription The scene description containing entities to populate in the engine.
    /// @param LogSystem Logger for status and debug output.
    /// @param RemoteScriptRunner Object capable of running a script.
    /// @param JsonSchemas Component schemas to register alongside the built-in schemas in the engine-wide registry.
    /// The list is a wrapper generator workaround for passing large strings. In practice a single element is
    /// expected, containing a JSON array of schema objects. Multiple elements are supported for combining schemas
    /// from independent sources. Entries that fail to parse are skipped with a warning.
    CSP_NO_EXPORT OfflineRealtimeEngine(const CSPSceneDescription& SceneDescription, csp::common::LogSystem& LogSystem,
        csp::common::IJSScriptRunner& RemoteScriptRunner, const csp::common::List<csp::common::String>& JsonSchemas);

    OfflineRealtimeEngine(const CSPSceneDescription& SceneDescription, csp::common::LogSystem& LogSystem);

    explicit OfflineRealtimeEngine(csp::common::LogSystem& LogSystem);

    CSP_NO_EXPORT OfflineRealtimeEngine(csp::common::LogSystem& LogSystem, const csp::common::Array<schema::ComponentSchema>& AdditionalComponents);

    OfflineRealtimeEngine(csp::common::LogSystem& LogSystem, const csp::common::List<csp::common::String>& JsonSchemas);

    OfflineRealtimeEngine(
        const CSPSceneDescription& SceneDescription, csp::common::LogSystem& LogSystem, const csp::common::List<csp::common::String>& JsonSchemas);

    /// @brief OfflineRealtimeEngine destructor
    /// Removes entity script bindings and deregisters tick event listeners
    ~OfflineRealtimeEngine();

    // Callback that will provide a pointer to a SpaceEntity object.
    typedef std::function<void(SpaceEntity*)> EntityCreatedCallback;

    /********************** REALTIME ENGINE INTERFACE ************************/
    /*************************************************************************/

    /// @brief Returns the concrete type of the instantiation of the abstract IRealtimeEngine.
    virtual csp::common::RealtimeEngineType GetRealtimeEngineType() const override;

    virtual csp::common::IJSScriptRunner* GetScriptSystem() const override;

    /***** ENTITY MANAGEMENT *************************************************/

    /// @brief Create and add a SpaceEntity with type Avatar, and relevant components and default states as specified.
    /// @param Name csp::common::String : The entity name of the newly created avatar entity.
    /// @param UserId csp::common::String : The Id of the user creating the avatar. This can be fetched from csp::systems::UserSystem::GetLoginState
    /// @param Transform csp::multiplayer::SpaceTransform : The initial transform to set the SpaceEntity to.
    /// @param State csp::multiplayer::AvatarState : The initial Avatar State to set.
    /// @param AvatarId csp::common::String : The ID to be set on the AvatarSpaceComponent
    /// @param AvatarPlayMode csp::multiplayer::AvatarPlayMode : The Initial AvatarPlayMode to set.
    /// @param LocomotionModel csp::multiplayer::LocomotionModel : The Initial LocomotionModel to set.
    /// @param Callback csp::multiplayer::EntityCreatedCallback A callback that executes when the creation is complete,
    /// which will provide a non-owning pointer to the new SpaceEntity so that it can be used on the local client.
    CSP_ASYNC_RESULT virtual void CreateAvatar(const csp::common::String& Name, const csp::common::String& UserId,
        const csp::multiplayer::SpaceTransform& Transform, bool IsVisible, csp::multiplayer::AvatarState State, const csp::common::String& AvatarId,
        csp::multiplayer::AvatarPlayMode AvatarPlayMode, csp::multiplayer::LocomotionModel LocomotionModel,
        csp::multiplayer::EntityCreatedCallback Callback) override;

    /// @brief Create and add a SpaceEntity, with relevant default values.
    /// @param Name csp::common::String : The name of the newly created SpaceEntity.
    /// @param Transform csp::multiplayer::SpaceTransform : The initial transform to set the SpaceEntity to.
    /// @param ParentID csp::common::Optional<int64_t> : ID of another entity in the space that this entity should be created as a child to. If empty,
    /// entity is created as a root entity.
    /// @param Callback csp::multiplayer::EntityCreatedCallback : A callback that executes when the creation is complete,
    /// which will provide a non-owning pointer to the new SpaceEntity so that it can be used on the local client.
    CSP_ASYNC_RESULT virtual void CreateEntity(const csp::common::String& Name, const csp::multiplayer::SpaceTransform& Transform,
        const csp::common::Optional<uint64_t>& ParentID, csp::multiplayer::EntityCreatedCallback Callback) override;

    /// @brief Destroy the specified entity.
    /// @param Entity csp::multiplayer::SpaceEntity : A non-owning pointer to the entity to be destroyed.
    /// @param Callback csp::multiplayer::CallbackHandler : A callback that executes when the entity destruction is complete.
    CSP_ASYNC_RESULT virtual void DestroyEntity(csp::multiplayer::SpaceEntity* Entity, csp::multiplayer::CallbackHandler Callback) override;

    /// @brief Adds an entity to the set of selected entities
    /// @param Entity csp::multiplayer::SpaceEntity* Entity to set as selected
    /// @return True if the entity was succesfully added, false if the entity already existed in the selection and thus could not be added.
    CSP_NO_EXPORT virtual bool AddEntityToSelectedEntities(csp::multiplayer::SpaceEntity* Entity) override;

    /// @brief Removes an entity to the set of selected entities
    /// @param Entity csp::multiplayer::SpaceEntity* Entity to set as selected
    /// @return True if the entity was succesfully removed, false if the entity did not exist in the selection and thus could not be removed.
    CSP_NO_EXPORT virtual bool RemoveEntityFromSelectedEntities(csp::multiplayer::SpaceEntity* Entity) override;

    /***** ENTITY ACCESS *****************************************************/

    /// @brief Finds the first found SpaceEntity of a matching Name.
    /// @param Name csp::common::String : The name to search.
    /// @return A non-owning pointer to the first found matching SpaceEntity.
    [[nodiscard]] virtual csp::multiplayer::SpaceEntity* FindSpaceEntity(const csp::common::String& Name) override;

    /// @brief Finds the first found SpaceEntity that has the ID EntityId.
    /// @param EntityId uint64_t : The Id to look for.
    /// @return A non-owning pointer to the first found matching SpaceEntity.
    [[nodiscard]] virtual csp::multiplayer::SpaceEntity* FindSpaceEntityById(uint64_t EntityId) override;

    /// @brief Finds the first found SpaceEntity of a matching Name. The found SpaceEntity will contain an AvatarSpaceComponent.
    /// @param Name The name to search for.
    /// @return A pointer to the first found matching SpaceEntity.
    [[nodiscard]] virtual csp::multiplayer::SpaceEntity* FindSpaceAvatar(const csp::common::String& Name) override;

    /// @brief Finds the first found SpaceEntity of a matching Name. The found SpaceEntity will not contain an AvatarSpaceComponent.
    /// @param Name The name to search for.
    /// @return A pointer to the first found matching SpaceEntity.
    [[nodiscard]] virtual csp::multiplayer::SpaceEntity* FindSpaceObject(const csp::common::String& Name) override;

    /// @brief Get an Entity by its index.
    ///
    /// @param EntityIndex size_t : The index of the entity to get.
    /// @return A non-owning pointer to the entity at the given index.
    [[nodiscard]] virtual csp::multiplayer::SpaceEntity* GetEntityByIndex(size_t EntityIndex) override;

    /// @brief Get an Avatar by its index. The returned pointer will be an entity that contains an AvatarSpaceComponent.
    ///
    /// @param AvatarIndex size_t : The index of the avatar entity to get.
    /// @return A non-owning pointer to the avatar entity with the given index.
    [[nodiscard]] virtual csp::multiplayer::SpaceEntity* GetAvatarByIndex(size_t AvatarIndex) override;

    /// @brief Get an Object by its index. The returned pointer will be an entity that does not contain an AvatarSpaceComponent.
    ///
    /// @param ObjectIndex size_t : The index of the object entity to get.
    /// @return A non-owning pointer to the object entity with the given index.
    [[nodiscard]] virtual csp::multiplayer::SpaceEntity* GetObjectByIndex(size_t ObjectIndex) override;

    /// @brief Get the number of total entities in the system.
    /// @return The total number of entities.
    virtual size_t GetNumEntities() const override;

    /// @brief Get the number of total Avatars in the system. Avatars are entities that contain AvatarSpaceComponents.
    /// @return The total number of Avatar entities.
    virtual size_t GetNumAvatars() const override;

    /// @brief Get the number of total Objects in the system. Objects are entities that do not contain AvatarSpaceComponents.
    /// @return The total number of object entities.
    virtual size_t GetNumObjects() const override;

    /// @brief Return all the entities currently known to the realtime engine.
    /// @warning This list may be extremely large.
    /// @return A non-owning pointer to a List of non-owning pointers to all entities.
    virtual const csp::common::List<csp::multiplayer::SpaceEntity*>* GetAllEntities() const override;

    /// @brief Retrieves all entities that exist at the root level (do not have a parent entity).
    /// @return A list of root entities containing non-owning pointers to entities.
    [[nodiscard]] virtual const csp::common::List<csp::multiplayer::SpaceEntity*>* GetRootHierarchyEntities() const override;

    /// @brief "Resolves" the entity heirarchy for the given entity, setting all internal parent/child buffers correctly.
    /// This method is called whenever parent/child relationships are changed for a given entity, including when one is first created.
    /// @param Entity csp::multiplayer::SpaceEntity* : The Entity to resolve
    CSP_NO_EXPORT virtual void ResolveEntityHierarchy(csp::multiplayer::SpaceEntity* Entity) override;

    /***** ENTITY PROCESSING *************************************************/

    /**
     * @brief Fetch entities from our data source. As the offline realtime engine constructs any pre-existing entities in the constructor,
     * both csp::common::EntityFetchStartedCallback and csp::common::EntityFetchCompleteCallback are called immediately.
     * Also initialises the script system.
     *
     * @param SpaceId const csp::common::String& : MCS formatted SpaceId
     * @param FetchStartedCallback EntityFetchStartedCallback Callback called once scopes are reset and entity fetch has begun.
     *
     * @pre Space represented by SpaceId must exist on the configured server endpoint. See csp::systems::SpaceSystem::CreateSpace
     * @post FetchStartedCallback and the csp::common::EntityFetchCompleteCallback passed in the constructor will be called .
     */
    CSP_NO_EXPORT void FetchAllEntitiesAndPopulateBuffers(
        const csp::common::String& SpaceId, csp::common::EntityFetchStartedCallback FetchStartedCallback) override;

    /// @brief Lock a mutex that guards against any changes to the entity list.
    /// If the mutex is already locked, will wait until it is able to acquire the lock. May cause deadlocks.
    CSP_NO_EXPORT virtual void LockEntityUpdate() override;

    /// @brief Lock a mutex that guards against any changes to the entity list.
    /// @return Whether the mutex successfully locked. The mutex will fail to lock if already locked in order to avoid deadlocks.
    CSP_NO_EXPORT virtual bool TryLockEntityUpdate() override;

    /// @brief Unlock a mutex that guards against any changes to the entity list.
    CSP_NO_EXPORT virtual void UnlockEntityUpdate() override;

    /// @brief Creates the state patcher to use for space entities created with this engine
    /// Offline realtime engine syncronously sets data, rather than use a patch flow, so this returns null.
    /// @param SpaceEntity csp::multiplayer::SpaceEntity& : The SpaceEntity to create the patcher for.
    /// @return nullptr
    CSP_NO_EXPORT virtual csp::multiplayer::SpaceEntityStatePatcher* MakeStatePatcher(csp::multiplayer::SpaceEntity& SpaceEntity) const override;

    /// @brief Returns a ModifiableStatus enum containing ModifiableStatus::Modifiable if the entity can be modified.
    /// @details This result will contain ModifiableStatus::EntityLocked if the given entities LockType is equal to UserAgnostic.
    /// @param SpaceEntity csp::multiplayer::SpaceEntity* : The space entity to check its modfiable state.
    /// @return ModifiableStatus : This will contain a failure reason if the entity isn't modifiable.
    ModifiableStatus IsEntityModifiable(const csp::multiplayer::SpaceEntity* SpaceEntity) const override;

    /***** IREALTIMEENGINE INTERFACE IMPLEMENTAITON END *************************************************/

    CSP_NO_EXPORT std::recursive_mutex& GetEntitiesLock();

    /// @brief The client ID of the local client. An arbitrary unchanging value.
    /// @return INT53_MAX, the maximum number expressible in all our interop languages (you can thank javascript for the weird sizing).
    static uint64_t LocalClientId();

private:
    OfflineRealtimeEngine(csp::common::LogSystem& LogSystem, std::shared_ptr<ScriptSystem> InOwnedScriptSystem,
        csp::common::IJSScriptRunner* InjectedScriptRunner, const csp::common::Array<schema::ComponentSchema>& AdditionalComponents);

    void PopulateFromSceneDescription(const CSPSceneDescription& SceneDescription);

    /// @brief Add a new entity to the system.
    /// This can be called at any time from any thread and internally add the entity to the entities list.
    ///
    /// @param EntityToAdd SpaceEntity : Pointer to the entity to be added.
    void AddEntity(SpaceEntity* EntityToAdd);

    std::shared_ptr<ScriptSystem> OwnedScriptSystem;

    // Should not be null
    csp::common::LogSystem* LogSystem;

    // May not be null
    csp::common::IJSScriptRunner* ScriptRunner;

    csp::common::List<SpaceEntity*> Entities;
    csp::common::List<SpaceEntity*> Avatars;
    csp::common::List<SpaceEntity*> Objects;
    csp::common::List<SpaceEntity*> SelectedEntities;
    csp::common::List<SpaceEntity*> RootHierarchyEntities;

    std::recursive_mutex EntitiesLock;

    std::unique_ptr<class OfflineSpaceEntityEventHandler> EventHandler;
    std::unique_ptr<EntityScriptBinding> ScriptBinding;

    std::unique_ptr<schema::ComponentSchemaRegistry> ComponentRegistry;
};
}
