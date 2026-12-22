#include "ConversationSystemInternal.h"
#include "Systems/Conversation/ConversationSystemHelpers.h"

#include "CSP/Systems/Assets/AssetSystem.h"
#include "CSP/Systems/Spaces/SpaceSystem.h"
#include "CSP/Systems/Users/UserSystem.h"
#include "Systems/Spaces/SpaceSystemHelpers.h"

#include "CSP/Common/LoginState.h"
#include "Common/LoginStateData.h"

#include "CSP/Multiplayer/Components/ConversationSpaceComponent.h"
#include "Multiplayer/NetworkEventSerialisation.h"

#include "CallHelpers.h"
#include "Common/Systems/Log/LogFormat.h"
#include "Systems/ResultHelpers.h"

// This is temporary whilst we do the modularisation effort. This file needs rended in two to split the multiplayer/signalR logic from the REST logic.
// Only one of these files should be included.
#include "CSP/Multiplayer/ContinuationUtils.h"
#include "CSP/Systems/ContinuationUtils.h"

#include <fmt/format.h>

namespace csp::systems
{

namespace
{
    void SendConversationEvent(multiplayer::ConversationEventType EventType, const multiplayer::MessageInfo& EventInfo,
        multiplayer::NetworkEventBus* NetworkEventBus, multiplayer::MultiplayerConnection::ErrorCodeCallbackHandler Callback)
    {
        auto EventParams = ConversationSystemHelpers::MessageInfoToReplicatedValueArray(EventType, EventInfo);
        NetworkEventBus->SendNetworkEvent("Conversation", EventParams, Callback);
    }

    // Temp utility function until we adapt the new continuation pattern
    template <class InResultType, class OutResultType>
    bool HandleConversationResult(const InResultType& Result, const char* ErrorMessage, std::function<void(const OutResultType&)> FailCallback,
        csp::common::LogSystem& LogSystem)
    {
        if (Result.GetResultCode() == EResultCode::InProgress)
        {
            return false;
        }

        if (Result.GetResultCode() == EResultCode::Failed)
        {
            LogFormat(LogSystem, csp::common::LogLevel::Error, "{}ResCode: {}, HttpResCode: {}", ErrorMessage, (int)Result.GetResultCode(),
                Result.GetHttpResultCode());

            const OutResultType InternalResult(Result.GetResultCode(), Result.GetHttpResultCode());
            INVOKE_IF_NOT_NULL(FailCallback, InternalResult);
            return false;
        }

        return true;
    }

    bool EnsureUserHasPermission(
        const common::String& UserId, const common::String& ConversationUserId, bool IsConversation, csp::common::LogSystem& LogSystem)
    {
        if (UserId != ConversationUserId)
        {
            if (IsConversation)
            {
                LogSystem.LogMsg(csp::common::LogLevel::Error, "User does not have permission to modify this conversation.");
            }
            else
            {
                LogSystem.LogMsg(csp::common::LogLevel::Error, "User does not have permission to modify this message.");
            }

            return false;
        }

        return true;
    }

    std::function<AssetCollectionResult(const AssetCollectionResult& Result)> ValidateMessageAssetCollection(common::String ConversationId)
    {
        return [ConversationId](const AssetCollectionResult& Result)
        {
            if (Result.GetAssetCollection().ParentId != ConversationId)
            {
                throw csp::common::continuations::ResultException(
                    "Given message doesn't exist on the conversation.", MakeInvalid<AssetCollectionResult>());
            }

            return Result;
        };
    }

    std::function<void(const AssetCollectionResult& Result)> SetMessageAssetCollection(std::shared_ptr<systems::AssetCollection> OutAssetCollection)
    {
        return [OutAssetCollection](const AssetCollectionResult& Result) { *OutAssetCollection = Result.GetAssetCollection(); };
    }

    std::function<void(const AssetResult& Result)> SetAnnotationAsset(std::shared_ptr<Asset> OutAsset)
    {
        return [OutAsset](const systems::AssetResult& Result) { *OutAsset = Result.GetAsset(); };
    }

    std::function<void(const AssetsResult& Result)> SetAnnotationAssetFromAssets(std::shared_ptr<Asset> OutAsset)
    {
        return [OutAsset](const systems::AssetsResult& Result)
        {
            if (Result.GetAssets().Size() == 1)
            {
                *OutAsset = Result.GetAssets()[0];
            }
            else
            {
                throw csp::common::continuations::ResultException("Result didn't contain a valid asset.", MakeInvalid<AssetsResult>());
            }
        };
    }

    std::function<async::task<UriResult>()> UploadAnnotationAssetData(AssetSystem* AssetSystem, std::shared_ptr<systems::AssetCollection> Collection,
        std::shared_ptr<systems::Asset> Asset, const systems::BufferAssetDataSource& Data, const csp::common::String& FileName)
    {
        return [AssetSystem, Collection, Asset, Data, FileName]()
        {
            Asset->FileName = FileName;
            return AssetSystem->UploadAssetDataEx(*Collection, *Asset, Data, csp::common::CancellationToken::Dummy());
        };
    }

    std::function<multiplayer::AnnotationResult()> CreateAnnotationResult(std::shared_ptr<systems::AssetCollection> AnnotationAssetCollection,
        std::shared_ptr<systems::Asset> AnnotationAsset, std::shared_ptr<systems::Asset> AnnotationThumbnailAsset)
    {
        return [AnnotationAssetCollection, AnnotationAsset, AnnotationThumbnailAsset]()
        {
            multiplayer::AnnotationResult Result(EResultCode::Success, csp::web::EResponseCodes::ResponseOK, ERequestFailureReason::None);
            Result.ParseAnnotationAssetData(*AnnotationAssetCollection);
            Result.SetAnnotationAsset(*AnnotationAsset);
            Result.SetAnnotationThumbnailAsset(*AnnotationThumbnailAsset);
            return Result;
        };
    }

    std::function<async::task<AssetsResult>()> GetAnnotationAsset(AssetSystem* AssetSystem, std::shared_ptr<systems::AssetCollection> Collection)
    {
        return [AssetSystem, Collection]()
        { return AssetSystem->GetAssetsByCriteria({ Collection->Id }, nullptr, nullptr, csp::common::Array { EAssetType::ANNOTATION }); };
    }

    std::function<async::task<AssetsResult>()> GetAnnotationThumbnailAsset(AssetSystem* AssetSystem, std::shared_ptr<AssetCollection> Collection)
    {
        return [AssetSystem, Collection]()
        { return AssetSystem->GetAssetsByCriteria({ Collection->Id }, nullptr, nullptr, csp::common::Array { EAssetType::ANNOTATION_THUMBNAIL }); };
    }

    std::function<async::task<NullResult>(const AssetsResult&)> DeleteAnnotationAsset(
        AssetSystem* AssetSystem, std::shared_ptr<AssetCollection> Collection)
    {
        return [AssetSystem, Collection](const AssetsResult& Result)
        {
            if (Result.GetAssets().Size() == 1)
            {
                return AssetSystem->DeleteAsset(*Collection, Result.GetAssets()[0]);
            }
            else if (Result.GetAssets().Size() == 0)
            {
                throw csp::common::continuations::ResultException("Annotation asset doesn't exist", MakeInvalid<NullResult>());
            }
            else
            {
                throw csp::common::continuations::ResultException(
                    "Invalid number of annotation asset collections exist for this message", MakeInvalid<NullResult>());
            }
        };
    }

    std::function<void(const UriResult&)> SetAssetUri(std::shared_ptr<Asset> Asset)
    {
        return [Asset](const UriResult& Result) { Asset->Uri = Result.GetUri(); };
    }

