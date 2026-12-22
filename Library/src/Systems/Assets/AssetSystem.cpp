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

#include "CSP/Systems/Assets/AssetSystem.h"

#include "CSP/Common/CSPAsyncScheduler.h"
#include "CSP/Common/ContinuationUtils.h"
#include "CSP/Common/Interfaces/IAuthContext.h"
#include "CallHelpers.h"
#include "Common/Systems/Log/LogFormat.h"
#include "LODHelpers.h"
#include "Multiplayer/NetworkEventSerialisation.h"
#include "Services/PrototypeService/Api.h"
#include "Systems/ResultHelpers.h"
#include "Web/RemoteFileManager.h"

#include "Json/JsonSerializer.h"

// StringFormat needs to be here due to clashing headers
#include "CSP/Common/StringFormat.h"
#include "Common/Convert.h"

#include <fmt/format.h>

#include <algorithm>

using namespace csp;
using namespace csp::common;

namespace chs = services::generated::prototypeservice;

namespace
{
constexpr int DEFAULT_SKIP_NUMBER = 0;
constexpr int DEFAULT_RESULT_MAX_NUMBER = 100;

constexpr const char* MATERIAL_ASSET_COLLECTION_NAME_PREFIX = "ASSET_COLLECTION_MATERIAL_";
constexpr const char* MATERIAL_ASSET_NAME_PREFIX = "ASSET_MATERIAL_";
constexpr const char* MATERIAL_FILE_NAME_PREFIX = "ASSET_MATERIAL_FILE_";

constexpr const char* MATERIAL_SHADERTYPE_METADATA_KEY = "ShaderType";

String ConvertAssetCollectionTypeToString(systems::EAssetCollectionType AssetCollectionType)
{
    switch (AssetCollectionType)
    {
    case systems::EAssetCollectionType::DEFAULT:
        return "Default";
    case systems::EAssetCollectionType::FOUNDATION_INTERNAL:
        return "FoundationInternal";
    case systems::EAssetCollectionType::COMMENT_CONTAINER:
        return "CommentContainer";
    case systems::EAssetCollectionType::COMMENT:
        return "Comment";
    case systems::EAssetCollectionType::SPACE_THUMBNAIL:
        return "SpaceThumbnail";
    default:
    {
        assert(false && "Unsupported AssetCollection Type!");
        return "Default";
    }
    }
}

String ConvertAssetTypeToString(systems::EAssetType AssetType)
{
    switch (AssetType)
    {
    case systems::EAssetType::IMAGE:
        return "Image";
    case systems::EAssetType::THUMBNAIL:
        return "Thumbnail";
    case systems::EAssetType::SIMULATION:
        return "Simulation";
    case systems::EAssetType::MODEL:
        return "Model";
    case systems::EAssetType::VIDEO:
        return "Video";
    case systems::EAssetType::SCRIPT_LIBRARY:
        return "ScriptLibrary";
    case systems::EAssetType::HOLOCAP_VIDEO:
        return "HolocapVideo";
    case systems::EAssetType::HOLOCAP_AUDIO:
        return "HolocapAudio";
    case systems::EAssetType::AUDIO:
        return "Audio";
    case systems::EAssetType::GAUSSIAN_SPLAT:
        return "GaussianSplat";
    case systems::EAssetType::MATERIAL:
        return "Material";
    case systems::EAssetType::ANNOTATION:
        return "Annotation";
    case systems::EAssetType::ANNOTATION_THUMBNAIL:
        return "AnnotationThumbnail";
    case systems::EAssetType::TEXT:
        return "Text";
    default:
        assert(false && "Unsupported Asset Type!");
        return "Image";
    }
}

std::optional<String> ConvertShaderTypeToString(systems::EShaderType ShaderType)
{
    std::optional<String> Result = { };

    switch (ShaderType)
    {
    case systems::EShaderType::Standard:
    {
        Result = "Standard";
        break;
    }
    case systems::EShaderType::AlphaVideo:
    {
        Result = "AlphaVideo";
        break;
    }
    default:
    {
        // If the shader type is nonsense
        Result = { };
        break;
    }
    }

    return Result;
}

std::optional<systems::EShaderType> ConvertStringToShaderType(const csp::common::String& ShaderType)
{
    std::optional<systems::EShaderType> Result = { };

    if (ShaderType == "AlphaVideo")
    {
        Result = systems::EShaderType::AlphaVideo;
    }
    else if (ShaderType == "Standard")
    {
        Result = systems::EShaderType::Standard;
    }
    else
    {
        // If there's nonsense data in the shader type.
        Result = { };
    }

    return Result;
}

std::shared_ptr<chs::PrototypeDto> CreatePrototypeDto(const Optional<String>& SpaceId, const Optional<String>& ParentAssetCollectionId,
    const String& AssetCollectionName, const Optional<Map<String, String>>& Metadata, systems::EAssetCollectionType Type,
    const Optional<Array<String>>& Tags)
{
    auto PrototypeInfo = std::make_shared<chs::PrototypeDto>();
    PrototypeInfo->SetName(AssetCollectionName);

    PrototypeInfo->SetType(ConvertAssetCollectionTypeToString(Type));

    if (SpaceId.HasValue())
    {
        const std::vector<String> GroupIds = { *SpaceId };
        PrototypeInfo->SetGroupIds(GroupIds);
    }

    if (ParentAssetCollectionId.HasValue())
    {
        PrototypeInfo->SetParentId(*ParentAssetCollectionId);
    }

    if (Metadata.HasValue())
    {
        std::map<String, String> DTOMetadata;

        auto* Keys = Metadata->Keys();

        for (size_t idx = 0; idx < Keys->Size(); ++idx)
        {
            auto Key = Keys->operator[](idx);
            auto Value = Metadata->operator[](Key);
            DTOMetadata.insert(std::pair<String, String>(Key, Value));
        }

        PrototypeInfo->SetMetadata(DTOMetadata);
    }

    if (Tags.HasValue())
    {
        std::vector<String> TagsVector;
        TagsVector.reserve(Tags->Size());

        for (size_t idx = 0; idx < Tags->Size(); ++idx)
        {
            TagsVector.push_back((*Tags)[idx]);
        }

        PrototypeInfo->SetTags(TagsVector);
    }

    return PrototypeInfo;
}

csp::common::String CreateUniqueMaterialAssetCollectionName(const csp::common::String& Name, const csp::common::String& SpaceId)
{
    return MATERIAL_ASSET_COLLECTION_NAME_PREFIX + SpaceId + "_" + Name;
}

csp::common::String CreateUniqueMaterialAssetName(const csp::common::String& Name, const csp::common::String& SpaceId)
{
    return MATERIAL_ASSET_NAME_PREFIX + SpaceId + "_" + Name;
}

csp::common::String CreateUniqueMaterialFileName(const csp::common::String& Name, const csp::common::String& SpaceId)
{
    return MATERIAL_FILE_NAME_PREFIX + SpaceId + "_" + Name + ".json";
}

} // namespace

