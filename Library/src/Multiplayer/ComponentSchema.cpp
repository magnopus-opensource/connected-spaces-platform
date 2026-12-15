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

#include "Multiplayer/ComponentSchema.h"

#include "CSP/Common/Systems/Log/LogSystem.h"
#include "Common/Convert.h"
#include "Common/Result.h"
#include "Multiplayer/ComponentBaseKeys.h"
#include "Multiplayer/ComponentSchemaHelpers.h"
#include "Multiplayer/MCS/MCSTypes.h"
#include "Multiplayer/MCSComponentPacker.h"
#include "Json/JsonSerializer.h"

#include <fmt/format.h>
#include <rapidjson/document.h>
#include <rapidjson/prettywriter.h>
#include <rapidjson/reader.h>
#include <rapidjson/stringbuffer.h>

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <variant>
#include <vector>

namespace csp::multiplayer::schema
{

namespace
{
    void SerializeDefaultValue(csp::json::JsonSerializer& Serializer, const std::string& Value)
    {
        Serializer.SerializeMember("type", "string");
        Serializer.SerializeMember("defaultValue", Value);
    }

    void SerializeDefaultValue(csp::json::JsonSerializer& Serializer, float Value)
    {
        Serializer.SerializeMember("type", "float");
        Serializer.SerializeMember("defaultValue", Value);
    }

    void SerializeDefaultValue(csp::json::JsonSerializer& Serializer, double Value)
    {
        Serializer.SerializeMember("type", "double");
        Serializer.SerializeMember("defaultValue", Value);
    }

    void SerializeDefaultValue(csp::json::JsonSerializer& Serializer, int64_t Value)
    {
        Serializer.SerializeMember("type", "int");
        Serializer.SerializeMember("defaultValue", Value);
    }

    void SerializeDefaultValue(csp::json::JsonSerializer& Serializer, bool Value)
    {
        Serializer.SerializeMember("type", "bool");
        Serializer.SerializeMember("defaultValue", Value);
    }

    void SerializeDefaultValue(csp::json::JsonSerializer& Serializer, const csp::common::Vector2& Vector)
    {
        Serializer.SerializeMember("type", "vec2");
        Serializer.SerializeMember("defaultValue", std::vector<float> { Vector.X, Vector.Y });
    }

    void SerializeDefaultValue(csp::json::JsonSerializer& Serializer, const csp::common::Vector3& Vector)
    {
        Serializer.SerializeMember("type", "vec3");
        Serializer.SerializeMember("defaultValue", std::vector<float> { Vector.X, Vector.Y, Vector.Z });
    }

    void SerializeDefaultValue(csp::json::JsonSerializer& Serializer, const csp::common::Vector4& Vector)
    {
        Serializer.SerializeMember("type", "vec4");
        Serializer.SerializeMember("defaultValue", std::vector<float> { Vector.X, Vector.Y, Vector.Z, Vector.W });
    }

    void SerializeDefaultValue(csp::json::JsonSerializer& Serializer, const std::unordered_map<std::string, std::string>& Value)
    {
        Serializer.SerializeMember("type", "stringToStringMap");
        Serializer.SerializeMember("defaultValue", std::map<std::string, std::string>(Value.begin(), Value.end()));
    }

    template <typename T> void SerializeConstraint(csp::json::JsonSerializer&, const PlainValue<T>&)
    {
        // Unconstrained, so there is nothing to write.
    }

    template <typename T> void SerializeConstraint(csp::json::JsonSerializer& Serializer, const BoundedValue<T>& Value)
    {
        Serializer.SerializeMember("range", Value.Range);
    }

    template <typename T> void SerializeConstraint(csp::json::JsonSerializer& Serializer, const EnumeratedValue<T>& Value)
    {
        Serializer.SerializeMember("options", Value.Options);
    }

    bool IsFloatArray(const rapidjson::Value& Value, rapidjson::SizeType ExpectedSize)
    {
        if (!Value.IsArray() || Value.Size() != ExpectedSize)
        {
            return false;
        }

        const auto& Array = Value.GetArray();
        return std::all_of(Array.begin(), Array.end(), [](const auto& Element) { return Element.IsNumber(); });
    }

    template <typename T> std::optional<T> TryParse(const rapidjson::Value& Value);

    template <> std::optional<std::string> TryParse<std::string>(const rapidjson::Value& Value)
    {
        if (!Value.IsString())
        {
            return std::nullopt;
        }

        return std::string { Value.GetString() };
    }