    std::function<async::task<AssetCollectionResult>(const csp::common::Map<csp::common::String, csp::common::String>& Metadata)>
    AppendCommentMetadata(AssetSystem* AssetSystem, std::shared_ptr<AssetCollection>& MessageCollection)
    {
        return [AssetSystem, MessageCollection](const csp::common::Map<csp::common::String, csp::common::String>& Metadata)
        {
            auto NewMetadata = MessageCollection->GetMetadataImmutable();

            ConversationSystemHelpers::AppendMetadata(NewMetadata, Metadata);

            return AssetSystem->UpdateAssetCollectionMetadata(*MessageCollection, NewMetadata, nullptr);
        };
    }

    std::function<async::task<AssetCollectionResult>(const AssetCollectionResult&)> RemoveAnnotationMetadata(AssetSystem* AssetSystem)
    {
        return [AssetSystem](const AssetCollectionResult& Result)
        {
            auto Metadata = ConversationSystemHelpers::RemoveAnnotationMetadata(Result.GetAssetCollection());
            return AssetSystem->UpdateAssetCollectionMetadata(Result.GetAssetCollection(), Metadata, nullptr);
        };
    }

    std::function<async::task<AssetResult>()> GetOrCreateAnnotationAsset(AssetSystem* AssetSystem,
        std::shared_ptr<systems::AssetCollection> Collection, const csp::common::String& Name, EAssetType Type, csp::common::LogSystem& LogSystem)
    {
        return [&LogSystem, AssetSystem, Collection, Name, Type]()
        {
            return AssetSystem->GetAssetsByCriteria({ Collection->Id }, nullptr, nullptr, csp::common::Array { Type })
                .then(
                    [&LogSystem, AssetSystem, Collection, Name, Type](const AssetsResult& Result)
                    {
                        if (Result.GetAssets().Size() == 0)
                        {
                            return AssetSystem->CreateAsset(*Collection, Name, nullptr, nullptr, Type);
                        }
                        else if (Result.GetAssets().Size() == 1)
                        {
                            LogSystem.LogMsg(
                                csp::common::LogLevel::Log, "ConversationSystemInternal::SetAnnotation, asset already exists, so not creating");

                            async::event_task<AssetResult> OnCompleteEvent;
                            async::task<AssetResult> OnCompleteTask = OnCompleteEvent.get_task();

                            AssetResult NewResult(Result.GetResultCode(), Result.GetHttpResultCode());
                            NewResult.SetAsset(Result.GetAssets()[0]);

                            OnCompleteEvent.set(NewResult);
                            return OnCompleteTask;
                        }
                        else
                        {
                            throw csp::common::continuations::ResultException(
                                "Invalid number of annotation assets exist for this message", MakeInvalid<AssetsResult>());
                        }
                    });
        };
    }

    std::function<async::task<std::optional<csp::multiplayer::ErrorCode>>()> SendConversationEvent(multiplayer::ConversationEventType EventType,
        std::shared_ptr<AssetCollection> ConersationCollection, multiplayer::NetworkEventBus* NetworkEventBus, csp::common::LogSystem& LogSystem)
    {
        return [EventType, ConersationCollection, NetworkEventBus, &LogSystem]()
        {
            const multiplayer::MessageInfo& EventInfo
                = ConversationSystemHelpers::GetConversationInfoFromConversationAssetCollection(*ConersationCollection, LogSystem);
            auto EventParams = ConversationSystemHelpers::MessageInfoToReplicatedValueArray(EventType, EventInfo);
            return NetworkEventBus->SendNetworkEvent("Conversation", EventParams);
        };
    }

    std::function<async::task<std::optional<csp::multiplayer::ErrorCode>>()> SendConversationMessageEvent(
        multiplayer::ConversationEventType EventType, std::shared_ptr<AssetCollection> MessageCollection,
        multiplayer::NetworkEventBus* NetworkEventBus, csp::common::LogSystem& LogSystem)
    {
        return [EventType, MessageCollection, NetworkEventBus, &LogSystem]()
        {
            const multiplayer::MessageInfo& EventInfo
                = ConversationSystemHelpers::GetMessageInfoFromMessageAssetCollection(*MessageCollection, LogSystem);
            auto EventParams = ConversationSystemHelpers::MessageInfoToReplicatedValueArray(EventType, EventInfo);
            return NetworkEventBus->SendNetworkEvent("Conversation", EventParams);
        };
    }

    std::function<async::task<AssetCollectionsResult>()> FindMessageAssetCollections(
        AssetSystem* AssetSystem, const common::String& ConversationId, const common::String& SpaceId)
    {
        return [AssetSystem, ConversationId, SpaceId]()
        {
            return AssetSystem->FindAssetCollections(nullptr, ConversationId, nullptr, common::Array { EAssetCollectionType::COMMENT }, nullptr,
                common::Array { SpaceId }, nullptr, nullptr);
        };
    }

    std::function<AssetCollectionResult(const AssetCollectionResult&)> ValidateAnnotationMetadata()
    {
        return [](const AssetCollectionResult& Result)
        {
            bool HasAnnotationData = ConversationSystemHelpers::HasAnnotationMetadata(Result.GetAssetCollection());

            if (HasAnnotationData == false)
            {
                throw csp::common::continuations::ResultException(
                    "Message asset collection doesn't contain annotation data.", MakeInvalid<AssetCollectionResult>());
            }

            return Result;
        };
    }

    std::function<std::unordered_map<std::string, std::string>(const AssetCollectionsResult&)> GetAnnotationAssetIdsFromCollections()
    {
        return [](const AssetCollectionsResult& Result)
        {
            auto ThumbnailIds = ConversationSystemHelpers::GetAnnotationThumbnailAssetIdsFromCollectionResult(Result);

            if (ThumbnailIds.size() == 0)
            {
                throw csp::common::continuations::ResultException("No Thumbnails exist.", MakeInvalid<AssetCollectionsResult>());
            }

            return ThumbnailIds;
        };
    }

    std::function<async::task<AssetsResult>(const std::unordered_map<std::string, std::string>&)> GetThumbnailAssetsFromMap(AssetSystem* AssetSystem)
    {
        return [AssetSystem](const std::unordered_map<std::string, std::string>& Result)
        {
            csp::common::Array<csp::common::String> MessageIds(Result.size());
            csp::common::Array<csp::common::String> AssetIds(Result.size());
            int i = 0;

            for (const auto& Pair : Result)
            {
                MessageIds[i] = Pair.first.c_str();
                AssetIds[i] = Pair.second.c_str();
                i++;
            }

            return AssetSystem->GetAssetsByCriteria(MessageIds, AssetIds, nullptr, common::Array<EAssetType> { EAssetType::ANNOTATION_THUMBNAIL });
        };
    }

    std::function<multiplayer::AnnotationThumbnailCollectionResult(const AssetsResult&)> CreateAnnotationThumbnailCollectionResult()
    {
        return [](const AssetsResult& Result)
        {
            multiplayer::AnnotationThumbnailCollectionResult ThumbnailResult(
                EResultCode::Success, csp::web::EResponseCodes::ResponseOK, ERequestFailureReason::None);
            ThumbnailResult.ParseAssets(Result);
            return ThumbnailResult;
        };
    }