namespace csp::systems
{

Material* InstantiateMaterialOfType(csp::systems::EShaderType ShaderType, const csp::common::String& Name,
    const csp::common::String& AssetCollectionId, const csp::common::String& AssetId)
{
    Material* NewMaterial = nullptr;

    switch (ShaderType)
    {
    case EShaderType::Standard:
    {
        GLTFMaterial* NewGLTFMaterial = new GLTFMaterial(Name, AssetCollectionId, AssetId);
        NewMaterial = static_cast<Material*>(NewGLTFMaterial);
        break;
    }
    case EShaderType::AlphaVideo:
    {
        AlphaVideoMaterial* NewAlphaVideoMaterial = new AlphaVideoMaterial(Name, AssetCollectionId, AssetId);
        NewMaterial = static_cast<Material*>(NewAlphaVideoMaterial);
        break;
    }
    default:
    {
        assert(false && "Unable to instantiate material. Unsupported Shader Type.");
        break;
    }
    }

    return NewMaterial;
}

std::optional<Material*> DeserializeIntoMaterialOfType(
    const char* MaterialData, csp::systems::EShaderType ShaderType, Material* MaterialToDeserialize)
{
    std::optional<Material*> Result = { };

    switch (ShaderType)
    {
    case csp::systems::EShaderType::Standard:
    {
        GLTFMaterial* NewGLTFMaterial = static_cast<GLTFMaterial*>(MaterialToDeserialize);
        const bool Success = csp::json::JsonDeserializer::Deserialize(MaterialData, *NewGLTFMaterial);
        if (Success)
        {
            Result = MaterialToDeserialize;
        }
        break;
    }
    case csp::systems::EShaderType::AlphaVideo:
    {
        AlphaVideoMaterial* NewAlphaVideoMaterial = static_cast<AlphaVideoMaterial*>(MaterialToDeserialize);
        const bool Success = csp::json::JsonDeserializer::Deserialize(MaterialData, *NewAlphaVideoMaterial);
        if (Success)
        {
            Result = MaterialToDeserialize;
        }
        break;
    }
    default:
    {
        assert(false && "Unable to deserialize material. Unsupported Shader Type.");
        break;
    }
    }

    return Result;
}

static std::unique_ptr<Material> DeserializeMaterial(const MaterialInfo& Info, const char* SerializedData)
{
    auto MaybeMaterial = std::unique_ptr<Material>(InstantiateMaterialOfType(Info.ShaderType, "", Info.MaterialCollectionId, Info.MaterialId));

    if (MaybeMaterial && DeserializeIntoMaterialOfType(SerializedData, Info.ShaderType, MaybeMaterial.get()))
    {
        return MaybeMaterial;
    }

    return nullptr;
}

void SerializeMaterialOfType(EShaderType ShaderType, const Material* Material, csp::common::String& OutMaterialJson)
{
    switch (ShaderType)
    {
    case csp::systems::EShaderType::Standard:
    {
        const GLTFMaterial* NewGLTFMaterial = static_cast<const GLTFMaterial*>(Material);
        OutMaterialJson = json::JsonSerializer::Serialize(*NewGLTFMaterial);
        break;
    }
    case csp::systems::EShaderType::AlphaVideo:
    {
        const AlphaVideoMaterial* NewAlphaVideoMaterial = static_cast<const AlphaVideoMaterial*>(Material);
        OutMaterialJson = json::JsonSerializer::Serialize(*NewAlphaVideoMaterial);
        break;
    }
    default:
    {
        assert(false && "Unable to serialize material. Unsupported Shader Type.");
        break;
    }
    }
}

std::optional<EShaderType> GetShaderTypeFromMaterialCollection(
    const csp::systems::AssetCollection& AssetCollection, csp::common::LogSystem& LogSystem)
{
    std::optional<EShaderType> Result = { };

    const auto Metadata = AssetCollection.GetMetadataImmutable();
    if (Metadata.HasKey(MATERIAL_SHADERTYPE_METADATA_KEY))
    {
        Result = ConvertStringToShaderType(Metadata.operator[](MATERIAL_SHADERTYPE_METADATA_KEY));
    }
    else
    {
        // Please note: Older Spaces built when only GLTF materials were supported will not have stored
        // shader type metadata in the Material Asset Collection. We therefore default to a standard shader type.
        LogSystem.LogMsg(LogLevel::Verbose, "Shader type metadata missing from Material Asset Collection, defaulting to Standard shader type.");
        Result = EShaderType::Standard;
    }

    return Result;
}

AssetSystem::AssetSystem(web::WebClient* WebClient, const csp::ServiceDefinition& PrototypeServiceDefinition, multiplayer::NetworkEventBus& EventBus,
    const csp::common::IAuthContext& InAuthContext, common::LogSystem& LogSystem)
    : SystemBase(WebClient, &EventBus, LogSystem)
{
    PrototypeAPI = new chs::PrototypeApi(WebClient, PrototypeServiceDefinition);
    AssetDetailAPI = new chs::AssetDetailApi(WebClient, PrototypeServiceDefinition);

    FileManager = new web::RemoteFileManager(WebClient, InAuthContext);

    AssetSystem::RegisterSystemCallback();
}

AssetSystem::~AssetSystem()
{
    delete (FileManager);

    delete (AssetDetailAPI);
    delete (PrototypeAPI);
}

void AssetSystem::DeleteAssetCollectionById(const csp::common::String& AssetCollectionId, NullResultCallback Callback)
{
    const String PrototypeId = AssetCollectionId;

    if (PrototypeId.IsEmpty())
    {
        LogSystem.LogMsg(LogLevel::Error, "A delete of an asset collection was issued without an ID. You have to provide an asset collection ID.");

        INVOKE_IF_NOT_NULL(Callback, MakeInvalid<NullResult>());

        return;
    }

    services::ResponseHandlerPtr ResponseHandler = PrototypeAPI->CreateHandler<NullResultCallback, NullResult, void, services::NullDto>(
        Callback, nullptr, LogSystem, web::EResponseCodes::ResponseNoContent);

    static_cast<chs::PrototypeApi*>(PrototypeAPI)->prototypesIdDelete({ PrototypeId }, ResponseHandler);
}

void AssetSystem::DeleteAssetById(const csp::common::String& AsseCollectiontId, const csp::common::String& AssetId, NullResultCallback Callback)
{
    services::ResponseHandlerPtr ResponseHandler = AssetDetailAPI->CreateHandler<NullResultCallback, NullResult, void, services::NullDto>(
        Callback, nullptr, LogSystem, web::EResponseCodes::ResponseNoContent);

    static_cast<chs::AssetDetailApi*>(AssetDetailAPI)
        ->prototypesPrototypeIdAsset_detailsAssetDetailIdDelete({ AsseCollectiontId, AssetId }, ResponseHandler);
}

void AssetSystem::CreateAssetCollection(const Optional<String>& InSpaceId, const Optional<String>& ParentAssetCollectionId,
    const String& AssetCollectionName, const Optional<Map<String, String>>& Metadata, EAssetCollectionType Type, const Optional<Array<String>>& Tags,
    AssetCollectionResultCallback Callback)
{
    Optional<String> SpaceId;

    if (InSpaceId.HasValue())
    {
        SpaceId = *InSpaceId;
    }

    const auto PrototypeInfo = CreatePrototypeDto(SpaceId, ParentAssetCollectionId, AssetCollectionName, Metadata, Type, Tags);

    const services::ResponseHandlerPtr ResponseHandler
        = PrototypeAPI->CreateHandler<AssetCollectionResultCallback, AssetCollectionResult, void, chs::PrototypeDto>(
            Callback, nullptr, LogSystem, web::EResponseCodes::ResponseCreated);

    static_cast<chs::PrototypeApi*>(PrototypeAPI)->prototypesPost({ PrototypeInfo }, ResponseHandler);
}

async::task<AssetCollectionResult> AssetSystem::CreateAssetCollection(const csp::common::Optional<csp::common::String>& InSpaceId,
    const csp::common::Optional<csp::common::String>& ParentAssetCollectionId, const csp::common::String& AssetCollectionName,
    const csp::common::Optional<csp::common::Map<csp::common::String, csp::common::String>>& Metadata, const EAssetCollectionType Type,
    const csp::common::Optional<csp::common::Array<csp::common::String>>& Tags)
{
    async::event_task<AssetCollectionResult> OnCompleteEvent;
    async::task<AssetCollectionResult> OnCompleteTask = OnCompleteEvent.get_task();

    Optional<String> SpaceId;

    if (InSpaceId.HasValue())
    {
        SpaceId = *InSpaceId;
    }

    const auto PrototypeInfo = CreatePrototypeDto(SpaceId, ParentAssetCollectionId, AssetCollectionName, Metadata, Type, Tags);

    const services::ResponseHandlerPtr ResponseHandler
        = PrototypeAPI->CreateHandler<AssetCollectionResultCallback, AssetCollectionResult, void, chs::PrototypeDto>(
            [](const AssetCollectionResult&) { }, nullptr, LogSystem, web::EResponseCodes::ResponseCreated, std::move(OnCompleteEvent));

    static_cast<chs::PrototypeApi*>(PrototypeAPI)->prototypesPost({ PrototypeInfo }, ResponseHandler);

    return OnCompleteTask;
}

void AssetSystem::DeleteAssetCollection(const AssetCollection& AssetCollection, NullResultCallback Callback)
{
    const String PrototypeId = AssetCollection.Id;

    if (PrototypeId.IsEmpty())
    {
        LogSystem.LogMsg(LogLevel::Error, "A delete of an asset collection was issued without an ID. You have to provide an asset collection ID.");

        INVOKE_IF_NOT_NULL(Callback, MakeInvalid<NullResult>());

        return;
    }

    services::ResponseHandlerPtr ResponseHandler = PrototypeAPI->CreateHandler<NullResultCallback, NullResult, void, services::NullDto>(
        Callback, nullptr, LogSystem, web::EResponseCodes::ResponseNoContent);

    static_cast<chs::PrototypeApi*>(PrototypeAPI)->prototypesIdDelete({ PrototypeId }, ResponseHandler);
}

async::task<NullResult> AssetSystem::DeleteAssetCollection(const AssetCollection& AssetCollection)
{
    async::event_task<NullResult> OnCompleteEvent;
    async::task<NullResult> OnCompleteTask = OnCompleteEvent.get_task();

    const String PrototypeId = AssetCollection.Id;

    if (PrototypeId.IsEmpty())
    {
        OnCompleteEvent.set_exception(std::make_exception_ptr(csp::common::continuations::ResultException(
            "A delete of an asset collection was issued without an ID. You have to provide an asset collection ID.", MakeInvalid<NullResult>())));

        return OnCompleteTask;
    }

    services::ResponseHandlerPtr ResponseHandler = PrototypeAPI->CreateHandler<NullResultCallback, NullResult, void, services::NullDto>(
        [](const NullResult& /*s*/) { }, nullptr, LogSystem, web::EResponseCodes::ResponseNoContent, std::move(OnCompleteEvent));

    static_cast<chs::PrototypeApi*>(PrototypeAPI)->prototypesIdDelete({ PrototypeId }, ResponseHandler);

    return OnCompleteTask;
}

void AssetSystem::DeleteMultipleAssetCollections(const csp::common::Array<AssetCollection>& SourceAssetCollectionIDs, NullResultCallback Callback)
{
    if (SourceAssetCollectionIDs.Size() == 0)
    {
        LogSystem.LogMsg(LogLevel::Error, "No source asset collections were provided whilst attempting to delete.");

        INVOKE_IF_NOT_NULL(Callback, MakeInvalid<NullResult>());
        return;
    }

    std::vector<csp::common::String> AssetCollectionIds;

    for (size_t i = 0; i < SourceAssetCollectionIDs.Size(); ++i)
    {
        AssetCollectionIds.emplace_back(SourceAssetCollectionIDs[i].Id);
    }

    if (AssetCollectionIds.size() == 0)
    {
        LogSystem.LogMsg(LogLevel::Error, "No asset collections could be converted to to required format to delete.");

        INVOKE_IF_NOT_NULL(Callback, MakeInvalid<NullResult>());
        return;
    }

    csp::services::ResponseHandlerPtr ResponseHandler
        = PrototypeAPI->CreateHandler<NullResultCallback, NullResult, void, csp::services::DtoArray<chs::PrototypeDto>>(Callback, nullptr, LogSystem);

    static_cast<chs::PrototypeApi*>(PrototypeAPI)->prototypesDelete({ AssetCollectionIds }, ResponseHandler, csp::common::CancellationToken::Dummy());
}

void AssetSystem::CopyAssetCollectionsToSpace(const csp::common::Array<AssetCollection>& SourceAssetCollections,
    const csp::common::String& DestSpaceId, bool CopyAsync, AssetCollectionsResultCallback Callback)
{
    if (SourceAssetCollections.Size() == 0)
    {
        LogSystem.LogMsg(LogLevel::Error, "No source asset collections were provided whilst attempting to perform a copy to another space.");

        INVOKE_IF_NOT_NULL(Callback, MakeInvalid<AssetCollectionsResult>());
        return;
    }

    csp::common::String SourceSpaceId = SourceAssetCollections[0].SpaceId;
    std::vector<csp::common::String> AssetCollectionIds = { SourceAssetCollections[0].Id };

    bool AssetCollectionsBelongToSameSpace = true;

    for (size_t i = 1; i < SourceAssetCollections.Size(); ++i)
    {
        AssetCollectionsBelongToSameSpace &= SourceAssetCollections[i].SpaceId == SourceSpaceId;
        AssetCollectionIds.emplace_back(SourceAssetCollections[i].Id);
    }

    // Verify we have a valid space ID to copy from.
    if (SourceSpaceId.IsEmpty())
    {
        LogSystem.LogMsg(LogLevel::Error,
            "An asset with no space ID was provided whilst attempting to perform a copy to another space. All assets must have a valid space ID.");

        INVOKE_IF_NOT_NULL(Callback, MakeInvalid<AssetCollectionsResult>());
        return;
    }

    // Verify that all source asset collections belong to the same space. If not, this qualifies as an unsupported operation.
    if (!AssetCollectionsBelongToSameSpace)
    {
        LogSystem.LogMsg(LogLevel::Error, "All asset collections must belong to the same space for a copy operation.");

        INVOKE_IF_NOT_NULL(Callback, MakeInvalid<AssetCollectionsResult>());
        return;
    }

    csp::services::ResponseHandlerPtr ResponseHandler
        = PrototypeAPI->CreateHandler<AssetCollectionsResultCallback, AssetCollectionsCopyResult, void, chs::CopyPrototypesResult>(
            Callback, nullptr, LogSystem);

    auto PrototypeFilters = std::shared_ptr<chs::PrototypeFilters>(new chs::PrototypeFilters);
    PrototypeFilters->SetIds(AssetCollectionIds);
    PrototypeFilters->SetHasGroup(true);

    auto DuplicateGroupPrototypesOptions = std::shared_ptr<chs::DuplicateGroupPrototypesOptions>(new chs::DuplicateGroupPrototypesOptions);
    DuplicateGroupPrototypesOptions->SetOriginalGroupId(SourceSpaceId);
    DuplicateGroupPrototypesOptions->SetNewGroupId(DestSpaceId);
    DuplicateGroupPrototypesOptions->SetAdditionalFilters(PrototypeFilters);
    DuplicateGroupPrototypesOptions->SetAsyncCall(CopyAsync);
    DuplicateGroupPrototypesOptions->SetIncludeMusubiGeneratedAssets(true);

    // Use `GET /api/v1/prototypes` and only pass asset collection IDs
    static_cast<chs::PrototypeApi*>(PrototypeAPI)
        ->prototypesGroup_ownedOriginalGroupIdDuplicateNewGroupIdPost(
            {
                SourceSpaceId, // originalGroupId
                DestSpaceId, // newGroupId
                DuplicateGroupPrototypesOptions // RequestBody
            },
            ResponseHandler, // ResponseHandler
            csp::common::CancellationToken::Dummy() // CancellationToken
        );
}

void AssetSystem::GetAssetCollectionById(const String& AssetCollectionId, AssetCollectionResultCallback Callback)
{
    services::ResponseHandlerPtr ResponseHandler
        = PrototypeAPI->CreateHandler<AssetCollectionResultCallback, AssetCollectionResult, void, chs::PrototypeDto>(Callback, nullptr, LogSystem);

    static_cast<chs::PrototypeApi*>(PrototypeAPI)->prototypesIdGet({ AssetCollectionId }, ResponseHandler);
}

async::task<AssetCollectionResult> AssetSystem::GetAssetCollectionById(const csp::common::String& AssetCollectionId)
{
    async::event_task<AssetCollectionResult> OnCompleteEvent;
    async::task<AssetCollectionResult> OnCompleteTask = OnCompleteEvent.get_task();

    services::ResponseHandlerPtr ResponseHandler
        = PrototypeAPI->CreateHandler<AssetCollectionResultCallback, AssetCollectionResult, void, chs::PrototypeDto>(
            [](const AssetCollectionResult&) { }, nullptr, LogSystem, web::EResponseCodes::ResponseOK, std::move(OnCompleteEvent));

    static_cast<chs::PrototypeApi*>(PrototypeAPI)->prototypesIdGet({ AssetCollectionId }, ResponseHandler);

    return OnCompleteTask;
}

void AssetSystem::GetAssetCollectionByName(const String& AssetCollectionName, AssetCollectionResultCallback Callback)
{
    services::ResponseHandlerPtr ResponseHandler
        = PrototypeAPI->CreateHandler<AssetCollectionResultCallback, AssetCollectionResult, void, chs::PrototypeDto>(Callback, nullptr, LogSystem);

    static_cast<chs::PrototypeApi*>(PrototypeAPI)->prototypesNameNameGet({ AssetCollectionName }, ResponseHandler);
}

void AssetSystem::FindAssetCollections(const Optional<Array<String>>& Ids, const Optional<String>& ParentId, const Optional<Array<String>>& Names,
    const Optional<Array<EAssetCollectionType>>& Types, const Optional<Array<String>>& Tags, const Optional<Array<String>>& SpaceIds,
    const Optional<int>& ResultsSkipNumber, const Optional<int>& ResultsMaxNumber, AssetCollectionsResultCallback Callback)
{
    typedef std::optional<std::vector<String>> StringVec;

    StringVec PrototypeIds = Convert(Ids);
    std::optional<String> ParentPrototypeId = Convert(ParentId);
    StringVec PrototypeNames = Convert(Names);

    StringVec PrototypeTypes;

    if (Types.HasValue())
    {
        std::vector<String> Vals;

        for (size_t i = 0; i < Types->Size(); ++i)
        {
            Vals.push_back(ConvertAssetCollectionTypeToString(Types->operator[](i)));
        }

        PrototypeTypes = std::move(Vals);
    }

    StringVec PrototypeTags = Convert(Tags);
    StringVec GroupIds = Convert(SpaceIds);

    int32_t Skip = ResultsSkipNumber.HasValue() ? *ResultsSkipNumber : DEFAULT_SKIP_NUMBER;
    int32_t Limit = ResultsMaxNumber.HasValue() ? *ResultsMaxNumber : DEFAULT_RESULT_MAX_NUMBER;

    services::ResponseHandlerPtr ResponseHandler
        = PrototypeAPI->CreateHandler<AssetCollectionsResultCallback, AssetCollectionsResult, void, services::DtoArray<chs::PrototypeDto>>(
            Callback, nullptr, LogSystem);

    static_cast<chs::PrototypeApi*>(PrototypeAPI)
        ->prototypesGet(
            {
                PrototypeTags, // Tags
                std::nullopt, // ExcludedTags
                std::nullopt, // TagsAll
                PrototypeIds, // Ids
                PrototypeNames, // Names
                std::nullopt, // PartialNames
                std::nullopt, // ExcludedIds
                std::nullopt, // PointOfInterestIds
                ParentPrototypeId, // ParentId
                GroupIds, // GroupIds
                PrototypeTypes, // Types
                std::nullopt, // HasGroup
                std::nullopt, // CreatedBy
                std::nullopt, // CreatedAfter
                std::nullopt, // PrototypeOwnerIds
                std::nullopt, // ReadAccessFilters
                std::nullopt, // WriteAccessFilters
                std::nullopt, // ExcludedTypes
                std::nullopt, // Scope
                Skip, // Skip
                Limit, // Limit
                std::nullopt, // SortBy
                std::nullopt // SortDirection
            },
            ResponseHandler);
}

async::task<AssetCollectionsResult> AssetSystem::FindAssetCollections(const csp::common::Optional<csp::common::Array<csp::common::String>>& Ids,
    const csp::common::Optional<csp::common::String>& ParentId, const csp::common::Optional<csp::common::Array<csp::common::String>>& Names,
    const csp::common::Optional<csp::common::Array<EAssetCollectionType>>& Types,
    const csp::common::Optional<csp::common::Array<csp::common::String>>& Tags,
    const csp::common::Optional<csp::common::Array<csp::common::String>>& SpaceIds, const csp::common::Optional<int>& ResultsSkipNumber,
    const csp::common::Optional<int>& ResultsMaxNumber)
{
    async::event_task<AssetCollectionsResult> OnCompleteEvent;
    async::task<AssetCollectionsResult> OnCompleteTask = OnCompleteEvent.get_task();

    typedef std::optional<std::vector<String>> StringVec;

    StringVec PrototypeIds = Convert(Ids);
    std::optional<String> ParentPrototypeId = Convert(ParentId);
    StringVec PrototypeNames = Convert(Names);

    StringVec PrototypeTypes;

    if (Types.HasValue())
    {
        std::vector<String> Vals;

        for (size_t i = 0; i < Types->Size(); ++i)
        {
            Vals.push_back(ConvertAssetCollectionTypeToString(Types->operator[](i)));
        }

        PrototypeTypes = std::move(Vals);
    }

    StringVec PrototypeTags = Convert(Tags);
    StringVec GroupIds = Convert(SpaceIds);

    int32_t Skip = ResultsSkipNumber.HasValue() ? *ResultsSkipNumber : DEFAULT_SKIP_NUMBER;
    int32_t Limit = ResultsMaxNumber.HasValue() ? *ResultsMaxNumber : DEFAULT_RESULT_MAX_NUMBER;

    services::ResponseHandlerPtr ResponseHandler
        = PrototypeAPI->CreateHandler<AssetCollectionsResultCallback, AssetCollectionsResult, void, services::DtoArray<chs::PrototypeDto>>(
            [](const AssetCollectionsResult&) { }, nullptr, LogSystem, web::EResponseCodes::ResponseOK, std::move(OnCompleteEvent));

    static_cast<chs::PrototypeApi*>(PrototypeAPI)
        ->prototypesGet(
            {
                PrototypeTags, // Tags
                std::nullopt, // ExcludedTags
                std::nullopt, // TagsAll
                PrototypeIds, // Ids
                PrototypeNames, // Names
                std::nullopt, // PartialNames
                std::nullopt, // ExcludedIds
                std::nullopt, // PointOfInterestIds
                ParentPrototypeId, // ParentId
                GroupIds, // GroupIds
                PrototypeTypes, // Types
                std::nullopt, // HasGroup
                std::nullopt, // CreatedBy
                std::nullopt, // CreatedAfter
                std::nullopt, // PrototypeOwnerIds
                std::nullopt, // ReadAccessFilters
                std::nullopt, // WriteAccessFilters
                std::nullopt, // ExcludedTypes
                std::nullopt, // Scope
                Skip, // Skip
                Limit, // Limit
                std::nullopt, // SortBy
                std::nullopt // SortDirection
            },
            ResponseHandler);

    return OnCompleteTask;
}

void AssetSystem::UpdateAssetCollectionMetadata(const AssetCollection& AssetCollection, const Map<String, String>& NewMetadata,
    const Optional<Array<String>>& Tags, AssetCollectionResultCallback Callback)
{
    auto PrototypeInfo = CreatePrototypeDto(AssetCollection.SpaceId, AssetCollection.ParentId, AssetCollection.Name, NewMetadata,
        AssetCollection.Type, Tags.HasValue() ? Tags : AssetCollection.Tags);

    services::ResponseHandlerPtr ResponseHandler
        = PrototypeAPI->CreateHandler<AssetCollectionResultCallback, AssetCollectionResult, void, chs::PrototypeDto>(Callback, nullptr, LogSystem);

    static_cast<chs::PrototypeApi*>(PrototypeAPI)->prototypesIdPut({ AssetCollection.Id, PrototypeInfo }, ResponseHandler);
}

async::task<AssetCollectionResult> AssetSystem::UpdateAssetCollectionMetadata(const AssetCollection& AssetCollection,
    const csp::common::Map<csp::common::String, csp::common::String>& NewMetadata,
    const csp::common::Optional<csp::common::Array<csp::common::String>>& Tags)
{
    async::event_task<AssetCollectionResult> OnCompleteEvent;
    async::task<AssetCollectionResult> OnCompleteTask = OnCompleteEvent.get_task();

    auto PrototypeInfo = CreatePrototypeDto(AssetCollection.SpaceId, AssetCollection.ParentId, AssetCollection.Name, NewMetadata,
        AssetCollection.Type, Tags.HasValue() ? Tags : AssetCollection.Tags);

    services::ResponseHandlerPtr ResponseHandler
        = PrototypeAPI->CreateHandler<AssetCollectionResultCallback, AssetCollectionResult, void, chs::PrototypeDto>(
            [](const AssetCollectionResult&) { }, nullptr, LogSystem, web::EResponseCodes::ResponseOK, std::move(OnCompleteEvent));

    static_cast<chs::PrototypeApi*>(PrototypeAPI)->prototypesIdPut({ AssetCollection.Id, PrototypeInfo }, ResponseHandler);

    return OnCompleteTask;
}

void AssetSystem::GetAssetCollectionCount(const csp::common::Optional<csp::common::Array<csp::common::String>>& Ids,
    const csp::common::Optional<csp::common::String>& ParentId, const csp::common::Optional<csp::common::Array<csp::common::String>>& Names,
    const csp::common::Optional<csp::common::Array<EAssetCollectionType>>& Types,
    const csp::common::Optional<csp::common::Array<csp::common::String>>& Tags,
    const csp::common::Optional<csp::common::Array<csp::common::String>>& SpaceIds, csp::systems::AssetCollectionCountResultCallback Callback)
{
    std::optional<std::vector<String>> PrototypeIds = Convert(Ids);
    std::optional<String> ParentPrototypeId = Convert(ParentId);
    std::optional<std::vector<String>> PrototypeNames = Convert(Names);
    std::optional<std::vector<String>> PrototypeTypes;

    if (Types.HasValue())
    {
        std::vector<String> Vals;

        for (size_t i = 0; i < Types->Size(); ++i)
        {
            Vals.push_back(ConvertAssetCollectionTypeToString(Types->operator[](i)));
        }

        PrototypeTypes = std::move(Vals);
    }

    std::optional<std::vector<String>> PrototypeTags = Convert(Tags);
    std::optional<std::vector<String>> GroupIds = Convert(SpaceIds);

    services::ResponseHandlerPtr ResponseHandler = PrototypeAPI->CreateHandler<csp::systems::AssetCollectionCountResultCallback,
        csp::systems::AssetCollectionCountResult, void, services::DtoArray<chs::PrototypeDto>>(Callback, nullptr, LogSystem);

    static_cast<chs::PrototypeApi*>(PrototypeAPI)
        ->prototypesCountGet(
            {
                PrototypeTags, // Tags
                std::nullopt, // ExcludedTags
                std::nullopt, // TagsAll
                PrototypeIds, // Ids
                PrototypeNames, // Names
                std::nullopt, // PartialNames
                std::nullopt, // ExcludedIds
                std::nullopt, // PointOfInterestIds
                ParentPrototypeId, // ParentId
                GroupIds, // GroupIds
                PrototypeTypes, // Types
                std::nullopt, // HasGroup
                std::nullopt, // CreatedBy
                std::nullopt, // CreatedAfter
                std::nullopt, // PrototypeOwnerIds
                std::nullopt, // ReadAccessFilters
                std::nullopt, // WriteAccessFilters
                std::nullopt, // ExcludedTypes
                std::nullopt // Scope
            },
            ResponseHandler);
}

void AssetSystem::CreateAsset(const AssetCollection& AssetCollection, const String& Name, const Optional<String>& ThirdPartyPackagedAssetIdentifier,
    const Optional<EThirdPartyPlatform>& ThirdPartyPlatform, EAssetType Type, AssetResultCallback Callback)
{
    auto AssetInfo = std::make_shared<chs::AssetDetailDto>();
    AssetInfo->SetName(Name);
    String InAddressableId;

    if (ThirdPartyPackagedAssetIdentifier.HasValue() || ThirdPartyPlatform.HasValue())
    {
        if (ThirdPartyPackagedAssetIdentifier.HasValue() && ThirdPartyPlatform.HasValue())
        {
            InAddressableId = StringFormat("%s|%d", ThirdPartyPackagedAssetIdentifier->c_str(), static_cast<int>(*ThirdPartyPlatform));
        }
        else if (ThirdPartyPackagedAssetIdentifier.HasValue())
        {
            InAddressableId = StringFormat("%s|%d", ThirdPartyPackagedAssetIdentifier->c_str(), static_cast<int>(EThirdPartyPlatform::None));
        }
        else if (ThirdPartyPlatform.HasValue())
        {
            InAddressableId = StringFormat("%s|%d", "", static_cast<int>(*ThirdPartyPlatform));
        }

        // TODO: CHS naming refactor planned for AssetDetailDto.m_AddressableId, becoming AssetDetailDto.m_ThirdPartyReferenceId
        AssetInfo->SetAddressableId(InAddressableId);
    }

    AssetInfo->SetAssetType(ConvertAssetTypeToString(Type));

    // TODO: Move this to a separate function when we have some different values than DEFAULT
    std::vector<String> Styles;
    const auto DefaultStyle = "Default";
    Styles.push_back(DefaultStyle);
    AssetInfo->SetStyle(Styles);

    // TODO: Move this to a separate function when we have some different values than DEFAULT
    std::vector<String> Platform;
    const auto DefaultPlatform = "Default";
    Platform.push_back(DefaultPlatform);
    AssetInfo->SetSupportedPlatforms(Platform);

    services::ResponseHandlerPtr ResponseHandler = AssetDetailAPI->CreateHandler<AssetResultCallback, AssetResult, void, chs::AssetDetailDto>(
        Callback, nullptr, LogSystem, web::EResponseCodes::ResponseCreated);

    static_cast<chs::AssetDetailApi*>(AssetDetailAPI)->prototypesPrototypeIdAsset_detailsPost({ AssetCollection.Id, AssetInfo }, ResponseHandler);
}

async::task<AssetResult> AssetSystem::CreateAsset(const AssetCollection& AssetCollection, const csp::common::String& Name,
    const csp::common::Optional<csp::common::String>& ThirdPartyPackagedAssetIdentifier,
    const csp::common::Optional<csp::systems::EThirdPartyPlatform>& ThirdPartyPlatform, EAssetType Type)
{
    async::event_task<AssetResult> OnCompleteEvent;
    async::task<AssetResult> OnCompleteTask = OnCompleteEvent.get_task();

    auto AssetInfo = std::make_shared<chs::AssetDetailDto>();
    AssetInfo->SetName(Name);
    String InAddressableId;

    if (ThirdPartyPackagedAssetIdentifier.HasValue() || ThirdPartyPlatform.HasValue())
    {
        if (ThirdPartyPackagedAssetIdentifier.HasValue() && ThirdPartyPlatform.HasValue())
        {
            InAddressableId = StringFormat("%s|%d", ThirdPartyPackagedAssetIdentifier->c_str(), static_cast<int>(*ThirdPartyPlatform));
        }
        else if (ThirdPartyPackagedAssetIdentifier.HasValue())
        {
            InAddressableId = StringFormat("%s|%d", ThirdPartyPackagedAssetIdentifier->c_str(), static_cast<int>(EThirdPartyPlatform::None));
        }
        else if (ThirdPartyPlatform.HasValue())
        {
            InAddressableId = StringFormat("%s|%d", "", static_cast<int>(*ThirdPartyPlatform));
        }

        // TODO: CHS naming refactor planned for AssetDetailDto.m_AddressableId, becoming AssetDetailDto.m_ThirdPartyReferenceId
        AssetInfo->SetAddressableId(InAddressableId);
    }

    AssetInfo->SetAssetType(ConvertAssetTypeToString(Type));

    // TODO: Move this to a separate function when we have some different values than DEFAULT
    std::vector<String> Styles;
    const auto DefaultStyle = "Default";
    Styles.push_back(DefaultStyle);
    AssetInfo->SetStyle(Styles);

    // TODO: Move this to a separate function when we have some different values than DEFAULT
    std::vector<String> Platform;
    const auto DefaultPlatform = "Default";
    Platform.push_back(DefaultPlatform);
    AssetInfo->SetSupportedPlatforms(Platform);

    services::ResponseHandlerPtr ResponseHandler = AssetDetailAPI->CreateHandler<AssetResultCallback, AssetResult, void, chs::AssetDetailDto>(
        [](const AssetResult&) { }, nullptr, LogSystem, web::EResponseCodes::ResponseCreated, std::move(OnCompleteEvent));

    static_cast<chs::AssetDetailApi*>(AssetDetailAPI)->prototypesPrototypeIdAsset_detailsPost({ AssetCollection.Id, AssetInfo }, ResponseHandler);

    return OnCompleteTask;
}

void AssetSystem::UpdateAsset(const Asset& Asset, AssetResultCallback Callback)
{
    auto AssetInfo = std::make_shared<chs::AssetDetailDto>();
    AssetInfo->SetName(Asset.Name);
    AssetInfo->SetLanguageCode(Asset.LanguageCode);
    AssetInfo->SetStyle(Convert(Asset.Styles));

    // TODO: Move this to a separate function when we have some different values than DEFAULT
    std::vector<String> Platform;
    const auto DefaultPlatform = "Default";
    Platform.push_back(DefaultPlatform);
    AssetInfo->SetSupportedPlatforms(Platform);

    if (!Asset.ExternalUri.IsEmpty() && !Asset.ExternalMimeType.IsEmpty())
    {
        AssetInfo->SetExternalUri(Asset.ExternalUri);
        AssetInfo->SetExternalMimeType(Asset.ExternalMimeType);
    }

    AssetInfo->SetAddressableId(
        StringFormat("%s|%d", Asset.ThirdPartyPackagedAssetIdentifier.c_str(), static_cast<int>(Asset.ThirdPartyPlatformType)));

    AssetInfo->SetAssetType(ConvertAssetTypeToString(Asset.Type));
    services::ResponseHandlerPtr ResponseHandler = AssetDetailAPI->CreateHandler<AssetResultCallback, AssetResult, void, chs::AssetDetailDto>(
        Callback, nullptr, LogSystem, web::EResponseCodes::ResponseCreated);
    static_cast<chs::AssetDetailApi*>(AssetDetailAPI)
        ->prototypesPrototypeIdAsset_detailsAssetDetailIdPut({ Asset.AssetCollectionId, Asset.Id, AssetInfo }, ResponseHandler);
}

void AssetSystem::DeleteAsset(const AssetCollection& AssetCollection, const Asset& Asset, NullResultCallback Callback)
{
    DeleteAssetById(AssetCollection.Id, Asset.Id, Callback);
}

async::task<NullResult> AssetSystem::DeleteAsset(const AssetCollection& AssetCollection, const Asset& Asset)
{
    std::shared_ptr<async::event_task<NullResult>> OnCompleteEvent = std::make_shared<async::event_task<NullResult>>();
    async::task<NullResult> OnCompleteTask = OnCompleteEvent->get_task();

    DeleteAssetById(AssetCollection.Id, Asset.Id,
        [OnCompleteEvent](const NullResult& Result)
        {
            if (Result.GetResultCode() == EResultCode::Success || Result.GetResultCode() == EResultCode::Failed)
            {
                OnCompleteEvent->set(Result);
            }
        });

    return OnCompleteTask;
}

void AssetSystem::GetAssetsInCollection(const AssetCollection& AssetCollection, AssetsResultCallback Callback)
{
    std::vector<String> PrototypeIds = { AssetCollection.Id };

    services::ResponseHandlerPtr ResponseHandler
        = AssetDetailAPI->CreateHandler<AssetsResultCallback, AssetsResult, void, services::DtoArray<chs::AssetDetailDto>>(
            Callback, nullptr, LogSystem);

    static_cast<chs::AssetDetailApi*>(AssetDetailAPI)
        ->prototypesAsset_detailsGet(
            {
                std::nullopt, // Ids
                std::nullopt, // SupportedPlatforms
                std::nullopt, // AssetTypes
                std::nullopt, // Styles
                std::nullopt, // Names
                std::nullopt, // CreatedAfter
                PrototypeIds, // PrototypeIds
                std::nullopt, // PrototypeNames
                std::nullopt, // PrototypeParentNames
                std::nullopt, // Tags
                std::nullopt, // ExcludedTags
                std::nullopt, // TagsAll
                std::nullopt // Scope
            },
            ResponseHandler);
}

void AssetSystem::GetAssetById(const String& AssetCollectionId, const String& AssetId, AssetResultCallback Callback)
{
    services::ResponseHandlerPtr ResponseHandler
        = AssetDetailAPI->CreateHandler<AssetResultCallback, AssetResult, void, chs::AssetDetailDto>(Callback, nullptr, LogSystem);

    static_cast<chs::AssetDetailApi*>(AssetDetailAPI)
        ->prototypesPrototypeIdAsset_detailsAssetDetailIdGet({ AssetCollectionId, AssetId }, ResponseHandler);
}

void AssetSystem::GetAssetsByCriteria(const Array<String>& AssetCollectionIds, const Optional<Array<String>>& AssetIds,
    const Optional<Array<String>>& AssetNames, const Optional<Array<EAssetType>>& AssetTypes, AssetsResultCallback Callback)
{
    if (AssetCollectionIds.IsEmpty())
    {
        LogSystem.LogMsg(LogLevel::Error, "You have to provide at least one AssetCollectionId");

        INVOKE_IF_NOT_NULL(Callback, MakeInvalid<AssetsResult>());

        return;
    }

    std::vector<String> PrototypeIds;
    PrototypeIds.reserve(AssetCollectionIds.Size());

    for (size_t idx = 0; idx < AssetCollectionIds.Size(); ++idx)
    {
        PrototypeIds.push_back(AssetCollectionIds[idx]);
    }

    std::optional<std::vector<String>> AssetDetailIds;

    if (AssetIds.HasValue())
    {
        AssetDetailIds.emplace(std::vector<String>());
        AssetDetailIds->reserve(AssetIds->Size());

        for (size_t idx = 0; idx < AssetIds->Size(); ++idx)
        {
            AssetDetailIds->push_back({ (*AssetIds)[idx] });
        }
    }

    std::optional<std::vector<String>> AssetDetailNames;

    if (AssetNames.HasValue())
    {
        AssetDetailNames.emplace(std::vector<String>());
        AssetDetailNames->reserve(AssetNames->Size());

        for (size_t idx = 0; idx < AssetNames->Size(); ++idx)
        {
            AssetDetailNames->push_back((*AssetNames)[idx]);
        }
    }

    std::optional<std::vector<String>> AssetDetailTypes;

    if (AssetTypes.HasValue())
    {
        AssetDetailTypes.emplace(std::vector<String>());
        AssetDetailTypes->reserve(AssetTypes->Size());

        for (size_t idx = 0; idx < AssetTypes->Size(); ++idx)
        {
            AssetDetailTypes->push_back(ConvertAssetTypeToString((*AssetTypes)[idx]));
        }
    }

    services::ResponseHandlerPtr ResponseHandler
        = AssetDetailAPI->CreateHandler<AssetsResultCallback, AssetsResult, void, services::DtoArray<chs::AssetDetailDto>>(
            Callback, nullptr, LogSystem);

    static_cast<chs::AssetDetailApi*>(AssetDetailAPI)
        ->prototypesAsset_detailsGet(
            {
                AssetDetailIds, // Ids
                std::nullopt, // SupportedPlatforms
                AssetDetailTypes, // AssetTypes
                std::nullopt, // Styles
                AssetDetailNames, // Names
                std::nullopt, // CreatedAfter
                PrototypeIds, // PrototypeIds
                std::nullopt, // PrototypeNames
                std::nullopt, // PrototypeParentNames
                std::nullopt, // Tags
                std::nullopt, // ExcludedTags
                std::nullopt, // TagsAll
                std::nullopt // Scope
            },
            ResponseHandler);
}

async::task<AssetsResult> AssetSystem::GetAssetsByCriteria(const csp::common::Array<csp::common::String>& AssetCollectionIds,
    const csp::common::Optional<csp::common::Array<csp::common::String>>& AssetIds,
    const csp::common::Optional<csp::common::Array<csp::common::String>>& AssetNames,
    const csp::common::Optional<csp::common::Array<EAssetType>>& AssetTypes)
{
    async::event_task<AssetsResult> OnCompleteEvent;
    async::task<AssetsResult> OnCompleteTask = OnCompleteEvent.get_task();

    if (AssetCollectionIds.IsEmpty())
    {
        OnCompleteEvent.set_exception(std::make_exception_ptr(
            csp::common::continuations::ResultException("You have to provide at least one AssetCollectionId", MakeInvalid<AssetsResult>())));

        return OnCompleteTask;
    }

    std::vector<String> PrototypeIds;
    PrototypeIds.reserve(AssetCollectionIds.Size());

    for (size_t idx = 0; idx < AssetCollectionIds.Size(); ++idx)
    {
        PrototypeIds.push_back(AssetCollectionIds[idx]);
    }

    std::optional<std::vector<String>> AssetDetailIds;

    if (AssetIds.HasValue())
    {
        AssetDetailIds.emplace(std::vector<String>());
        AssetDetailIds->reserve(AssetIds->Size());

        for (size_t idx = 0; idx < AssetIds->Size(); ++idx)
        {
            AssetDetailIds->push_back({ (*AssetIds)[idx] });
        }
    }

    std::optional<std::vector<String>> AssetDetailNames;

    if (AssetNames.HasValue())
    {
        AssetDetailNames.emplace(std::vector<String>());
        AssetDetailNames->reserve(AssetNames->Size());

        for (size_t idx = 0; idx < AssetNames->Size(); ++idx)
        {
            AssetDetailNames->push_back((*AssetNames)[idx]);
        }
    }

    std::optional<std::vector<String>> AssetDetailTypes;

    if (AssetTypes.HasValue())
    {
        AssetDetailTypes.emplace(std::vector<String>());
        AssetDetailTypes->reserve(AssetTypes->Size());

        for (size_t idx = 0; idx < AssetTypes->Size(); ++idx)
        {
            AssetDetailTypes->push_back(ConvertAssetTypeToString((*AssetTypes)[idx]));
        }
    }

    services::ResponseHandlerPtr ResponseHandler
        = AssetDetailAPI->CreateHandler<AssetsResultCallback, AssetsResult, void, services::DtoArray<chs::AssetDetailDto>>(
            [](const AssetsResult&) { }, nullptr, LogSystem, web::EResponseCodes::ResponseOK, std::move(OnCompleteEvent));

    static_cast<chs::AssetDetailApi*>(AssetDetailAPI)
        ->prototypesAsset_detailsGet(
            {
                AssetDetailIds, // Ids
                std::nullopt, // SupportedPlatforms
                AssetDetailTypes, // AssetTypes
                std::nullopt, // Styles
                AssetDetailNames, // Names
                std::nullopt, // CreatedAfter
                PrototypeIds, // PrototypeIds
                std::nullopt, // PrototypeNames
                std::nullopt, // PrototypeParentNames
                std::nullopt, // Tags
                std::nullopt, // ExcludedTags
                std::nullopt, // TagsAll
                std::nullopt // Scope
            },
            ResponseHandler);

    return OnCompleteTask;
}

void AssetSystem::GetAssetsByCollectionIds(const Array<String>& AssetCollectionIds, AssetsResultCallback Callback)
{
    if (AssetCollectionIds.IsEmpty())
    {
        LogSystem.LogMsg(LogLevel::Error, "You have to provide at least one AssetCollectionId");

        INVOKE_IF_NOT_NULL(Callback, MakeInvalid<AssetsResult>());

        return;
    }

    std::vector<String> Ids;

    for (size_t i = 0; i < AssetCollectionIds.Size(); ++i)
    {
        Ids.push_back(AssetCollectionIds[i]);
    }

    services::ResponseHandlerPtr ResponseHandler
        = AssetDetailAPI->CreateHandler<AssetsResultCallback, AssetsResult, void, services::DtoArray<chs::AssetDetailDto>>(
            Callback, nullptr, LogSystem);

    // Use `GET /api/v1/prototypes/asset-details` and only pass asset collection IDs
    static_cast<chs::AssetDetailApi*>(AssetDetailAPI)
        ->prototypesAsset_detailsGet(
            {
                std::nullopt, // Ids
                std::nullopt, // SupportedPlatforms
                std::nullopt, // AssetTypes
                std::nullopt, // Styles
                std::nullopt, // Names
                std::nullopt, // CreatedAfter
                Ids, // PrototypeIds
                std::nullopt, // PrototypeNames
                std::nullopt, // PrototypeParentNames
                std::nullopt, // Tags
                std::nullopt, // ExcludedTags
                std::nullopt, // TagsAll
                std::nullopt // Scope
            },
            ResponseHandler);
}

void AssetSystem::UploadAssetData(
    const AssetCollection& AssetCollection, const Asset& Asset, const AssetDataSource& AssetDataSource, UriResultCallback Callback)
{
    UploadAssetDataEx(AssetCollection, Asset, AssetDataSource, CancellationToken::Dummy(), Callback);
}

void AssetSystem::UploadAssetDataEx(const AssetCollection& AssetCollection, const Asset& Asset, const AssetDataSource& AssetDataSource,
    CancellationToken& CancellationToken, UriResultCallback Callback)
{
    if (Asset.Name.IsEmpty())
    {
        INVOKE_IF_NOT_NULL(Callback, MakeInvalid<UriResult>());

        return;
    }

    auto FormFile = std::make_shared<web::HttpPayload>();
    AssetDataSource.SetUploadContent(WebClient, FormFile.get(), Asset);

    UriResultCallback InternalCallback = [&LogSystem = LogSystem, Callback, Asset](const UriResult& Result)
    {
        if (Result.GetFailureReason() != ERequestFailureReason::None)
        {
            LogSystem.LogMsg(csp::common::LogLevel::Error, String("Asset with Id %s has failed to upload").c_str());
        }

        INVOKE_IF_NOT_NULL(Callback, Result);
    };

    services::ResponseHandlerPtr ResponseHandler = AssetDetailAPI->CreateHandler<UriResultCallback, UriResult, void, services::NullDto>(
        InternalCallback, nullptr, LogSystem, web::EResponseCodes::ResponseOK);

    static_cast<chs::AssetDetailApi*>(AssetDetailAPI)
        ->prototypesPrototypeIdAsset_detailsAssetDetailIdBlobPost(
            { AssetCollection.Id, Asset.Id, std::nullopt, FormFile }, ResponseHandler, CancellationToken);
}

async::task<UriResult> AssetSystem::UploadAssetDataEx(const AssetCollection& AssetCollection, const Asset& Asset,
    const AssetDataSource& AssetDataSource, csp::common::CancellationToken& CancellationToken)
{
    async::event_task<UriResult> OnCompleteEvent;
    async::task<UriResult> OnCompleteTask = OnCompleteEvent.get_task();

    if (Asset.Name.IsEmpty())
    {
        OnCompleteEvent.set_exception(
            std::make_exception_ptr(csp::common::continuations::ResultException("Asset name cannot be empty", MakeInvalid<UriResult>())));

        return OnCompleteTask;
    }

    auto FormFile = std::make_shared<web::HttpPayload>();
    AssetDataSource.SetUploadContent(WebClient, FormFile.get(), Asset);

    services::ResponseHandlerPtr ResponseHandler = AssetDetailAPI->CreateHandler<UriResultCallback, UriResult, void, services::NullDto>(
        [](const UriResult&) { }, nullptr, LogSystem, web::EResponseCodes::ResponseOK, std::move(OnCompleteEvent));

    static_cast<chs::AssetDetailApi*>(AssetDetailAPI)
        ->prototypesPrototypeIdAsset_detailsAssetDetailIdBlobPost(
            { AssetCollection.Id, Asset.Id, std::nullopt, FormFile }, ResponseHandler, CancellationToken);

    return OnCompleteTask;
}

void AssetSystem::DownloadAssetData(const Asset& Asset, AssetDataResultCallback Callback)
{
    DownloadAssetDataEx(Asset, CancellationToken::Dummy(), Callback);
}

void AssetSystem::DownloadAssetDataEx(const Asset& Asset, CancellationToken& CancellationToken, AssetDataResultCallback Callback)
{
    services::ResponseHandlerPtr ResponseHandler
        = AssetDetailAPI->CreateHandler<AssetDataResultCallback, AssetDataResult, void, services::AssetFileDto>(Callback, nullptr, LogSystem);

    FileManager->GetFile(Asset.Uri, ResponseHandler, CancellationToken);
}

void AssetSystem::GetAssetDataSize(const Asset& Asset, UInt64ResultCallback Callback)
{
    HTTPHeadersResultCallback InternalCallback = [Callback](const HTTPHeadersResult& Result)
    {
        UInt64Result InternalResult(Result.GetResultCode(), Result.GetHttpResultCode());

        if (Result.GetResultCode() == EResultCode::Success)
        {
            auto& Headers = Result.GetValue();
            auto& ContentLength = Headers["content-length"];
            auto Value = std::strtoull(ContentLength.c_str(), nullptr, 10);
            InternalResult.SetValue(Value);
        }

        INVOKE_IF_NOT_NULL(Callback, InternalResult);
    };

    services::ResponseHandlerPtr ResponseHandler
        = AssetDetailAPI->CreateHandler<HTTPHeadersResultCallback, HTTPHeadersResult, void, services::NullDto>(InternalCallback, nullptr, LogSystem);

    FileManager->GetResponseHeaders(Asset.Uri, ResponseHandler);
}

CSP_ASYNC_RESULT void AssetSystem::GetLODChain(const AssetCollection& AssetCollection, LODChainResultCallback Callback)
{
    auto GetAssetsCallback = [AssetCollection, Callback](const AssetsResult& Result)
    {
        LODChainResult LODResult(Result.GetResultCode(), Result.GetHttpResultCode());

        if (Result.GetResultCode() == EResultCode::Success)
        {
            LODChain Chain = CreateLODChainFromAssets(Result.GetAssets(), AssetCollection.Id);
            LODResult.SetLODChain(std::move(Chain));
        }

        INVOKE_IF_NOT_NULL(Callback, LODResult);
    };

    GetAssetsByCriteria({ AssetCollection.Id }, nullptr, nullptr, Array<EAssetType> { EAssetType::MODEL }, GetAssetsCallback);
}

CSP_ASYNC_RESULT_WITH_PROGRESS void AssetSystem::RegisterAssetToLODChain(
    const AssetCollection& AssetCollection, const Asset& InAsset, int LODLevel, AssetResultCallback Callback)
{
    // GetAssetsByCriteria
    auto GetAssetsCallback = [this, AssetCollection, InAsset, LODLevel, Callback](const AssetsResult& Result)
    {
        if (Result.GetResultCode() == EResultCode::InProgress)
        {
            return;
        }

        if (Result.GetResultCode() == EResultCode::Failed)
        {
            INVOKE_IF_NOT_NULL(Callback, Result);

            return;
        }

        const Array<Asset>& Assets = Result.GetAssets();
        LODChain Chain = CreateLODChainFromAssets(Assets, AssetCollection.Id);

        if (!ValidateNewLODLevelForChain(Chain, LODLevel))
        {
            LogSystem.LogMsg(LogLevel::Error, "LOD level already exists in chain");

            INVOKE_IF_NOT_NULL(Callback, Result);

            return;
        }

        // UpdateAsset
        auto UpdateAssetCallback = [AssetCollection, Callback, Assets](const AssetResult& Result) { INVOKE_IF_NOT_NULL(Callback, Result); };

        // Add new LOD style
        Asset NewAsset = InAsset;
        Array<String> NewStyles(NewAsset.Styles.Size() + 1);

        for (size_t i = 0; i < NewAsset.Styles.Size(); ++i)
        {
            NewStyles[i] = NewAsset.Styles[i];
        }

        NewStyles[NewAsset.Styles.Size()] = CreateLODStyleVar(LODLevel);
        NewAsset.Styles = std::move(NewStyles);

        UpdateAsset(NewAsset, UpdateAssetCallback);
    };

    GetAssetsByCriteria({ InAsset.AssetCollectionId }, nullptr, nullptr, Array<EAssetType> { EAssetType::MODEL }, GetAssetsCallback);
}

void AssetSystem::CreateMaterial(const csp::common::String& Name, const csp::systems::EShaderType ShaderType, const csp::common::String& SpaceId,
    const csp::common::Map<csp::common::String, csp::common::String>& Metadata, const csp::common::Array<csp::common::String>& AssetTags,
    MaterialResultCallback Callback)
{
    // 1. Create asset collection
    auto CreateAssetCollectionCB = [this, Callback, Name, SpaceId, ShaderType](const AssetCollectionResult& CreateAssetCollectionResult)
    {
        if (CreateAssetCollectionResult.GetResultCode() != EResultCode::Success)
        {
            Callback(MaterialResult(CreateAssetCollectionResult.GetResultCode(), CreateAssetCollectionResult.GetHttpResultCode()));
            return;
        }

        // 2. Create asset
        const AssetCollection& CreatedAssetCollection = CreateAssetCollectionResult.GetAssetCollection();

        auto CreateAssetCB = [this, Callback, CreatedAssetCollection, SpaceId, Name, ShaderType](const AssetResult& CreateAssetResult)
        {
            if (CreateAssetResult.GetResultCode() != EResultCode::Success)
            {
                Callback(MaterialResult(CreateAssetResult.GetResultCode(), CreateAssetResult.GetHttpResultCode()));
                return;
            }

            // 3. Upload default material
            Asset CreatedAsset = CreateAssetResult.GetAsset();
            csp::common::String MaterialJson;

            // Create material of the specific derived type.
            Material* NewlyCreatedMaterial = InstantiateMaterialOfType(ShaderType, Name, CreatedAssetCollection.Id, CreatedAsset.Id);

            // Serialse material data.
            SerializeMaterialOfType(ShaderType, NewlyCreatedMaterial, MaterialJson);

            auto UploadMaterialCallback = [Callback, NewlyCreatedMaterial, SpaceId, Name](const UriResult& UploadResult)
            {
                if (UploadResult.GetResultCode() == EResultCode::InProgress)
                {
                    return;
                }

                // 4. Return created material
                MaterialResult FinalResult(UploadResult.GetResultCode(), UploadResult.GetHttpResultCode());
                FinalResult.SetMaterial(NewlyCreatedMaterial);

                Callback(FinalResult);
            };

            CreatedAsset.FileName = CreateUniqueMaterialFileName(Name, SpaceId);

            // Create a new string to prevent const casting
            std::string Buffer(MaterialJson.c_str());

            BufferAssetDataSource AssetData;
            AssetData.SetMimeType("application/json");
            AssetData.Buffer = Buffer.data();
            AssetData.BufferLength = MaterialJson.Length();

            UploadAssetData(CreatedAssetCollection, CreatedAsset, AssetData, UploadMaterialCallback);
        };

        const csp::common::String MaterialAssetName = CreateUniqueMaterialAssetName(Name, SpaceId);

        CreateAsset(CreateAssetCollectionResult.GetAssetCollection(), MaterialAssetName, nullptr, nullptr, EAssetType::MATERIAL, CreateAssetCB);
    };

    const csp::common::String MaterialCollectionName = CreateUniqueMaterialAssetCollectionName(Name, SpaceId);

    // Copy the metadata so we can mutate it (shadowing it).
    // Can just take a value param once the new interop layer lets us do it.
    auto MetadataCopy = Metadata;

    std::optional<String> ConvertedShaderType = ConvertShaderTypeToString(ShaderType);
    if (ConvertedShaderType.has_value())
    {
        // Set the shader type in the material collection metadata - this is required to deserialize a material to the correct type.
        MetadataCopy[MATERIAL_SHADERTYPE_METADATA_KEY] = ConvertedShaderType.value();
    }
    else
    {
        LogSystem.LogMsg(LogLevel::Error, "Specified shader type invalid.");
        INVOKE_IF_NOT_NULL(Callback, MakeInvalid<MaterialResult>());
        return;
    }

    CreateAssetCollection(SpaceId, nullptr, MaterialCollectionName, MetadataCopy, EAssetCollectionType::DEFAULT, AssetTags, CreateAssetCollectionCB);
}

void AssetSystem::UpdateMaterial(const Material& Material, NullResultCallback Callback)
{
    // 1. Get asset collection
    auto GetAssetCollectionCB = [this, &Material, Callback](const AssetCollectionResult& CreateAssetCollectionResult)
    {
        if (CreateAssetCollectionResult.GetResultCode() != EResultCode::Success)
        {
            Callback(NullResult(CreateAssetCollectionResult.GetResultCode(), CreateAssetCollectionResult.GetHttpResultCode()));
            return;
        }

        // 2. Get asset
        const AssetCollection& CreatedAssetCollection = CreateAssetCollectionResult.GetAssetCollection();

        auto GetAssetCB = [this, Callback, &Material, CreatedAssetCollection](const AssetResult& CreateAssetResult)
        {
            if (CreateAssetResult.GetResultCode() != EResultCode::Success)
            {
                Callback(NullResult(CreateAssetResult.GetResultCode(), CreateAssetResult.GetHttpResultCode()));
                return;
            }

            // 3. Upload material
            auto UploadMaterialCallback
                = [Callback](const UriResult& UploadResult) { Callback(NullResult(UploadResult.GetResultCode(), UploadResult.GetHttpResultCode())); };

            csp::common::String MaterialJson;

            // Serialse material data.
            SerializeMaterialOfType(Material.GetShaderType(), &Material, MaterialJson);

            const Asset& CreatedAsset = CreateAssetResult.GetAsset();

            // Create a new string to prevent const casting
            std::string Buffer(MaterialJson.c_str());

            BufferAssetDataSource AssetData;
            AssetData.SetMimeType("application/json");
            AssetData.Buffer = Buffer.data();
            AssetData.BufferLength = MaterialJson.Length();

            UploadAssetData(CreatedAssetCollection, CreatedAsset, AssetData, UploadMaterialCallback);
        };
        GetAssetById(Material.GetMaterialCollectionId(), Material.GetMaterialId(), GetAssetCB);
    };

    GetAssetCollectionById(Material.GetMaterialCollectionId(), GetAssetCollectionCB);
}

void AssetSystem::DeleteMaterial(const Material& Material, NullResultCallback Callback)
{
    // 1. Delete asset
    auto DeleteAssetCB = [this, Callback, &Material](const NullResult& DeleteAssetResult)
    {
        if (DeleteAssetResult.GetResultCode() != EResultCode::Success)
        {
            Callback(NullResult(DeleteAssetResult.GetResultCode(), DeleteAssetResult.GetHttpResultCode()));
            return;
        }

        // 2. Delete asset collection
        auto DeleteAssetCollectionCB = [Callback](const NullResult& DeleteAssetCollectionResult) { Callback(DeleteAssetCollectionResult); };

        DeleteAssetCollectionById(Material.GetMaterialCollectionId(), DeleteAssetCollectionCB);
    };

    DeleteAssetById(Material.GetMaterialCollectionId(), Material.GetMaterialId(), DeleteAssetCB);
}

async::task<MaterialResult> AssetSystem::DownloadMaterial(const MaterialInfo& Info)
{
    auto OnCompleteEvent = std::make_shared<async::event_task<MaterialResult>>();
    auto OnCompleteTask = OnCompleteEvent->get_task();

    DownloadMaterial(Info,
        [OnCompleteEvent, AssetId = Info.MaterialId](const auto& Result)
        {
            if (Result.GetResultCode() == EResultCode::Failed)
            {
                OnCompleteEvent->set_exception(
                    std::make_exception_ptr(std::runtime_error(fmt::format("Failed to download Material: {}", AssetId.c_str()))));
                return;
            }

            if (Result.GetResultCode() == EResultCode::Success)
            {
                OnCompleteEvent->set(Result);
                return;
            }
        });

    return OnCompleteTask;
}

static std::optional<MaterialInfo> MakeMaterialInfo(
    const AssetCollection& AssetCollection, const csp::common::String& AssetId, const csp::common::String& Uri, csp::common::LogSystem& LogSystem);

static std::vector<MaterialInfo> CollectMaterialInfos(
    const csp::common::Array<AssetCollection>& AssetCollections, const csp::common::Array<Asset>& Assets, csp::common::LogSystem& LogSystem)
{
    auto Infos = std::vector<MaterialInfo>();
    Infos.reserve(Assets.Size());

    for (const auto& Asset : Assets)
    {
        if (const auto AssetCollection = std::find_if(std::begin(AssetCollections), std::end(AssetCollections),
                [&](const auto& Collection) { return Collection.Id == Asset.AssetCollectionId; });
            AssetCollection != std::end(AssetCollections))
        {
            if (const auto Info = MakeMaterialInfo(*AssetCollection, Asset.Id, Asset.Uri, LogSystem))
            {
                Infos.push_back(*Info);
            }
        }
        else
        {
            LogSystem.LogMsg(csp::common::LogLevel::Error, "A Material Collection with the specified Id was not found.");
        }
    }

    return Infos;
}

std::function<async::task<MaterialsResult>(const MaterialInfosResult&)> AssetSystem::DownloadAllMaterials()
{
    return [this](const MaterialInfosResult& GetMaterialInfosResult) -> async::task<MaterialsResult>
    {
        const auto& Infos = GetMaterialInfosResult.GetMaterialInfos();

        if (Infos.IsEmpty())
        {
            // There are no material assets in this space
            return async::make_task(MaterialsResult(GetMaterialInfosResult.GetResultCode(), GetMaterialInfosResult.GetHttpResultCode()));
        }

        auto DownloadTasks = std::vector<async::task<MaterialResult>>();
        DownloadTasks.reserve(Infos.Size());

        for (const auto& Info : Infos)
        {
            DownloadTasks.push_back(DownloadMaterial(Info));
        }

        return async::when_all(DownloadTasks)
            .then(
                [&LogSystem = LogSystem](std::vector<async::task<MaterialResult>> DownloadTasks) -> MaterialsResult
                {
                    auto DownloadedMaterials = std::vector<Material*>();
                    DownloadedMaterials.reserve(DownloadTasks.size());

                    for (auto& Task : DownloadTasks)
                    {
                        try
                        {
                            if (auto Result = Task.get().GetMaterial())
                            {
                                DownloadedMaterials.push_back(Result);
                            }
                        }
                        catch (const std::exception& Exception)
                        {
                            LogFormat(LogSystem, csp::common::LogLevel::Error, "AssetSystem::GetMaterials: {}", Exception.what());
                        }
                    }

                    if (DownloadedMaterials.empty())
                    {
                        return MakeInvalid<MaterialsResult>();
                    }

                    auto Materials = csp::common::Array<Material*>(DownloadedMaterials.size());

                    for (size_t i = 0; i < DownloadedMaterials.size(); ++i)
                    {
                        Materials[i] = DownloadedMaterials[i];
                    }

                    auto Result = MaterialsResult(EResultCode::Success, static_cast<uint16_t>(csp::web::EResponseCodes::ResponseOK));
                    Result.SetMaterials(Materials);

                    return Result;
                });
    };
}

async::task<MaterialInfosResult> AssetSystem::GetMaterialInfos(const csp::common::String& SpaceId)
{
    auto FetchMaterialInfos = [this](const AssetCollectionsResult& Result) -> async::task<MaterialInfosResult>
    {
        if (Result.GetResultCode() != EResultCode::Success)
        {
            throw std::runtime_error(fmt::format("FindAssetCollections returned failure response code {}", Result.GetHttpResultCode()));
        }

        const auto& AssetCollections = Result.GetAssetCollections();

        if (AssetCollections.IsEmpty())
        {
            return async::make_task(MaterialInfosResult(Result.GetResultCode(), Result.GetHttpResultCode()));
        }

        auto AssetCollectionIds = csp::common::Array<csp::common::String>(AssetCollections.Size());

        for (size_t i = 0; i < AssetCollections.Size(); ++i)
        {
            AssetCollectionIds[i] = AssetCollections[i].Id;
        }

        return GetAssetsByCriteria(AssetCollectionIds, nullptr, nullptr, csp::common::Array { EAssetType::MATERIAL })
            .then(
                [&LogSystem = LogSystem, AssetCollections](const AssetsResult& GetAssetsResult) -> MaterialInfosResult
                {
                    const auto& Assets = GetAssetsResult.GetAssets();
                    const auto Infos = CollectMaterialInfos(AssetCollections, Assets, LogSystem);

                    if (!Assets.IsEmpty() && Infos.empty())
                    {
                        // There are material assets in this space, but none of them could be resolved
                        return MakeInvalid<MaterialInfosResult>();
                    }

                    return { GetAssetsResult.GetResultCode(), GetAssetsResult.GetHttpResultCode(), Convert(Infos) };
                });
    };

    return FindAssetCollections(nullptr, nullptr, nullptr, nullptr, nullptr, csp::common::Array<csp::common::String> { SpaceId }, nullptr, nullptr)
        .then(std::move(FetchMaterialInfos));
}

void AssetSystem::GetMaterialInfos(const csp::common::String& SpaceId, MaterialInfosResultCallback Callback)
{
    GetMaterialInfos(SpaceId).then(
        [&LogSystem = LogSystem, Callback](async::task<MaterialInfosResult> Result)
        {
            try
            {
                Callback(Result.get());
            }
            catch (const std::exception& Exception)
            {
                LogFormat(LogSystem, csp::common::LogLevel::Error, "AssetSystem::GetMaterialInfos failed: {}", Exception.what());
                Callback(MakeInvalid<MaterialInfosResult>());
            }
            catch (...)
            {
                Callback(MakeInvalid<MaterialInfosResult>());
            }
        });
}

void AssetSystem::GetMaterials(const csp::common::String& SpaceId, MaterialsResultCallback Callback)
{
    GetMaterialInfos(SpaceId)
        .then(DownloadAllMaterials())
        .then(
            [&LogSystem = LogSystem, Callback](async::task<MaterialsResult> Result)
            {
                try
                {
                    Callback(Result.get());
                }
                catch (const std::exception& Exception)
                {
                    LogFormat(LogSystem, csp::common::LogLevel::Error, "AssetSystem::GetMaterials failed: {}", Exception.what());
                    Callback(MakeInvalid<MaterialsResult>());
                }
                catch (...)
                {
                    Callback(MakeInvalid<MaterialsResult>());
                }
            });
}

void AssetSystem::GetMaterialInfo(
    const csp::common::String& AssetCollectionId, const csp::common::String& AssetId, MaterialInfoResultCallback Callback)
{
    // 1. Get asset collection
    auto GetAssetCollectionCB = [this, AssetCollectionId, AssetId, Callback](const AssetCollectionResult& CreateAssetCollectionResult)
    {
        if (CreateAssetCollectionResult.GetResultCode() != EResultCode::Success)
        {
            Callback({ CreateAssetCollectionResult.GetResultCode(), CreateAssetCollectionResult.GetHttpResultCode() });
            return;
        }

        // 2. Get asset
        const AssetCollection& FoundAssetCollection = CreateAssetCollectionResult.GetAssetCollection();

        auto GetAssetCB = [&LogSystem = LogSystem, Callback, FoundAssetCollection](const AssetResult& CreateAssetResult)
        {
            if (CreateAssetResult.GetResultCode() != EResultCode::Success)
            {
                Callback({ CreateAssetResult.GetResultCode(), CreateAssetResult.GetHttpResultCode() });
                return;
            }

            // 3. Resolve the material info
            const Asset& FoundAsset = CreateAssetResult.GetAsset();
            const auto Info = MakeMaterialInfo(FoundAssetCollection, FoundAsset.Id, FoundAsset.Uri, LogSystem);

            if (!Info.has_value())
            {
                INVOKE_IF_NOT_NULL(Callback, MakeInvalid<MaterialInfoResult>());
                return;
            }

            Callback({ CreateAssetResult.GetResultCode(), CreateAssetResult.GetHttpResultCode(), *Info });
        };

        GetAssetById(AssetCollectionId, AssetId, GetAssetCB);
    };

    GetAssetCollectionById(AssetCollectionId, GetAssetCollectionCB);
}

void AssetSystem::GetMaterial(const csp::common::String& AssetCollectionId, const csp::common::String& AssetId, MaterialResultCallback Callback)
{
    GetMaterialInfo(AssetCollectionId, AssetId,
        [this, Callback](const MaterialInfoResult& Result)
        {
            if (Result.GetResultCode() != EResultCode::Success)
            {
                Callback({ Result.GetResultCode(), Result.GetHttpResultCode() });
                return;
            }

            DownloadMaterial(Result.GetMaterialInfo(), Callback);
        });
}

static std::optional<MaterialInfo> MakeMaterialInfo(
    const AssetCollection& AssetCollection, const csp::common::String& AssetId, const csp::common::String& Uri, csp::common::LogSystem& LogSystem)
{
    const auto ShaderType = GetShaderTypeFromMaterialCollection(AssetCollection, LogSystem);

    if (!ShaderType.has_value())
    {
        LogSystem.LogMsg(csp::common::LogLevel::Error, "Error: Material contains an invalid shader type.");
        return { };
    }

    return MaterialInfo {
        Uri,
        *ShaderType,
        AssetCollection.Id,
        AssetId,
    };
}

Material* AssetSystem::ParseMaterial(const MaterialInfo& Info, const BufferAssetDataSource& MaterialData)
{
    if (MaterialData.Buffer == nullptr || MaterialData.BufferLength == 0)
    {
        return nullptr;
    }

    // Copied so that it is null terminated for the json parser, which the buffer makes no promise of being
    const auto SerializedData = csp::common::String(static_cast<const char*>(MaterialData.Buffer), MaterialData.BufferLength);

    return DeserializeMaterial(Info, SerializedData.c_str()).release();
}

Material* AssetSystem::ParseMaterialFromAssetCollection(
    const AssetCollection& AssetCollection, const csp::common::String& AssetId, const BufferAssetDataSource& MaterialData)
{
    // A uri is only needed to fetch the data, which the caller has already done
    const auto UnusedUri = csp::common::String();

    const auto Info = MakeMaterialInfo(AssetCollection, AssetId, UnusedUri, LogSystem);

    if (!Info.has_value())
    {
        return nullptr;
    }

    return ParseMaterial(*Info, MaterialData);
}

void AssetSystem::GetMaterialFromUri(const csp::systems::AssetCollection& AssetCollection, const csp::common::String& AssetId,
    const csp::common::String& Uri, MaterialResultCallback Callback)
{
    const auto Info = MakeMaterialInfo(AssetCollection, AssetId, Uri, LogSystem);

    if (!Info.has_value())
    {
        INVOKE_IF_NOT_NULL(Callback, MakeInvalid<MaterialResult>());
        return;
    }

    DownloadMaterial(*Info, Callback);
}

void AssetSystem::DownloadMaterial(const MaterialInfo& Info, MaterialResultCallback Callback)
{
    auto DownloadMaterialCallback = [&LogSystem = LogSystem, Callback, Info](const AssetDataResult& DownloadResult)
    {
        if (DownloadResult.GetResultCode() != EResultCode::Success)
        {
            Callback(MaterialResult(DownloadResult.GetResultCode(), DownloadResult.GetHttpResultCode()));
            return;
        }

        const char* MaterialData = static_cast<const char*>(DownloadResult.GetData());

        auto DeserializationResult = DeserializeMaterial(Info, MaterialData);

        if (!DeserializationResult)
        {
            LogSystem.LogMsg(csp::common::LogLevel::Error, "Failed to deserialize material");

            INVOKE_IF_NOT_NULL(Callback, MakeInvalid<MaterialResult>());

            return;
        }

        MaterialResult Result(DownloadResult.GetResultCode(), DownloadResult.GetHttpResultCode());
        Result.SetMaterial(DeserializationResult.release());

        Callback(Result);
    };

    Asset Asset;
    Asset.Uri = Info.Uri;

    DownloadAssetData(Asset, DownloadMaterialCallback);
}

void AssetSystem::SetAssetDetailBlobChangedCallback(AssetDetailBlobChangedCallbackHandler Callback)
{
    AssetDetailBlobChangedCallback = Callback;

    RegisterSystemCallback();
}

void AssetSystem::SetMaterialChangedCallback(MaterialChangedCallbackHandler Callback)
{
    MaterialChangedCallback = Callback;

    RegisterSystemCallback();
}

void AssetSystem::RegisterSystemCallback()
{
    if (!EventBusPtr)
    {
        LogSystem.LogMsg(csp::common::LogLevel::Error,
            "Error: Failed to register AssetSystem. NetworkEventBus must be instantiated in the MultiplayerConnection first.");
        return;
    }

    if (!MaterialChangedCallback && !AssetDetailBlobChangedCallback)
    {
        LogSystem.LogMsg(csp::common::LogLevel::Error,
            "Error: Neither MaterialChangedCallback nor AssetDetailBlobChangedCallback were set, not registering AssetSystem to "
            "AssetDetailBlobChanged.\nPlease set either callback before registering.");
        return;
    }

    EventBusPtr->ListenAssetDetailBlobChangedEvent("CSPInternal::AssetSystem",
        [this](const csp::common::AssetDetailBlobChangedNetworkEventData& NetworkEventData)
        { this->OnAssetDetailBlobChangedEvent(NetworkEventData); });
}

void AssetSystem::OnAssetDetailBlobChangedEvent(const csp::common::AssetDetailBlobChangedNetworkEventData& NetworkEventData)
{
    if (!AssetDetailBlobChangedCallback && !MaterialChangedCallback)
    {
        return;
    }

    if (AssetDetailBlobChangedCallback)
    {
        AssetDetailBlobChangedCallback(NetworkEventData);
    }

    if (NetworkEventData.AssetType == systems::EAssetType::MATERIAL && MaterialChangedCallback)
    {
        csp::common::MaterialChangedParams MaterialParams;
        MaterialParams.ChangeType = NetworkEventData.ChangeType;
        MaterialParams.MaterialCollectionId = NetworkEventData.AssetCollectionId;
        MaterialParams.MaterialId = NetworkEventData.AssetId;

        MaterialChangedCallback(MaterialParams);
    }
}

} // namespace csp::systems