    template <> std::optional<csp::common::String> TryParse<csp::common::String>(const rapidjson::Value& Value)
    {
        if (!Value.IsString())
        {
            return std::nullopt;
        }

        return csp::common::String { Value.GetString() };
    }

    template <> std::optional<float> TryParse<float>(const rapidjson::Value& Value)
    {
        if (!Value.IsNumber())
        {
            return std::nullopt;
        }

        return Value.GetFloat();
    }

    template <> std::optional<double> TryParse<double>(const rapidjson::Value& Value)
    {
        if (!Value.IsNumber())
        {
            return std::nullopt;
        }

        return Value.GetDouble();
    }

    template <> std::optional<int64_t> TryParse<int64_t>(const rapidjson::Value& Value)
    {
        if (!Value.IsInt64())
        {
            return std::nullopt;
        }

        return Value.GetInt64();
    }

    template <> std::optional<bool> TryParse<bool>(const rapidjson::Value& Value)
    {
        if (!Value.IsBool())
        {
            return std::nullopt;
        }

        return Value.GetBool();
    }

    template <> std::optional<uint32_t> TryParse<uint32_t>(const rapidjson::Value& Value)
    {
        if (!Value.IsUint())
        {
            return std::nullopt;
        }

        return Value.GetUint();
    }

    template <> std::optional<uint64_t> TryParse<uint64_t>(const rapidjson::Value& Value)
    {
        if (!Value.IsUint64())
        {
            return std::nullopt;
        }

        return Value.GetUint64();
    }

    template <>
    std::optional<std::unordered_map<std::string, std::string>> TryParse<std::unordered_map<std::string, std::string>>(const rapidjson::Value& Value)
    {
        if (!Value.IsObject())
        {
            return std::nullopt;
        }

        auto Entries = std::unordered_map<std::string, std::string>();

        for (const auto& Member : Value.GetObject())
        {
            if (!Member.value.IsString())
            {
                return std::nullopt;
            }

            Entries.emplace(Member.name.GetString(), Member.value.GetString());
        }

        return Entries;
    }

    template <> std::optional<csp::common::Vector2> TryParse<csp::common::Vector2>(const rapidjson::Value& Value)
    {
        if (!IsFloatArray(Value, 2))
        {
            return std::nullopt;
        }

        return csp::common::Vector2 {
            Value[0].GetFloat(),
            Value[1].GetFloat(),
        };
    }

    template <> std::optional<csp::common::Vector3> TryParse<csp::common::Vector3>(const rapidjson::Value& Value)
    {
        if (!IsFloatArray(Value, 3))
        {
            return std::nullopt;
        }

        return csp::common::Vector3 {
            Value[0].GetFloat(),
            Value[1].GetFloat(),
            Value[2].GetFloat(),
        };
    }

    template <> std::optional<csp::common::Vector4> TryParse<csp::common::Vector4>(const rapidjson::Value& Value)
    {
        if (!IsFloatArray(Value, 4))
        {
            return std::nullopt;
        }

        return csp::common::Vector4 {
            Value[0].GetFloat(),
            Value[1].GetFloat(),
            Value[2].GetFloat(),
            Value[3].GetFloat(),
        };
    }

    using ParseError = csp::common::ResultError;

    template <typename T> using ParseResult = csp::common::Result<T>;

    template <typename T> ParseResult<T> TryParseRequired(const rapidjson::Value& Object, const char* Key)
    {
        if (!Object.HasMember(Key))
        {
            return ParseError { fmt::format("required field '{}' is missing", Key) };
        }

        auto Parsed = TryParse<T>(Object[Key]);

        if (!Parsed)
        {
            return ParseError { fmt::format("required field '{}' has unexpected type", Key) };
        }

        return std::move(*Parsed);
    }

    template <typename T> ParseResult<Range<T>> TryParseRange(const rapidjson::Value& Value)
    {
        if (!Value.IsObject())
        {
            return ParseError { "'range' must be a JSON object" };
        }

        const auto Min = TryParseRequired<T>(Value, "min");

        if (!Min)
        {
            return ParseError { fmt::format("range: {}", Min.GetError().Description) };
        }

        const auto Max = TryParseRequired<T>(Value, "max");

        if (!Max)
        {
            return ParseError { fmt::format("range: {}", Max.GetError().Description) };
        }

        return Range<T> {
            *Min,
            *Max,
        };
    }