    std::function<common::Map<common::String, common::String>()> GenerateAnnotationMetadata(
        const multiplayer::AnnotationUpdateParams& NewData, std::shared_ptr<Asset> AnnotationAsset, std::shared_ptr<Asset> AnnotationThumbnailAsset)
    {
        return [NewData, AnnotationAsset, AnnotationThumbnailAsset]()
        { return ConversationSystemHelpers::GenerateAnnotationAssetCollectionMetadata(NewData, AnnotationAsset->Id, AnnotationThumbnailAsset->Id); };
    }
}

ConversationSystemInternal::ConversationSystemInternal(systems::AssetSystem* AssetSystem, systems::SpaceSystem* SpaceSystem,
    systems::UserSystem* UserSystem, multiplayer::NetworkEventBus& EventBus, csp::common::LogSystem& LogSystem)
    : SystemBase(&EventBus, LogSystem)
    , AssetSystem { AssetSystem }
    , SpaceSystem { SpaceSystem }
    , UserSystem { UserSystem }
{
    ConversationSystemInternal::RegisterSystemCallback();
}

ConversationSystemInternal::~ConversationSystemInternal() { }

void ConversationSystemInternal::CreateConversation(const common::String& Message, StringResultCallback Callback)
{
    const Space& CurrentSpace = SpaceSystem->GetCurrentSpace();
    const common::String& UserId = UserSystem->GetLoginState().GetUserId();
    const common::String& SpaceId = CurrentSpace.Id;

    // 1. Create the comment container asset collection
    const AssetCollectionResultCallback AddCommentContainerCallback
        = [this, Callback, UserId, Message](const AssetCollectionResult& AddCommentContainerResult)
    {
        if (HandleConversationResult(
                AddCommentContainerResult, "The Comment Container asset collection creation was not successful.", Callback, LogSystem)
            == false)
        {
            return;
        }

        // 2.Send multiplayer event
        const multiplayer::MultiplayerConnection::ErrorCodeCallbackHandler SignalRCallback
            = [&LogSystem = LogSystem, Callback, AddCommentContainerResult](multiplayer::ErrorCode Error)
        {
            if (Error != multiplayer::ErrorCode::None)
            {
                const auto ErrorMsg = fmt::format("Create Conversation: SignalR connection error: {}", ErrorCodeToString(Error));
                LogSystem.LogMsg(csp::common::LogLevel::Error, ErrorMsg.c_str());

                INVOKE_IF_NOT_NULL(Callback, MakeInvalid<StringResult>());
                return;
            }

            StringResult InternalResult(AddCommentContainerResult.GetResultCode(), AddCommentContainerResult.GetHttpResultCode());
            InternalResult.SetValue(AddCommentContainerResult.GetAssetCollection().Id);
            INVOKE_IF_NOT_NULL(Callback, InternalResult);
        };

        multiplayer::MessageInfo MessageInfo = ConversationSystemHelpers::GetConversationInfoFromConversationAssetCollection(
            AddCommentContainerResult.GetAssetCollection(), LogSystem);

        SendConversationEvent(multiplayer::ConversationEventType::NewConversation, MessageInfo, EventBusPtr, SignalRCallback);
    };

    const auto UniqueAssetCollectionName = ConversationSystemHelpers::GetUniqueConversationContainerAssetCollectionName(SpaceId, UserId);
    multiplayer::MessageInfo DefaultConversationInfo("", true, Message);

    AssetSystem->CreateAssetCollection(SpaceId, nullptr, UniqueAssetCollectionName,
        ConversationSystemHelpers::GenerateConversationAssetCollectionMetadata(DefaultConversationInfo), EAssetCollectionType::COMMENT_CONTAINER,
        nullptr, AddCommentContainerCallback);
}

void ConversationSystemInternal::DeleteConversation(const common::String& ConversationId, NullResultCallback Callback)
{
    // 1. Get asset collection
    AssetCollectionResultCallback GetConversationCallback = [this, ConversationId, Callback](const AssetCollectionResult& GetConversationResult)
    {
        if (HandleConversationResult(GetConversationResult, "The retrieval of Message asset collections was not successful.", Callback, LogSystem)
            == false)
        {
            return;
        }

        AssetCollection ConversationAssetCollection = GetConversationResult.GetAssetCollection();

        // 2.Send multiplayer event
        const multiplayer::MultiplayerConnection::ErrorCodeCallbackHandler SignalRCallback
            = [this, Callback, ConversationId, ConversationAssetCollection](multiplayer::ErrorCode Error)
        {
            if (Error != multiplayer::ErrorCode::None)
            {
                LogSystem.LogMsg(csp::common::LogLevel::Error, "DeleteConversation: SignalR connection: Error");

                INVOKE_IF_NOT_NULL(Callback, MakeInvalid<NullResult>());
                return;
            }

            // 3. Delete the asset colleciton associated with this conversation
            NullResultCallback DeleteAssetCollectionCallback = [&LogSystem = LogSystem, Callback](const NullResult& DeleteAssetCollectionResult)
            {
                if (HandleConversationResult(
                        DeleteAssetCollectionResult, "The deletion of the conversation asset collection was not successful.", Callback, LogSystem)
                    == false)
                {
                    return;
                }

                Callback(DeleteAssetCollectionResult);
            };

            this->AssetSystem->DeleteAssetCollection(ConversationAssetCollection, DeleteAssetCollectionCallback);
        };

        multiplayer::MessageInfo MessageInfo
            = ConversationSystemHelpers::GetConversationInfoFromConversationAssetCollection(ConversationAssetCollection, LogSystem);
        SendConversationEvent(multiplayer::ConversationEventType::DeleteConversation, MessageInfo, EventBusPtr, SignalRCallback);
    };

    AssetSystem->GetAssetCollectionById(ConversationId, GetConversationCallback);
}

void ConversationSystemInternal::AddMessage(
    const common::String& ConversationId, const common::String& Message, multiplayer::MessageResultCallback Callback)
{
    // 1. Store the conversation message
    const common::String& UserId = UserSystem->GetLoginState().GetUserId();

    const multiplayer::MessageResultCallback MessageResultCallback
        = [this, Callback, ConversationId, UserId, Message](const multiplayer::MessageResult& MessageResultCallbackResult)
    {
        if (HandleConversationResult(MessageResultCallbackResult, "Failed to store conversation message.", Callback, LogSystem) == false)
        {
            return;
        }

        // 2. Send multiplayer event
        const auto SignalRCallback = [&LogSystem = LogSystem, Callback, MessageResultCallbackResult](multiplayer::ErrorCode Error)
        {
            if (Error != multiplayer::ErrorCode::None)
            {
                LogSystem.LogMsg(csp::common::LogLevel::Error, "AddMessage: SignalR connection: Error");

                INVOKE_IF_NOT_NULL(Callback, MakeInvalid<multiplayer::MessageResult>());
                return;
            }

            INVOKE_IF_NOT_NULL(Callback, MessageResultCallbackResult);
        };

        const multiplayer::MessageInfo& MessageInfo = MessageResultCallbackResult.GetMessageInfo();
        SendConversationEvent(multiplayer::ConversationEventType::NewMessage, MessageInfo, EventBusPtr, SignalRCallback);
    };

    multiplayer::MessageInfo MessageInfo(ConversationId, false, Message);

    const Space CurrentSpace = SpaceSystem->GetCurrentSpace();

    StoreConversationMessage(MessageInfo, CurrentSpace, MessageResultCallback);
}

void ConversationSystemInternal::DeleteMessage(const common::String& ConversationId, const common::String& MessageId, NullResultCallback Callback)
{
    // 1. Get asset collection
    AssetCollectionResultCallback GetMessageCallback = [this, ConversationId, MessageId, Callback](const AssetCollectionResult& GetMessageResult)
    {
        if (HandleConversationResult(GetMessageResult, "The retrieval of Message asset collections was not successful.", Callback, LogSystem)
            == false)
        {
            return;
        }

        // Ensure client has correct permissions to delete the conversation
        multiplayer::MessageInfo Info
            = systems::ConversationSystemHelpers::GetMessageInfoFromMessageAssetCollection(GetMessageResult.GetAssetCollection(), LogSystem);

        if (EnsureUserHasPermission(UserSystem->GetLoginState().GetUserId(), Info.UserId, false, LogSystem) == false)
        {
            INVOKE_IF_NOT_NULL(Callback, MakeInvalid<NullResult>());
            return;
        }

        // 2. Send multiplayer event
        const multiplayer::MultiplayerConnection::ErrorCodeCallbackHandler SignalRCallback
            = [this, Callback, ConversationId, MessageId](multiplayer::ErrorCode Error)
        {
            if (Error != multiplayer::ErrorCode::None)
            {
                LogSystem.LogMsg(csp::common::LogLevel::Error, "DeleteMessage: SignalR connection: Error");

                INVOKE_IF_NOT_NULL(Callback, MakeInvalid<NullResult>());
                return;
            }

            // 3. Delete the message asset collection
            AssetCollection MessageAssetCollection;
            MessageAssetCollection.Id = MessageId;

            const NullResultCallback DeleteAssetCollectionCallback = [&LogSystem = LogSystem, Callback](const NullResult& DeleteAssetCollectionResult)
            {
                if (HandleConversationResult(DeleteAssetCollectionResult, "Failed to delete Message asset collection.", Callback, LogSystem) == false)
                {
                    return;
                }

                Callback(DeleteAssetCollectionResult);
            };

            this->AssetSystem->DeleteAssetCollection(MessageAssetCollection, DeleteAssetCollectionCallback);
        };

        SendConversationEvent(multiplayer::ConversationEventType::DeleteMessage, Info, EventBusPtr, SignalRCallback);
    };

    AssetSystem->GetAssetCollectionById(MessageId, GetMessageCallback);
}

void ConversationSystemInternal::GetMessagesFromConversation(const common::String& ConversationId, const common::Optional<int>& ResultsSkipNumber,
    const common::Optional<int>& ResultsMaxNumber, multiplayer::MessageCollectionResultCallback Callback)
{
    // 1. Find asset collections
    AssetCollectionsResultCallback GetMessagesCallback = [this, Callback](const AssetCollectionsResult& GetMessagesResult)
    {
        if (HandleConversationResult(GetMessagesResult, "The retrieval of Message asset collections was not successful.", Callback, LogSystem)
            == false)
        {
            return;
        }

        // 2. Give result to caller
        multiplayer::MessageCollectionResult InternalResult(GetMessagesResult.GetResultCode(), GetMessagesResult.GetHttpResultCode());
        InternalResult.SetTotalCount(GetMessagesResult.GetTotalCount());
        InternalResult.FillMessageInfoCollection(GetMessagesResult.GetAssetCollections(), LogSystem);
        INVOKE_IF_NOT_NULL(Callback, InternalResult);
    };

    static const common::Array<EAssetCollectionType> PrototypeTypes = { EAssetCollectionType::COMMENT };

    AssetSystem->FindAssetCollections(
        nullptr, ConversationId, nullptr, PrototypeTypes, nullptr, nullptr, ResultsSkipNumber, ResultsMaxNumber, GetMessagesCallback);
}

void ConversationSystemInternal::GetConversationInfo(const common::String& ConversationId, multiplayer::ConversationResultCallback Callback)
{
    // 1. Get asset collection
    AssetCollectionResultCallback GetConversationCallback = [this, ConversationId, Callback](const AssetCollectionResult& GetConversationResult)
    {
        if (HandleConversationResult(GetConversationResult, "The retrieval of Message asset collections was not successful.", Callback, LogSystem)
            == false)
        {
            return;
        }

        // 2. Give result to callers
        multiplayer::ConversationResult InternalResult(GetConversationResult.GetResultCode(), GetConversationResult.GetHttpResultCode());
        InternalResult.FillConversationInfo(GetConversationResult.GetAssetCollection(), LogSystem);
        INVOKE_IF_NOT_NULL(Callback, InternalResult);
    };

    AssetSystem->GetAssetCollectionById(ConversationId, GetConversationCallback);
}

void ConversationSystemInternal::UpdateConversation(
    const common::String& ConversationId, const multiplayer::MessageUpdateParams& NewData, multiplayer::ConversationResultCallback Callback)
{
    // 1. Get asset collection
    AssetCollectionResultCallback GetConversationCallback
        = [this, Callback, ConversationId, NewData](const AssetCollectionResult& GetConversationResult)
    {
        if (HandleConversationResult(
                GetConversationResult, "The retrieval of Conversation asset collections was not successful.", Callback, LogSystem)
            == false)
        {
            return;
        }

        // Ensure client has correct permissions to delete the conversation
        multiplayer::MessageInfo Info = systems::ConversationSystemHelpers::GetConversationInfoFromConversationAssetCollection(
            GetConversationResult.GetAssetCollection(), LogSystem);

        if (EnsureUserHasPermission(UserSystem->GetLoginState().GetUserId(), Info.UserId, true, LogSystem) == false)
        {
            INVOKE_IF_NOT_NULL(Callback, MakeInvalid<multiplayer::ConversationResult>());
            return;
        }

        // 2. Update the conversations asset collection
        AssetCollectionResultCallback GetUpdatedConversationCallback = [this, Callback](const AssetCollectionResult& GetUpdatedConversationResult)
        {
            if (HandleConversationResult(
                    GetUpdatedConversationResult, "The Update of Conversation asset collections was not successful.", Callback, LogSystem)
                == false)
            {
                return;
            }

            // 3. Send multiplayer event
            const multiplayer::MultiplayerConnection::ErrorCodeCallbackHandler SignalRCallback
                = [this, Callback, GetUpdatedConversationResult](multiplayer::ErrorCode Error)
            {
                if (Error != multiplayer::ErrorCode::None)
                {
                    LogSystem.LogMsg(csp::common::LogLevel::Error, "SetConversationInfo: SignalR connection: Error");

                    INVOKE_IF_NOT_NULL(Callback, MakeInvalid<multiplayer::ConversationResult>());
                    return;
                }

                multiplayer::ConversationResult Result(
                    GetUpdatedConversationResult.GetResultCode(), GetUpdatedConversationResult.GetHttpResultCode());
                Result.FillConversationInfo(GetUpdatedConversationResult.GetAssetCollection(), LogSystem);

                INVOKE_IF_NOT_NULL(Callback, Result);
            };

            auto UpdatedInfo = systems::ConversationSystemHelpers::GetConversationInfoFromConversationAssetCollection(
                GetUpdatedConversationResult.GetAssetCollection(), LogSystem);

            SendConversationEvent(multiplayer::ConversationEventType::ConversationInformation, UpdatedInfo, EventBusPtr, SignalRCallback);
        };

        const AssetCollection& ConversationAssetCollection = GetConversationResult.GetAssetCollection();
        common::Map<common::String, common::String> ConversationAssetCollectionMetadata = ConversationAssetCollection.GetMetadataImmutable();

        multiplayer::MessageInfo NewConversationData
            = ConversationSystemHelpers::GetConversationInfoFromConversationAssetCollection(ConversationAssetCollection, LogSystem);
        NewConversationData.Message = NewData.NewMessage;

        common::Map<common::String, common::String> NewConversationMessageMetadata
            = ConversationSystemHelpers::GenerateConversationAssetCollectionMetadata(NewConversationData);

        ConversationSystemHelpers::AppendMetadata(ConversationAssetCollectionMetadata, NewConversationMessageMetadata);

        this->AssetSystem->UpdateAssetCollectionMetadata(
            ConversationAssetCollection, ConversationAssetCollectionMetadata, nullptr, GetUpdatedConversationCallback);
    };

    AssetSystem->GetAssetCollectionById(ConversationId, GetConversationCallback);
}

void ConversationSystemInternal::GetMessageInfo(
    const common::String& /*ConversationId*/, const common::String& MessageId, multiplayer::MessageResultCallback Callback)
{
    const AssetCollectionResultCallback GetMessageCallback = [this, Callback](const AssetCollectionResult& GetMessageResult)
    {
        if (HandleConversationResult(GetMessageResult, "The retrieval of the Message asset collection was not successful.", Callback, LogSystem)
            == false)
        {
            return;
        }

        multiplayer::MessageResult InternalResult(GetMessageResult.GetResultCode(), GetMessageResult.GetHttpResultCode());
        InternalResult.FillMessageInfo(GetMessageResult.GetAssetCollection(), LogSystem);
        INVOKE_IF_NOT_NULL(Callback, InternalResult);
    };

    AssetSystem->GetAssetCollectionById(MessageId, GetMessageCallback);
}

void ConversationSystemInternal::UpdateMessage(const common::String& /*ConversationId*/, const common::String& MessageId,
    const multiplayer::MessageUpdateParams& NewData, multiplayer::MessageResultCallback Callback)
{
    // 1. Get message asset collection
    AssetCollectionResultCallback GetMessageCallback = [this, Callback, MessageId, NewData](const AssetCollectionResult& GetMessageResult)
    {
        if (HandleConversationResult(GetMessageResult, "The retrieval of Conversation asset collections was not successful.", Callback, LogSystem)
            == false)
        {
            return;
        }

        // Ensure client has correct permissions to delete the conversation
        multiplayer::MessageInfo Info
            = systems::ConversationSystemHelpers::GetMessageInfoFromMessageAssetCollection(GetMessageResult.GetAssetCollection(), LogSystem);

        if (EnsureUserHasPermission(UserSystem->GetLoginState().GetUserId(), Info.UserId, false, LogSystem) == false)
        {
            INVOKE_IF_NOT_NULL(Callback, MakeInvalid<multiplayer::MessageResult>());
            return;
        }

        // 2. Update asset collections metadata
        AssetCollectionResultCallback GetUpdatedMessageCallback
            = [this, Callback, MessageId, NewData](const AssetCollectionResult& GetUpdatedMessageResult)

        {
            if (HandleConversationResult(GetUpdatedMessageResult, "The Update of Message asset collections was not successful.", Callback, LogSystem)
                == false)
            {
                return;
            }

            multiplayer::MessageResult Result(GetUpdatedMessageResult.GetResultCode(), GetUpdatedMessageResult.GetHttpResultCode());
            Result.FillMessageInfo(GetUpdatedMessageResult.GetAssetCollection(), LogSystem);

            // 3. Send multiplayer event
            const multiplayer::MultiplayerConnection::ErrorCodeCallbackHandler SignalRCallback
                = [&LogSystem = LogSystem, Callback, GetUpdatedMessageResult, NewData, Result](multiplayer::ErrorCode Error)
            {
                if (Error != multiplayer::ErrorCode::None)
                {
                    LogSystem.LogMsg(csp::common::LogLevel::Error, "SetMessageInfo: SignalR connection: Error");

                    INVOKE_IF_NOT_NULL(Callback, MakeInvalid<multiplayer::MessageResult>());
                    return;
                }

                INVOKE_IF_NOT_NULL(Callback, Result);
            };

            SendConversationEvent(multiplayer::ConversationEventType::MessageInformation, Result.GetMessageInfo(), EventBusPtr, SignalRCallback);
        };

        const AssetCollection& MessageAssetCollection = GetMessageResult.GetAssetCollection();
        common::Map<common::String, common::String> MessageAssetCollectionMetadata = MessageAssetCollection.GetMetadataImmutable();

        multiplayer::MessageInfo NewMessageData
            = ConversationSystemHelpers::GetMessageInfoFromMessageAssetCollection(MessageAssetCollection, LogSystem);
        NewMessageData.Message = NewData.NewMessage;

        common::Map<common::String, common::String> NewMessageMetadata
            = ConversationSystemHelpers::GenerateMessageAssetCollectionMetadata(NewMessageData);

        ConversationSystemHelpers::AppendMetadata(MessageAssetCollectionMetadata, NewMessageMetadata);

        this->AssetSystem->UpdateAssetCollectionMetadata(MessageAssetCollection, MessageAssetCollectionMetadata, nullptr, GetUpdatedMessageCallback);
    };

    AssetSystem->GetAssetCollectionById(MessageId, GetMessageCallback);
}

void ConversationSystemInternal::StoreConversationMessage(
    const multiplayer::MessageInfo& Info, const Space& Space, multiplayer::MessageResultCallback Callback) const
{
    const AssetCollectionResultCallback AddCommentCallback = [=, this](const AssetCollectionResult& AddCommentResult)
    {
        if (HandleConversationResult(AddCommentResult, "The Comment asset collection creation was not successful.", Callback, LogSystem) == false)
        {
            return;
        }

        multiplayer::MessageResult Result;
        Result.FillMessageInfo(AddCommentResult.GetAssetCollection(), LogSystem);
        INVOKE_IF_NOT_NULL(Callback, Result);
    };

    const auto UniqueAssetCollectionName = ConversationSystemHelpers::GetUniqueMessageAssetCollectionName(Space.Id, Info.UserId);
    const auto MessageMetadata = ConversationSystemHelpers::GenerateMessageAssetCollectionMetadata(Info);

    AssetSystem->CreateAssetCollection(
        Space.Id, Info.ConversationId, UniqueAssetCollectionName, MessageMetadata, EAssetCollectionType::COMMENT, nullptr, AddCommentCallback);
}

void ConversationSystemInternal::DeleteMessages(
    const common::String& /*ConversationId*/, common::Array<AssetCollection>& Messages, NullResultCallback Callback)
{
    if (Messages.Size() == 0)
    {
        NullResult InternalResult(EResultCode::Success, (uint16_t)web::EResponseCodes::ResponseNoContent);
        INVOKE_IF_NOT_NULL(Callback, InternalResult);

        return;
    }

    AssetSystem->DeleteMultipleAssetCollections(Messages, Callback);
}

void ConversationSystemInternal::GetNumberOfReplies(const common::String& ConversationId, csp::multiplayer::NumberOfRepliesResultCallback Callback)
{
    auto GetMessageCountCallback = [Callback](const csp::systems::AssetCollectionCountResult& GetMessageResult)
    {
        csp::multiplayer::NumberOfRepliesResult Result(GetMessageResult);
        Result.Count = GetMessageResult.GetCount();
        Callback(Result);
    };

    static const csp::common::Array<csp::systems::EAssetCollectionType> PrototypeTypes = { csp::systems::EAssetCollectionType::COMMENT };

    AssetSystem->GetAssetCollectionCount(nullptr, ConversationId, nullptr, PrototypeTypes, nullptr, nullptr, GetMessageCountCallback);
}

void ConversationSystemInternal::GetConversationAnnotation(const csp::common::String& ConversationId, multiplayer::AnnotationResultCallback Callback)
{
    auto ConversationAssetCollection = std::make_shared<AssetCollection>();
    auto AnnotationAsset = std::make_shared<Asset>();
    auto AnnotationThumbnailAsset = std::make_shared<Asset>();

    const csp::common::String SpaceId = SpaceSystem->GetCurrentSpace().Id;

    // 1. Get conversation asset collection
    AssetSystem->GetAssetCollectionById(ConversationId)
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetCollectionResult>(
            "ConversationSystemInternal::GetConversationAnnotation, successfully retrieved message asset collection",
            "Failed to get message asset collection.", { }, { }, { }, LogSystem))
        .then(ValidateAnnotationMetadata())
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetCollectionResult>(
            "ConversationSystemInternal::GetConversationAnnotation, successfully retrieved annotation asset", "Failed to get annotation asset.", { },
            { }, { }, LogSystem))
        .then(SetMessageAssetCollection(ConversationAssetCollection))
        // 3. Get annotation asset
        .then(GetAnnotationAsset(AssetSystem, ConversationAssetCollection))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetsResult>(
            "ConversationSystemInternal::GetConversationAnnotation, successfully retrieved annotation asset", "Failed to get annotation asset.", { },
            { }, { }, LogSystem))
        .then(SetAnnotationAssetFromAssets(AnnotationAsset))
        // 4. Get annotation thumbnail asset
        .then(GetAnnotationThumbnailAsset(AssetSystem, ConversationAssetCollection))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetsResult>(
            "ConversationSystemInternal::GetConversationAnnotation, successfully retrieved annotation thumbnail asset",
            "Failed to get annotation thumbnail asset.", { }, { }, { }, LogSystem))
        .then(SetAnnotationAssetFromAssets(AnnotationThumbnailAsset))
        // 5. Process result
        .then(CreateAnnotationResult(ConversationAssetCollection, AnnotationAsset, AnnotationThumbnailAsset))
        .then(systems::continuations::SendResult(Callback, "Successfully retrieved annotation.", LogSystem))
        .then(common::continuations::InvokeIfExceptionInChain(LogSystem,
            [Callback]([[maybe_unused]] const csp::common::continuations::ExpectedExceptionBase& exception)
            { Callback(csp::common::continuations::GetResultExceptionOrInvalid<multiplayer::AnnotationResult>(exception)); }));
}

