#include "TextComponent.h"

namespace SceneEditor {

namespace {

using NaraGame::MiniJson::Value;

const char* AlignName(TextAlign a) {
    switch (a) {
        case TextAlign::Left:   return "Left";
        case TextAlign::Center: return "Center";
        case TextAlign::Right:  return "Right";
    }
    return "Left";
}

TextAlign ParseAlign(const std::string& s, TextAlign def) {
    if (s == "Left")   return TextAlign::Left;
    if (s == "Center") return TextAlign::Center;
    if (s == "Right")  return TextAlign::Right;
    return def;
}

Value ColorToJson(const NaraGame::Color& c) {
    Value arr = Value::MakeArray();
    arr.Push(Value::MakeNumber(c.r));
    arr.Push(Value::MakeNumber(c.g));
    arr.Push(Value::MakeNumber(c.b));
    arr.Push(Value::MakeNumber(c.a));
    return arr;
}

NaraGame::Color JsonToColor(const Value* node, const NaraGame::Color& def) {
    if (!node || !node->IsArray() || node->arrayValue.size() < 4) return def;
    auto pick = [&](size_t i) {
        const Value& v = node->arrayValue[i];
        return v.IsNumber() ? float(v.numberValue) : 0.0f;
    };
    return {pick(0), pick(1), pick(2), pick(3)};
}

Value Vec2ToJson(const NaraGame::Vec2& v) {
    Value arr = Value::MakeArray();
    arr.Push(Value::MakeNumber(v.x));
    arr.Push(Value::MakeNumber(v.y));
    return arr;
}

NaraGame::Vec2 JsonToVec2(const Value* node, const NaraGame::Vec2& def) {
    if (!node || !node->IsArray() || node->arrayValue.size() < 2) return def;
    auto pick = [&](size_t i) {
        const Value& v = node->arrayValue[i];
        return v.IsNumber() ? float(v.numberValue) : 0.0f;
    };
    return {pick(0), pick(1)};
}

} // namespace

void TextComponent::Serialize(Value& out) const {
    out.Add("font",         Value::MakeString(font.ToString()));
    out.Add("text",         Value::MakeString(text));
    out.Add("color",        ColorToJson(color));
    out.Add("glyphSize",    Vec2ToJson(glyphSize));
    out.Add("spacing",      Value::MakeNumber(spacing));
    out.Add("align",        Value::MakeString(AlignName(align)));
    out.Add("sortingLayer", Value::MakeString(sortingLayer));
    out.Add("orderInLayer", Value::MakeNumber(orderInLayer));
}

void TextComponent::Deserialize(const Value& obj) {
    font         = AssetGuid::FromString(obj.GetString("font"));
    text         = obj.GetString("text", "Text");
    color        = JsonToColor(obj.Find("color"), NaraGame::Color::White());
    glyphSize    = JsonToVec2(obj.Find("glyphSize"), {0.5f, 0.5f});
    spacing      = float(obj.GetNumber("spacing", 0.0));
    align        = ParseAlign(obj.GetString("align"), TextAlign::Left);
    sortingLayer = obj.GetString("sortingLayer", "Default");
    orderInLayer = obj.GetInt("orderInLayer", 0);
}

} // namespace SceneEditor