    template <typename T> ParseResult<SchemaOption<T>> TryParseOption(const rapidjson::Value& Value)
    {
        if (!Value.IsObject())
        {
            return ParseError { "option must be a JSON object" };
        }

        auto Name = TryParseRequired<csp::common::String>(Value, "name");

        if (!Name)
        {
            return std::move(Name.GetError());
        }

        auto OptionValue = TryParseRequired<T>(Value, "value");

        if (!OptionValue)
        {
            return std::move(OptionValue.GetError());
        }

        return SchemaOption<T> {
            std::move(*Name),
            std::move(*OptionValue),
        };
    }

    template <typename T> ParseResult<std::vector<SchemaOption<T>>> TryParseOptions(const rapidjson::Value& Value)
    {
        if (!Value.IsArray())
        {
            return ParseError { "'options' must be a JSON array" };
        }

        auto Options = std::vector<SchemaOption<T>> { };
        const auto Entries = Value.GetArray();

        for (auto Index = rapidjson::SizeType { 0 }; Index < Entries.Size(); ++Index)
        {
            auto Option = TryParseOption<T>(Entries[Index]);

            if (!Option)
            {
                return ParseError { fmt::format("options[{}]: {}", Index, Option.GetError().Description) };
            }

            Options.push_back(std::move(*Option));
        }

        return std::move(Options);
    }

    template <typename T> ParseResult<std::optional<T>> TryParseOptional(const rapidjson::Value& Object, const char* Key)
    {
        if (!Object.HasMember(Key))
        {
            return ParseResult<std::optional<T>> { std::nullopt };
        }

        auto Parsed = TryParse<T>(Object[Key]);

        if (!Parsed)
        {
            return ParseError { fmt::format("optional field '{}' has unexpected type", Key) };
        }

        return ParseResult<std::optional<T>> { std::move(*Parsed) };
    }

    template <typename T> ParseResult<PropertyValue> TryParsePlainValue(const rapidjson::Value& Object)
    {
        auto Default = TryParseRequired<T>(Object, "defaultValue");

        if (!Default)
        {
            return std::move(Default.GetError());
        }

        return ParseResult<PropertyValue> { PlainValue<T> { std::move(*Default) } };
    }

    template <typename T> ParseResult<PropertyValue> TryParseBoundedValue(const rapidjson::Value& Object)
    {
        auto Default = TryParseRequired<T>(Object, "defaultValue");

        if (!Default)
        {
            return std::move(Default.GetError());
        }

        auto Bounds = TryParseRange<T>(Object["range"]);

        if (!Bounds)
        {
            return std::move(Bounds.GetError());
        }

        return ParseResult<PropertyValue> { BoundedValue<T> {
            std::move(*Default),
            std::move(*Bounds),
        } };
    }

    template <typename T> ParseResult<PropertyValue> TryParseEnumeratedValue(const rapidjson::Value& Object)
    {
        auto Default = TryParseRequired<T>(Object, "defaultValue");

        if (!Default)
        {
            return std::move(Default.GetError());
        }

        auto Options = TryParseOptions<T>(Object["options"]);

        if (!Options)
        {
            return std::move(Options.GetError());
        }

        return ParseResult<PropertyValue> { EnumeratedValue<T> {
            std::move(*Default),
            std::move(*Options),
        } };
    }

    template <typename T> inline constexpr bool SupportsRangeV = std::is_same_v<T, float> || std::is_same_v<T, double> || std::is_same_v<T, int64_t>;

    template <typename T>
    inline constexpr bool SupportsOptionsV
        = std::is_same_v<T, float> || std::is_same_v<T, double> || std::is_same_v<T, int64_t> || std::is_same_v<T, std::string>;

    template <typename T> ParseResult<PropertyValue> TryParseValue(const std::string& Type, const rapidjson::Value& Object)
    {
        if (Object.HasMember("range") && Object.HasMember("options"))
        {
            return ParseError { "'range' and 'options' cannot both be present" };
        }

        if (Object.HasMember("range"))
        {
            if constexpr (SupportsRangeV<T>)
            {
                return TryParseBoundedValue<T>(Object);
            }
            else
            {
                return ParseError { fmt::format("'range' is not supported for type '{}'", Type) };
            }
        }

        if (Object.HasMember("options"))
        {
            if constexpr (SupportsOptionsV<T>)
            {
                return TryParseEnumeratedValue<T>(Object);
            }
            else
            {
                return ParseError { fmt::format("'options' is not supported for type '{}'", Type) };
            }
        }

        return TryParsePlainValue<T>(Object);
    }