void ConversationSystemInternal::SetConversationAnnotation(const csp::common::String& ConversationId,
    const multiplayer::AnnotationUpdateParams& AnnotationParams, const systems::BufferAssetDataSource& Annotation,
    const systems::BufferAssetDataSource& AnnotationThumbnail, multiplayer::AnnotationResultCallback Callback)
{
    const csp::common::String SpaceId = SpaceSystem->GetCurrentSpace().Id;
    const csp::common::String UserId = UserSystem->GetLoginState().GetUserId();

    const common::String UniqueAssetCollectionName = ConversationSystemHelpers::GetUniqueAnnotationAssetCollectionName(SpaceId, UserId);
    const csp::common::String UniqueAnnotationAssetName = ConversationSystemHelpers::GetUniqueAnnotationAssetName(SpaceId, UserId);
    const csp::common::String UniqueAnnotationThumbnailAssetName = ConversationSystemHelpers::GetUniqueAnnotationAssetName(SpaceId, UserId);

    const csp::common::String UniqueAnnotationAssetFileName = ConversationSystemHelpers::GetUniqueAnnotationAssetFileName(SpaceId, UserId)
        + SpaceSystemHelpers::GetAssetFileExtension(Annotation.GetMimeType(), LogSystem);
    const csp::common::String UniqueAnnotationThumbnailAssetFileName = ConversationSystemHelpers::GetUniqueAnnotationAssetFileName(SpaceId, UserId)
        + SpaceSystemHelpers::GetAssetFileExtension(AnnotationThumbnail.GetMimeType(), LogSystem);

    auto ConversationAssetCollection = std::make_shared<AssetCollection>();
    auto AnnotationAsset = std::make_shared<Asset>();
    auto AnnotationThumbnailAsset = std::make_shared<Asset>();

    // 1. Get conversation asset collection
    AssetSystem->GetAssetCollectionById(ConversationId)
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetCollectionResult>(
            "ConversationSystemInternal::SetConversationAnnotation, successfully retrieved message asset collection",
            "Failed to get message asset collection.", { }, { }, { }, LogSystem))
        .then(SetMessageAssetCollection(ConversationAssetCollection))
        // 2. Create Annotation asset
        .then(GetOrCreateAnnotationAsset(AssetSystem, ConversationAssetCollection, UniqueAnnotationAssetName, EAssetType::ANNOTATION, LogSystem))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetResult>(
            "ConversationSystemInternal::SetConversationAnnotation, successfully created annotation asset", "Failed to create annotation asset.", { },
            { }, { }, LogSystem))
        .then(SetAnnotationAsset(AnnotationAsset))
        // 3. Upload Annotation asset data
        .then(UploadAnnotationAssetData(AssetSystem, ConversationAssetCollection, AnnotationAsset, Annotation, UniqueAnnotationAssetFileName))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<UriResult>(
            "ConversationSystemInternal::SetConversationAnnotation, successfully uploaded annotation asset data",
            "Failed to upload annotation asset data.", { }, { }, { }, LogSystem))
        .then(SetAssetUri(AnnotationAsset))
        // 4. Create Annotation thumbnail asset
        .then(GetOrCreateAnnotationAsset(
            AssetSystem, ConversationAssetCollection, UniqueAnnotationAssetName, EAssetType::ANNOTATION_THUMBNAIL, LogSystem))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetResult>(
            "ConversationSystemInternal::SetConversationAnnotation, successfully created annotation thumbnail asset",
            "Failed to create annotation thumbnail asset.", { }, { }, { }, LogSystem))
        .then(SetAnnotationAsset(AnnotationThumbnailAsset))
        // 5. Upload Annotation thumbnail asset data
        .then(UploadAnnotationAssetData(
            AssetSystem, ConversationAssetCollection, AnnotationThumbnailAsset, AnnotationThumbnail, UniqueAnnotationThumbnailAssetFileName))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<UriResult>(
            "ConversationSystemInternal::SetConversationAnnotation, successfully uploaded annotation thumbnail asset data",
            "Failed to upload annotation thumbnail asset data.", { }, { }, { }, LogSystem))
        .then(SetAssetUri(AnnotationThumbnailAsset))
        // 6. Update asset collection metadata
        .then(GenerateAnnotationMetadata(AnnotationParams, AnnotationAsset, AnnotationThumbnailAsset))
        .then(AppendCommentMetadata(AssetSystem, ConversationAssetCollection))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetCollectionResult>(
            "ConversationSystemInternal::SetConversationAnnotation, successfully updated message asset collection metadata",
            "Failed to update message asset collection metadata.", { }, { }, { }, LogSystem))
        .then(SetMessageAssetCollection(ConversationAssetCollection))
        // 7. Send multiplayer event
        .then(
            SendConversationEvent(multiplayer::ConversationEventType::SetConversationAnnotation, ConversationAssetCollection, EventBusPtr, LogSystem))
        .then(common::continuations::AssertRequestSuccessOrErrorFromMultiplayerErrorCode(
            "ConversationSystemInternal::SetConversationAnnotation, successfully sent multiplayer event",
            MakeInvalid<multiplayer::AnnotationResult>(), LogSystem))
        // 8. Process result
        .then(CreateAnnotationResult(ConversationAssetCollection, AnnotationAsset, AnnotationThumbnailAsset))
        .then(systems::continuations::SendResult(Callback, "Successfully set annotation.", LogSystem))
        .then(common::continuations::InvokeIfExceptionInChain(LogSystem,
            [Callback]([[maybe_unused]] const csp::common::continuations::ExpectedExceptionBase& exception)
            { Callback(csp::common::continuations::GetResultExceptionOrInvalid<multiplayer::AnnotationResult>(exception)); }));
}

