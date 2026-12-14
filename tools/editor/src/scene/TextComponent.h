#pragma once

#include "../asset/AssetGuid.h"
#include "Component.h"

#include <NaraGame/math/Vec2.h>
#include <NaraGame/renderer/rhi/RHITypes.h>

#include <string>

namespace SceneEditor {

enum class TextAlign { Left = 0, Center = 1, Right = 2 };

// Minimal bitmap-font text renderer. Draws `text` as one quad per
// character, each sourced from a named sub-sprite on `font` (a regular
// sprite-sheet texture, sliced in the Sprite Editor the same way any
// other atlas is). The sub-sprite name for a character is its decimal
// ASCII code (e.g. "65" for 'A', "32" for a space) -- a font atlas
// just needs one sub-sprite per glyph named that way. Characters with
// no matching sub-sprite are skipped but still advance the cursor by
// `glyphSize.x + spacing`, so misaligned atlases don't collapse the
// rest of the string onto one spot.
//
// This is intentionally not a general UI/layout system (no word-wrap,
// no rich text, no 9-slice panels) -- it is the "at least one text
// component" + HUD/label building block the engine was missing.
class TextComponent final : public Component {
public:
    AssetGuid       font;                  // sprite-sheet texture; invalid = unassigned
    std::string     text = "Text";
    NaraGame::Color color = NaraGame::Color::White();
    NaraGame::Vec2  glyphSize = {0.5f, 0.5f}; // world-units per character cell
    float           spacing = 0.0f;           // extra gap between glyphs, world-units
    TextAlign       align = TextAlign::Left;
    std::string     sortingLayer = "Default";
    int             orderInLayer = 0;

    static const char* StaticTypeName() { return "Text"; }
    const char* TypeName() const override { return StaticTypeName(); }

    void Serialize(NaraGame::MiniJson::Value& out) const override;
    void Deserialize(const NaraGame::MiniJson::Value& obj) override;
};

} // namespace SceneEditor