    ParseResult<PropertyValue> TryParseValue(const std::string& Type, const rapidjson::Value& Object)
    {
        if (Type == "string")
        {
            return TryParseValue<std::string>(Type, Object);
        }

        if (Type == "float")
        {
            return TryParseValue<float>(Type, Object);
        }

        if (Type == "double")
        {
            return TryParseValue<double>(Type, Object);
        }

        if (Type == "int")
        {
            return TryParseValue<int64_t>(Type, Object);
        }

        if (Type == "bool")
        {
            return TryParseValue<bool>(Type, Object);
        }

        if (Type == "vec2")
        {
            return TryParseValue<csp::common::Vector2>(Type, Object);
        }

        if (Type == "vec3")
        {
            return TryParseValue<csp::common::Vector3>(Type, Object);
        }

        if (Type == "vec4")
        {
            return TryParseValue<csp::common::Vector4>(Type, Object);
        }

        if (Type == "stringToStringMap")
        {
            return TryParseValue<std::unordered_map<std::string, std::string>>(Type, Object);
        }

        return ParseError { fmt::format("unknown type '{}'", Type) };
    }

    ParseResult<ComponentProperty> TryParseProperty(const rapidjson::Value& Value)
    {
        if (!Value.IsObject())
        {
            return ParseError { "property must be a JSON object" };
        }

        const auto Key = TryParseRequired<uint32_t>(Value, "key");

        if (!Key)
        {
            return Key.GetError();
        }

        auto Name = TryParseRequired<csp::common::String>(Value, "name");

        if (!Name)
        {
            return std::move(Name.GetError());
        }

        const auto Type = TryParseRequired<std::string>(Value, "type");

        if (!Type)
        {
            return Type.GetError();
        }

        auto ParsedValue = TryParseValue(*Type, Value);

        if (!ParsedValue)
        {
            return std::move(ParsedValue.GetError());
        }

        const auto Scriptable = TryParseOptional<bool>(Value, "scriptable");

        if (!Scriptable)
        {
            return Scriptable.GetError();
        }

        return ComponentProperty {
            static_cast<ComponentProperty::KeyType>(*Key),
            std::move(*Name),
            std::move(*ParsedValue),
            *Scriptable,
        };
    }

    ParseResult<csp::common::Array<ComponentProperty>> TryParseProperties(rapidjson::Value::ConstArray JsonProperties)
    {
        auto Properties = std::vector<ComponentProperty> { };

        for (auto Index = rapidjson::SizeType { 0 }; Index < JsonProperties.Size(); ++Index)
        {
            auto Property = TryParseProperty(JsonProperties[Index]);

            if (!Property)
            {
                return ParseError { fmt::format("properties[{}]: {}", Index, Property.GetError().Description) };
            }

            Properties.push_back(std::move(*Property));
        }

        return csp::common::Convert(Properties);
    }