void ConversationSystemInternal::DeleteConversationAnnotation(const csp::common::String& ConversationId, systems::NullResultCallback Callback)
{
    auto ConversationAssetCollection = std::make_shared<AssetCollection>();

    const csp::common::String SpaceId = SpaceSystem->GetCurrentSpace().Id;

    // 1. Get conversation asset collection
    AssetSystem->GetAssetCollectionById(ConversationId)
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetCollectionResult>(
            "ConversationSystemInternal::DeleteAnnotation, successfully retrieved asset collection", "Failed to get asset collection.", { }, { }, { },
            LogSystem))
        .then(ValidateAnnotationMetadata())
        // 2. Remove annotation metadata
        .then(RemoveAnnotationMetadata(AssetSystem))
        .then(SetMessageAssetCollection(ConversationAssetCollection))
        // 3. Send multiplayer event
        .then(SendConversationEvent(
            multiplayer::ConversationEventType::DeleteConversationAnnotation, ConversationAssetCollection, EventBusPtr, LogSystem))
        .then(common::continuations::AssertRequestSuccessOrErrorFromMultiplayerErrorCode(
            "ConversationSystemInternal::DeleteAnnotation, successfully sent multiplayer event", MakeInvalid<systems::NullResult>(), LogSystem))
        // 4. Delete annoation asset
        .then(GetAnnotationAsset(AssetSystem, ConversationAssetCollection))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetsResult>(
            "ConversationSystemInternal::GetAnnotation, successfully retrieved annotation asset", "Failed to get annotation asset.", { }, { }, { },
            LogSystem))
        .then(DeleteAnnotationAsset(AssetSystem, ConversationAssetCollection))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<NullResult>(
            "ConversationSystemInternal::GetAnnotation, successfully deleted annotation asset", "Failed to deleted annotation asset.", { }, { }, { },
            LogSystem))
        // 5. Delete annoation thumbnail asset
        .then(GetAnnotationThumbnailAsset(AssetSystem, ConversationAssetCollection))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetsResult>(
            "ConversationSystemInternal::GetAnnotation, successfully retrieved annotation thumbnail asset",
            "Failed to get annotation thumbnail asset.", { }, { }, { }, LogSystem))
        .then(DeleteAnnotationAsset(AssetSystem, ConversationAssetCollection))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<NullResult>(
            "ConversationSystemInternal::GetAnnotation, successfully deleted annotation thumbnail asset",
            "Failed to deleted annotation thumbnail asset.", { }, { }, { }, LogSystem))
        // 6. Process result
        .then(systems::continuations::ReportSuccess(Callback, "Successfully deleted annotation.", LogSystem))
        .then(common::continuations::InvokeIfExceptionInChain(LogSystem,
            [Callback]([[maybe_unused]] const csp::common::continuations::ExpectedExceptionBase& exception)
            { Callback(csp::common::continuations::GetResultExceptionOrInvalid<NullResult>(exception)); }));
}