    ParseResult<ComponentSchema> TryParseSchema(const rapidjson::Value& Value)
    {
        if (!Value.IsObject())
        {
            return ParseError { "schema must be a JSON object" };
        }

        const auto TypeId = TryParseRequired<uint64_t>(Value, "typeId");

        if (!TypeId)
        {
            return TypeId.GetError();
        }

        auto Name = TryParseRequired<csp::common::String>(Value, "name");

        if (!Name)
        {
            return std::move(Name.GetError());
        }

        if (!Value.HasMember("properties"))
        {
            return ParseError { "required field 'properties' is missing" };
        }

        if (!Value["properties"].IsArray())
        {
            return ParseError { "required field 'properties' has unexpected type" };
        }

        auto Properties = TryParseProperties(Value["properties"].GetArray());

        if (!Properties)
        {
            return ParseError { fmt::format("{}: {}", (*Name).c_str(), Properties.GetError().Description) };
        }

        const auto Scriptable = TryParseOptional<bool>(Value, "scriptable");

        if (!Scriptable)
        {
            return Scriptable.GetError();
        }

        return ComponentSchema {
            *TypeId,
            std::move(*Name),
            std::move(*Properties),
            *Scriptable,
        };
    }

} // namespace

template <typename T> void ToJson(csp::json::JsonSerializer& Serializer, const Range<T>& Bounds)
{
    Serializer.SerializeMember("min", Bounds.Min);
    Serializer.SerializeMember("max", Bounds.Max);
}

template <typename T> void ToJson(csp::json::JsonSerializer& Serializer, const SchemaOption<T>& Option)
{
    Serializer.SerializeMember("name", Option.Name);
    Serializer.SerializeMember("value", Option.Value);
}

void ToJson(csp::json::JsonSerializer& Serializer, const ComponentProperty& Property)
{
    Serializer.SerializeMember("key", static_cast<uint32_t>(Property.Key));
    Serializer.SerializeMember("name", Property.Name);

    std::visit(
        [&Serializer](const auto& Value)
        {
            SerializeDefaultValue(Serializer, Value.Default);
            SerializeConstraint(Serializer, Value);
        },
        Property.Value);

    if (Property.IsScriptable)
    {
        Serializer.SerializeMember("scriptable", *Property.IsScriptable);
    }
}

void ToJson(csp::json::JsonSerializer& Serializer, const ComponentSchema& Schema)
{
    Serializer.SerializeMember("typeId", Schema.TypeId);
    Serializer.SerializeMember("name", Schema.Name);
    Serializer.SerializeMember("properties", Schema.Properties);

    if (Schema.IsScriptable)
    {
        Serializer.SerializeMember("scriptable", *Schema.IsScriptable);
    }
}

// False positive inside RapidJson
// NOLINTNEXTLINE(clang-analyzer-core.NullPointerArithm)
csp::common::String ComponentSchema::ToJson(const ComponentSchema& Schema) { return csp::json::JsonSerializer::Serialize(Schema); }

csp::common::Optional<ComponentSchema> ComponentSchema::FromJson(const csp::common::String& Json)
{
    auto Doc = rapidjson::Document { };
    Doc.Parse(Json.c_str());

    if (Doc.HasParseError())
    {
        return { };
    }

    auto Schema = TryParseSchema(Doc);

    if (!Schema)
    {
        return { };
    }

    return std::move(*Schema);
}

csp::common::String ComponentSchemasToJson(const csp::common::Array<ComponentSchema>& Schemas)
{
    const auto Compact = csp::json::JsonSerializer::Serialize(Schemas);

    auto Stream = rapidjson::StringStream { Compact.c_str() };
    auto Buffer = rapidjson::StringBuffer { };
    auto Writer = rapidjson::PrettyWriter<rapidjson::StringBuffer> { Buffer };

    rapidjson::Reader { }.Parse(Stream, Writer);

    return Buffer.GetString();
}

csp::common::Array<ComponentSchema> ComponentSchemasFromJson(
    const csp::common::List<csp::common::String>& JsonDocuments, csp::common::LogSystem& LogSystem)
{
    auto Collected = std::vector<ComponentSchema> { };

    for (const auto& JsonDoc : JsonDocuments)
    {
        auto Doc = rapidjson::Document { };
        Doc.Parse(JsonDoc.c_str());

        if (Doc.HasParseError() || !Doc.IsArray())
        {
            LogSystem.LogMsg(csp::common::LogLevel::Warning, "ComponentSchemasFromJson: skipping document, expected a top-level JSON array");
            continue;
        }

        for (const auto& Element : Doc.GetArray())
        {
            auto Schema = TryParseSchema(Element);

            if (!Schema)
            {
                LogSystem.LogMsg(csp::common::LogLevel::Warning,
                    fmt::format("ComponentSchemasFromJson: skipping entry: {}", Schema.GetError().Description).c_str());
                continue;
            }

            Collected.push_back(std::move(*Schema));
        }
    }

    return csp::common::Convert(Collected);
}

bool ComponentSchema::operator==(const ComponentSchema& Other) const
{
    return TypeId == Other.TypeId && Name == Other.Name && Properties == Other.Properties && IsScriptable == Other.IsScriptable;
}

bool ComponentSchema::operator!=(const ComponentSchema& Other) const { return !(*this == Other); }

bool IsCompatible(const ComponentSchema& Original, const ComponentSchema& Updated, csp::common::LogSystem* LogSystem)
{
    if (Original.Name != Updated.Name)
    {
        if (LogSystem != nullptr)
        {
            LogSystem->LogMsg(csp::common::LogLevel::Warning,
                fmt::format("Schema name mismatch: expected '{}', got '{}'.", Original.Name.c_str(), Updated.Name.c_str()).c_str());
        }
        return false;
    }

    auto UpdatedByKey = std::unordered_map<ComponentProperty::KeyType, ComponentProperty> { };
    for (const auto& Property : Updated.Properties)
    {
        UpdatedByKey.emplace(Property.Key, Property);
    }

    const auto LogOnMismatch = [LogSystem](auto Predicate)
    {
        return [LogSystem, Predicate](const auto& Property)
        {
            const auto Result = Predicate(Property);
            if (!Result && LogSystem != nullptr)
            {
                LogSystem->LogMsg(csp::common::LogLevel::Warning,
                    fmt::format("Incompatible property: key {}, name '{}'.", Property.Key, Property.Name.c_str()).c_str());
            }
            return Result;
        };
    };

    return std::all_of(Original.Properties.begin(), Original.Properties.end(),
        LogOnMismatch(
            [&UpdatedByKey](const auto& Property)
            {
                const auto It = UpdatedByKey.find(Property.Key);
                return It != UpdatedByKey.end() && It->second == Property;
            }));
}

void CheckComponentProperties(uint64_t EntityId, uint16_t ComponentId, const ComponentSchema& Schema,
    const std::map<uint16_t, mcs::ItemComponentData>& ComponentData, csp::common::LogSystem* LogSystem)
{

    for (const auto& [Key, Data] : ComponentData)
    {
        // Keys in the base range belong to every component (its name, its type, etc), and aren't described by schemas.
        if (Key >= COMPONENT_BASE_KEYS_START)
        {
            continue;
        }

        const auto PropertySchema = std::find_if(
            Schema.Properties.begin(), Schema.Properties.end(), [Key = Key](const ComponentProperty& Property) { return Property.Key == Key; });

        /*
         * If we get something that can't be supported at the type level, like expecting a differently sized array, etc,
         * then we are incompatible.
         * Do this first, to make sure any unknown data we might allow into the system can at least be converted into a valid type.
         * This is probably a latent bug if it happens, as it will almost certainly cause a throw out of ReplicatedValue, and in online modes this
         * will happen in the event loop, terminating the SignalR connection entirely and causing a random seeming disconnect.
         */
        csp::common::ReplicatedValue ConvertedValue = { };
        try
        {
            ConvertedValue = csp::multiplayer::ToReplicatedValue(Data);
        }
        catch (const std::exception& ConversionError)
        {
            if (LogSystem != nullptr)
            {
                LogSystem->LogMsg(csp::common::LogLevel::Warning,
                    fmt::format("Incompatible property in entity {}, component {} '{}', property {} '{}'. Data Conversion Error: {}.", EntityId,
                        ComponentId, Schema.Name.c_str(), Key,
                        PropertySchema == Schema.Properties.end() ? "Unknown Property" : PropertySchema->Name.c_str(), ConversionError.what())
                        .c_str());
            }

            continue;
        }

        /*
         * If we couldn't find the property key in the schemas, then this is an unknown property to us.
         * This is fine! We expect unknown properties, schemas evolve, we don't want to only allow lockstep versions to interoperate.
         * However, warn the user, they may want to know
         */
        if (PropertySchema == Schema.Properties.end())
        {
            if (LogSystem != nullptr)
            {
                LogSystem->LogMsg(csp::common::LogLevel::Verbose,
                    fmt::format("Unknown property in entity {}, component {} '{}'. Property {} is not in the schema. It may have been "
                                "written by a newer client, so its value has been kept.",
                        EntityId, ComponentId, Schema.Name.c_str(), Key)
                        .c_str());
            }
            continue;
        }

        /*
         * This is a bit more severe. We know about the property, but it does not agree with us. Maybe the type has changed.
         * This could lead to data corruption. We merely warn about this though for now, this was the implicit behavior before we did any validation,
         * and when we change this, we could "break" very old spaces (ie, cause spaces that were semi-broken to become fully unloadable).
         */
        if (const auto Result = schema::Validate(*PropertySchema, ConvertedValue); !Result)
        {

            if (LogSystem != nullptr)
            {
                LogSystem->LogMsg(csp::common::LogLevel::Warning,
                    fmt::format("Incompatible property in entity {}, component {} '{}', property {} '{}'. Validation Error: {}.", EntityId,
                        ComponentId, Schema.Name.c_str(), Key, PropertySchema->Name.c_str(), Result.GetError().Description)
                        .c_str());
            }

            continue;
        }
    }
}

} // namespace csp::multiplayer::schema