void ConversationSystemInternal::GetAnnotation(
    const csp::common::String& ConversationId, const csp::common::String& MessageId, multiplayer::AnnotationResultCallback Callback)
{
    auto MessageAssetCollection = std::make_shared<AssetCollection>();
    auto AnnotationAsset = std::make_shared<Asset>();
    auto AnnotationThumbnailAsset = std::make_shared<Asset>();

    const csp::common::String SpaceId = SpaceSystem->GetCurrentSpace().Id;

    // 1. Get message asset collection
    AssetSystem->GetAssetCollectionById(MessageId)
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetCollectionResult>(
            "ConversationSystemInternal::GetAnnotation, successfully retrieved message asset collection", "Failed to get message asset collection.",
            { }, { }, { }, LogSystem))
        .then(ValidateMessageAssetCollection(ConversationId))
        .then(ValidateAnnotationMetadata())
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetCollectionResult>(
            "ConversationSystemInternal::GetAnnotation, successfully retrieved annotation asset", "Failed to get annotation asset.", { }, { }, { },
            LogSystem))
        .then(SetMessageAssetCollection(MessageAssetCollection))
        // 3. Get annotation asset
        .then(GetAnnotationAsset(AssetSystem, MessageAssetCollection))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetsResult>(
            "ConversationSystemInternal::GetAnnotation, successfully retrieved annotation asset", "Failed to get annotation asset.", { }, { }, { },
            LogSystem))
        .then(SetAnnotationAssetFromAssets(AnnotationAsset))
        // 4. Get annotation thumbnail asset
        .then(GetAnnotationThumbnailAsset(AssetSystem, MessageAssetCollection))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetsResult>(
            "ConversationSystemInternal::GetAnnotation, successfully retrieved annotation thumbnail asset",
            "Failed to get annotation thumbnail asset.", { }, { }, { }, LogSystem))
        .then(SetAnnotationAssetFromAssets(AnnotationThumbnailAsset))
        // 5. Process result
        .then(CreateAnnotationResult(MessageAssetCollection, AnnotationAsset, AnnotationThumbnailAsset))
        .then(systems::continuations::SendResult(Callback, "Successfully retrieved annotation.", LogSystem))
        .then(common::continuations::InvokeIfExceptionInChain(LogSystem,
            [Callback]([[maybe_unused]] const csp::common::continuations::ExpectedExceptionBase& exception)
            { Callback(csp::common::continuations::GetResultExceptionOrInvalid<multiplayer::AnnotationResult>(exception)); }));
}

void ConversationSystemInternal::SetAnnotation(const csp::common::String& ConversationId, const csp::common::String& MessageId,
    const multiplayer::AnnotationUpdateParams& AnnotationParams, const systems::BufferAssetDataSource& Annotation,
    const systems::BufferAssetDataSource& AnnotationThumbnail, multiplayer::AnnotationResultCallback Callback)
{
    const csp::common::String SpaceId = SpaceSystem->GetCurrentSpace().Id;
    const csp::common::String UserId = UserSystem->GetLoginState().GetUserId();

    const common::String UniqueAssetCollectionName = ConversationSystemHelpers::GetUniqueAnnotationAssetCollectionName(SpaceId, UserId);
    const csp::common::String UniqueAnnotationAssetName = ConversationSystemHelpers::GetUniqueAnnotationAssetName(SpaceId, UserId);
    const csp::common::String UniqueAnnotationThumbnailAssetName = ConversationSystemHelpers::GetUniqueAnnotationAssetName(SpaceId, UserId);

    const csp::common::String UniqueAnnotationAssetFileName = ConversationSystemHelpers::GetUniqueAnnotationAssetFileName(SpaceId, UserId)
        + SpaceSystemHelpers::GetAssetFileExtension(Annotation.GetMimeType(), LogSystem);
    const csp::common::String UniqueAnnotationThumbnailAssetFileName = ConversationSystemHelpers::GetUniqueAnnotationAssetFileName(SpaceId, UserId)
        + SpaceSystemHelpers::GetAssetFileExtension(AnnotationThumbnail.GetMimeType(), LogSystem);

    auto MessageAssetCollection = std::make_shared<AssetCollection>();
    auto AnnotationAsset = std::make_shared<Asset>();
    auto AnnotationThumbnailAsset = std::make_shared<Asset>();

    // 1. Get message asset collection
    AssetSystem->GetAssetCollectionById(MessageId)
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetCollectionResult>(
            "ConversationSystemInternal::SetAnnotation, successfully retrieved message asset collection", "Failed to get message asset collection.",
            { }, { }, { }, LogSystem))
        .then(ValidateMessageAssetCollection(ConversationId))
        .then(SetMessageAssetCollection(MessageAssetCollection))
        // 2. Create Annotation asset
        .then(GetOrCreateAnnotationAsset(AssetSystem, MessageAssetCollection, UniqueAnnotationAssetName, EAssetType::ANNOTATION, LogSystem))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetResult>(
            "ConversationSystemInternal::SetAnnotation, successfully created annotation asset", "Failed to create annotation asset.", { }, { }, { },
            LogSystem))
        .then(SetAnnotationAsset(AnnotationAsset))
        // 3. Upload Annotation asset data
        .then(UploadAnnotationAssetData(AssetSystem, MessageAssetCollection, AnnotationAsset, Annotation, UniqueAnnotationAssetFileName))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<UriResult>(
            "ConversationSystemInternal::SetAnnotation, successfully uploaded annotation asset data", "Failed to upload annotation asset data.", { },
            { }, { }, LogSystem))
        .then(SetAssetUri(AnnotationAsset))
        // 4. Create Annotation thumbnail asset
        .then(GetOrCreateAnnotationAsset(AssetSystem, MessageAssetCollection, UniqueAnnotationAssetName, EAssetType::ANNOTATION_THUMBNAIL, LogSystem))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetResult>(
            "ConversationSystemInternal::SetAnnotation, successfully created annotation thumbnail asset",
            "Failed to create annotation thumbnail asset.", { }, { }, { }, LogSystem))
        .then(SetAnnotationAsset(AnnotationThumbnailAsset))
        // 5. Upload Annotation thumbnail asset data
        .then(UploadAnnotationAssetData(
            AssetSystem, MessageAssetCollection, AnnotationThumbnailAsset, AnnotationThumbnail, UniqueAnnotationThumbnailAssetFileName))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<UriResult>(
            "ConversationSystemInternal::SetAnnotation, successfully uploaded annotation thumbnail asset data",
            "Failed to upload annotation thumbnail asset data.", { }, { }, { }, LogSystem))
        .then(SetAssetUri(AnnotationThumbnailAsset))
        // 6. Update asset collection metadata
        .then(GenerateAnnotationMetadata(AnnotationParams, AnnotationAsset, AnnotationThumbnailAsset))
        .then(AppendCommentMetadata(AssetSystem, MessageAssetCollection))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetCollectionResult>(
            "ConversationSystemInternal::SetAnnotation, successfully updated message asset collection metadata",
            "Failed to update message asset collection metadata.", { }, { }, { }, LogSystem))
        .then(SetMessageAssetCollection(MessageAssetCollection))
        // 7. Send multiplayer event
        .then(SendConversationMessageEvent(multiplayer::ConversationEventType::SetAnnotation, MessageAssetCollection, EventBusPtr, LogSystem))
        .then(common::continuations::AssertRequestSuccessOrErrorFromMultiplayerErrorCode(
            "ConversationSystemInternal::SetAnnotation, successfully sent multiplayer event", MakeInvalid<multiplayer::AnnotationResult>(),
            LogSystem))
        // 8. Process result
        .then(CreateAnnotationResult(MessageAssetCollection, AnnotationAsset, AnnotationThumbnailAsset))
        .then(systems::continuations::SendResult(Callback, "Successfully set annotation.", LogSystem))
        .then(common::continuations::InvokeIfExceptionInChain(
            LogSystem, [Callback]([[maybe_unused]] const csp::common::continuations::ExpectedExceptionBase& exception)
            { Callback(csp::common::continuations::GetResultExceptionOrInvalid<multiplayer::AnnotationResult>(exception)); },
            [Callback]([[maybe_unused]] const std::exception& exception) { Callback(MakeInvalid<multiplayer::AnnotationResult>()); }));
}

void ConversationSystemInternal::DeleteAnnotation(
    const csp::common::String& ConversationId, const csp::common::String& MessageId, systems::NullResultCallback Callback)
{
    auto MessageAssetCollection = std::make_shared<AssetCollection>();

    const csp::common::String SpaceId = SpaceSystem->GetCurrentSpace().Id;

    // 1. Get message asset collection
    AssetSystem->GetAssetCollectionById(MessageId)
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetCollectionResult>(
            "ConversationSystemInternal::DeleteAnnotation, successfully retrieved asset collection", "Failed to get asset collection.", { }, { }, { },
            LogSystem))
        .then(ValidateMessageAssetCollection(ConversationId))
        .then(ValidateAnnotationMetadata())
        // 2. Remove annotation metadata
        .then(RemoveAnnotationMetadata(AssetSystem))
        .then(SetMessageAssetCollection(MessageAssetCollection))
        // 3. Send multiplayer event
        .then(SendConversationMessageEvent(multiplayer::ConversationEventType::DeleteAnnotation, MessageAssetCollection, EventBusPtr, LogSystem))
        .then(common::continuations::AssertRequestSuccessOrErrorFromMultiplayerErrorCode(
            "ConversationSystemInternal::DeleteAnnotation, successfully sent multiplayer event", MakeInvalid<systems::NullResult>(), LogSystem))
        // 4. Delete annoation asset
        .then(GetAnnotationAsset(AssetSystem, MessageAssetCollection))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetsResult>(
            "ConversationSystemInternal::GetAnnotation, successfully retrieved annotation asset", "Failed to get annotation asset.", { }, { }, { },
            LogSystem))
        .then(DeleteAnnotationAsset(AssetSystem, MessageAssetCollection))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<NullResult>(
            "ConversationSystemInternal::GetAnnotation, successfully deleted annotation asset", "Failed to deleted annotation asset.", { }, { }, { },
            LogSystem))
        // 5. Delete annoation thumbnail asset
        .then(GetAnnotationThumbnailAsset(AssetSystem, MessageAssetCollection))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetsResult>(
            "ConversationSystemInternal::GetAnnotation, successfully retrieved annotation thumbnail asset",
            "Failed to get annotation thumbnail asset.", { }, { }, { }, LogSystem))
        .then(DeleteAnnotationAsset(AssetSystem, MessageAssetCollection))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<NullResult>(
            "ConversationSystemInternal::GetAnnotation, successfully deleted annotation thumbnail asset",
            "Failed to deleted annotation thumbnail asset.", { }, { }, { }, LogSystem))
        // 6. Process result
        .then(systems::continuations::ReportSuccess(Callback, "Successfully deleted annotation.", LogSystem))
        .then(common::continuations::InvokeIfExceptionInChain(LogSystem,
            [Callback]([[maybe_unused]] const csp::common::continuations::ExpectedExceptionBase& exception)
            { Callback(csp::common::continuations::GetResultExceptionOrInvalid<NullResult>(exception)); }));
}

void ConversationSystemInternal::GetAnnotationThumbnailsForConversation(
    const csp::common::String& ConversationId, multiplayer::AnnotationThumbnailCollectionResultCallback Callback)
{
    const csp::common::String SpaceId = SpaceSystem->GetCurrentSpace().Id;

    // 1. Get all message asset collections
    FindMessageAssetCollections(AssetSystem, ConversationId, SpaceId)()
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetCollectionsResult>(
            "ConversationSystemInternal::GetAnnotationThumbnailsForConversation, successfully retrieved message asset collections",
            "Failed to get message asset collections.", { }, { }, { }, LogSystem))
        // 2. Get all annotation thumbnail assets
        .then(GetAnnotationAssetIdsFromCollections())
        .then(GetThumbnailAssetsFromMap(AssetSystem))
        .then(systems::continuations::AssertRequestSuccessOrErrorFromResult<AssetsResult>(
            "ConversationSystemInternal::GetAnnotationThumbnailsForConversation, successfully retrieved thumbnail assets",
            "Failed to get thumbnail assets.", { }, { }, { }, LogSystem))
        // 3. Process result
        .then(CreateAnnotationThumbnailCollectionResult())
        .then(systems::continuations::SendResult(Callback, "Successfully retrieved annotation thumbnails.", LogSystem))
        .then(common::continuations::InvokeIfExceptionInChain(LogSystem,
            [Callback]([[maybe_unused]] const csp::common::continuations::ExpectedExceptionBase& exception)
            { Callback(csp::common::continuations::GetResultExceptionOrInvalid<multiplayer::AnnotationThumbnailCollectionResult>(exception)); }));
}

void ConversationSystemInternal::RegisterComponent(csp::multiplayer::ConversationSpaceComponent* Component)
{
    Components.insert(Component);
    FlushEvents();
}

void ConversationSystemInternal::DeregisterComponent(csp::multiplayer::ConversationSpaceComponent* Component) { Components.erase(Component); }

void ConversationSystemInternal::RegisterSystemCallback()
{
    if (!EventBusPtr)
    {
        LogSystem.LogMsg(csp::common::LogLevel::Error,
            "Error: Failed to register ConversationSystemInternal. NetworkEventBus must be instantiated in the MultiplayerConnection first.");
        return;
    }

    EventBusPtr->ListenConversationEvent("CSPInternal::ConversationSystemInternal",
        [this](const csp::common::ConversationNetworkEventData& NetworkEventData)
        {
            if (TrySendEvent(NetworkEventData) == false)
            {
                // If component doesn't exist, add it to the queue for processing later
                std::unique_ptr<csp::common::ConversationNetworkEventData> EventDataCopy
                    = std::make_unique<csp::common::ConversationNetworkEventData>(NetworkEventData);
                Events.push_back(std::move(EventDataCopy));
            }
        });
}

void ConversationSystemInternal::FlushEvents()
{
    for (auto It = std::begin(Events); It != std::end(Events);)
    {
        if (TrySendEvent(**It))
        {
            // Event has now been processed, so remove
            It = Events.erase(It);
        }
        else
        {
            ++It;
        }
    }
}

bool ConversationSystemInternal::TrySendEvent(const csp::common::ConversationNetworkEventData& Params)
{
    for (const auto& Component : Components)
    {
        if (Component->GetConversationId() == Params.MessageInfo.ConversationId)
        {
            if (Component->ConversationUpdateCallback != nullptr)
            {
                Component->ConversationUpdateCallback(Params);
                return true;
            }
        }
    }

    return false;
}
}
