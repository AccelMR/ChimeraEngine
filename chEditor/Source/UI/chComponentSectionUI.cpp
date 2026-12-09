/************************************************************************/
/**
 * @file chComponentSectionUI.cpp
 * @author AccelMR
 * @date 2026/12/09
 * @brief The header every component section of the Object Inspector shares, and Add
 *        Component.
 */
/************************************************************************/
#include "chComponentSectionUI.h"

#include "chAlgorithm.h"
#include "chAnimatorComponent.h"
#include "chAssetDragDrop.h"
#include "chAssetManager.h"
#include "chCameraComponent.h"
#include "chComponentEditor.h"
#include "chComponentRegister.h"
#include "chEditorScene.h"
#include "chFileStream.h"
#include "chGameObject.h"
#include "chLightComponent.h"
#include "chModelComponent.h"
#include "chScriptAsset.h"
#include "chScriptComponent.h"
#include "chShapeComponent.h"
#include "chSkyLightComponent.h"
#include "chSpriteAnimatorComponent.h"
#include "chSpriteComponent.h"
#include "chStringUtils.h"

#include "imgui.h"

#include "../../Content/Fonts/IconsFontAwsome5.h"

namespace chEngineSDK {
namespace {
enum class SectionAction
{
  None,
  Reset,
  Remove,
  MoveUp,
  MoveDown,
  Copy,
  Paste
};

// Picked in a menu while the sections are drawn; applied by applyPending.
struct PendingAction
{
  const Component* component = nullptr;
  SectionAction action = SectionAction::None;
};

PendingAction g_pending;

// Copy keeps the serialized data, so Paste works on any object, also after the source is
// gone.
struct ComponentClipboard
{
  UUID typeId = UUID::null();
  Vector<uint8> data;
};

ComponentClipboard g_clipboard;

// Typed into by the Add Component popup.
ANSICHAR g_addSearch[64] = "";
// The project's scripts, listed only while the popup is open.
Vector<SPtr<IAsset>> g_addScripts;

constexpr uint32 kLightGroup = 1;

struct BuiltInType
{
  UUID typeId;
  ComponentTypeInfo info;
};

/*
 * The engine's components with a hand-written section, in the order Add Component lists
 * them. Built on first use: type ids come from TypeTraits at run time.
 */
const Vector<BuiltInType>&
getBuiltInTypes()
{
  static const Vector<BuiltInType> types = {
      {TypeTraits<ModelComponent>::getTypeId(), {ICON_FA_CUBE, "Model", "Rendering"}},
      {TypeTraits<ShapeComponent>::getTypeId(), {ICON_FA_SHAPES, "Shape", "Rendering"}},
      {TypeTraits<CameraComponent>::getTypeId(), {ICON_FA_VIDEO, "Camera", "Rendering"}},
      {TypeTraits<DirectionalLightComponent>::getTypeId(),
       {ICON_FA_SUN, "Directional Light", "Lights", false, kLightGroup}},
      {TypeTraits<PointLightComponent>::getTypeId(),
       {ICON_FA_LIGHTBULB, "Point Light", "Lights", false, kLightGroup}},
      {TypeTraits<SpotLightComponent>::getTypeId(),
       {ICON_FA_BULLSEYE, "Spot Light", "Lights", false, kLightGroup}},
      {TypeTraits<SkyLightComponent>::getTypeId(), {ICON_FA_CLOUD_SUN, "Sky Light", "Lights"}},
      {TypeTraits<AnimatorComponent>::getTypeId(), {ICON_FA_FILM, "Animator", "Animation"}},
      {TypeTraits<SpriteComponent>::getTypeId(), {ICON_FA_IMAGE, "Sprite", "2D"}},
      {TypeTraits<SpriteAnimatorComponent>::getTypeId(),
       {ICON_FA_FILM, "Sprite Animator", "2D"}},
      {TypeTraits<ScriptComponent>::getTypeId(),
       {ICON_FA_FILE_CODE, "Script", "Scripts", true}},
  };
  return types;
}

/*
 * True when the object already has a component that keeps one of this type from being
 * added.
 */
bool
isBlocked(const GameObject& gameObject, const UUID& typeId, const ComponentTypeInfo& info)
{
  if (info.bAllowMultiple) {
    return false;
  }
  for (const UniquePtr<Component>& component : gameObject.getComponents()) {
    if (component->getTypeId() == typeId) {
      return true;
    }
    if (info.exclusiveGroup != 0 &&
        ComponentSectionUI::getTypeInfo(component->getTypeId()).exclusiveGroup ==
            info.exclusiveGroup) {
      return true;
    }
  }
  return false;
}

void
copyComponent(const Component& component)
{
  MemoryDataStream stream;
  component.serialize(stream);
  const uint8* start = stream.getStartPtr();
  g_clipboard.typeId = component.getTypeId();
  g_clipboard.data.assign(start, start + stream.tell());
}

/*
 * A new component of the same type: the default one, or the clipboard's data.
 */
UniquePtr<Component>
makeReplacement(const Component& component, bool bFromClipboard)
{
  UniquePtr<Component> replacement = ComponentRegister::create(component.getTypeId());
  if (!replacement) {
    return nullptr;
  }
  if (bFromClipboard) {
    MemoryDataStream stream(g_clipboard.data.data(), g_clipboard.data.size(), false);
    if (!replacement->deserialize(stream)) {
      return nullptr;
    }
  }
  else if (component.getTypeId() == TypeTraits<ScriptComponent>::getTypeId()) {
    // Resetting a script puts its properties back to the script's values, not the script
    // itself away.
    static_cast<ScriptComponent&>(*replacement)
        .setScript(static_cast<const ScriptComponent&>(component).getScript());
  }
  return replacement;
}

SIZE_T
findIndex(const GameObject& gameObject, const Component& component)
{
  const Vector<UniquePtr<Component>>& components = gameObject.getComponents();
  for (SIZE_T i = 0; i < components.size(); ++i) {
    if (components[i].get() == &component) {
      return i;
    }
  }
  return components.size();
}

/*
 * The header's menu; picks set g_pending.
 */
void
renderMenu(const Component& component, const ANSICHAR* name)
{
  if (!ImGui::BeginPopup("##componentMenu")) {
    return;
  }
  const GameObject& owner = *component.getOwner();
  const SIZE_T index = findIndex(owner, component);
  const SIZE_T count = owner.getComponents().size();
  ImGui::TextDisabled("%s", name);
  ImGui::Separator();
  const auto item = [&component](const ANSICHAR* label, SectionAction action, bool bEnabled) {
    if (ImGui::MenuItem(label, nullptr, false, bEnabled)) {
      g_pending = {.component = &component, .action = action};
    }
  };
  item(ICON_FA_UNDO "  Reset", SectionAction::Reset, true);
  item(ICON_FA_TRASH "  Remove", SectionAction::Remove, true);
  ImGui::Separator();
  item(ICON_FA_ARROW_UP "  Move Up", SectionAction::MoveUp, index > 0);
  item(ICON_FA_ARROW_DOWN "  Move Down", SectionAction::MoveDown, index + 1 < count);
  ImGui::Separator();
  item(ICON_FA_COPY "  Copy Values", SectionAction::Copy, true);
  item(ICON_FA_PASTE "  Paste Values", SectionAction::Paste,
       g_clipboard.typeId == component.getTypeId());
  ImGui::EndPopup();
}

/*
 * How many components of the same type come before this one, so sections of several
 * scripts keep their own open state.
 */
int32
getSameTypeIndex(const Component& component)
{
  int32 index = 0;
  for (const UniquePtr<Component>& other : component.getOwner()->getComponents()) {
    if (other.get() == &component) {
      break;
    }
    index += other->getTypeId() == component.getTypeId() ? 1 : 0;
  }
  return index;
}

struct AddEntry
{
  UUID typeId;
  ComponentTypeInfo info;
};

/*
 * Every type Add Component offers, built-in ones first, then the described ones in the
 * order they were added. Made only while the popup is open.
 */
void
collectAddEntries(Vector<AddEntry>& outEntries)
{
  for (const BuiltInType& type : getBuiltInTypes()) {
    // Scripts are listed one by one.
    if (type.typeId != TypeTraits<ScriptComponent>::getTypeId()) {
      outEntries.push_back({type.typeId, type.info});
    }
  }
  for (const UniquePtr<ComponentEditorDesc>& desc : ComponentEditorRegister::getAll()) {
    outEntries.push_back({desc->typeId, ComponentSectionUI::getTypeInfo(desc->typeId)});
  }
}

void
addScript(GameObject& gameObject, const SPtr<ScriptAsset>& script)
{
  EditorScene::recordChange(gameObject, "Add Script");
  gameObject.addComponent<ScriptComponent>(script);
}

void
addComponent(GameObject& gameObject, const AddEntry& entry)
{
  EditorScene::recordChange(gameObject, String("Add ") + entry.info.name);
  Component* added = gameObject.addComponentByType(entry.typeId);
  // A sprite animator starts on the atlas its sprite shows, which is almost always the one.
  if (added && entry.typeId == TypeTraits<SpriteAnimatorComponent>::getTypeId()) {
    if (const SpriteComponent* sprite = gameObject.getComponent<SpriteComponent>()) {
      static_cast<SpriteAnimatorComponent*>(added)->setAtlas(sprite->getAtlas());
    }
  }
}
} // namespace

/*
 */
ComponentTypeInfo
ComponentSectionUI::getTypeInfo(const UUID& typeId)
{
  for (const BuiltInType& type : getBuiltInTypes()) {
    if (type.typeId == typeId) {
      return type.info;
    }
  }
  if (const ComponentEditorDesc* desc = ComponentEditorRegister::find(typeId)) {
    return {.icon = ICON_FA_PUZZLE_PIECE,
            .name = desc->displayName.c_str(),
            .category = desc->category.c_str(),
            .bAllowMultiple = desc->bAllowMultiple};
  }
  return {.icon = ICON_FA_PUZZLE_PIECE,
          .name = ComponentRegister::getTypeName(typeId),
          .category = "Other"};
}

/*
 * The header is drawn with an empty label, then the box, the text and the menu button are
 * put over it, so clicks on them do not toggle the section.
 */
bool
ComponentSectionUI::begin(Component& component, const ANSICHAR* icon, const ANSICHAR* name)
{
  GameObject& owner = *component.getOwner();
  // The open state goes by type, so closing Model closes it on every object.
  ImGui::PushID(ComponentSectionUI::getTypeInfo(component.getTypeId()).name);
  ImGui::PushID(getSameTypeIndex(component));
  const bool bOpen = ImGui::CollapsingHeader(
      "##section", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap);
  const bool bMenuClicked = ImGui::IsItemClicked(ImGuiMouseButton_Right);
  const ImVec2 headerMin = ImGui::GetItemRectMin();
  const ImVec2 headerMax = ImGui::GetItemRectMax();
  const ImVec2 after = ImGui::GetCursorScreenPos();
  ImGui::PopID();
  ImGui::PopID();

  ImGui::PushID(&component);
  const ImGuiStyle& style = ImGui::GetStyle();
  const float fontSize = ImGui::GetFontSize();
  const float headerHeight = headerMax.y - headerMin.y;

  // A smaller box than a field, centered in the header.
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(style.FramePadding.x, style.FramePadding.y * 0.5f));
  const float boxSize = ImGui::GetFrameHeight();
  float x = headerMin.x + style.FramePadding.x + fontSize + style.ItemInnerSpacing.x;
  ImGui::SetCursorScreenPos(ImVec2(x, headerMin.y + (headerHeight - boxSize) * 0.5f));
  // The header color is the frame color, so the box takes the window's to stand out.
  ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::GetStyleColorVec4(ImGuiCol_WindowBg));
  bool bEnabled = component.isEnabled();
  if (ImGui::Checkbox("##enabled", &bEnabled)) {
    EditorScene::recordChange(owner, bEnabled ? "Enable Component" : "Disable Component");
    component.setEnabled(bEnabled);
  }
  ImGui::SetItemTooltip(bEnabled ? "Enabled" : "Disabled");
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();

  x += boxSize + style.ItemInnerSpacing.x;
  const float textY = headerMin.y + (headerHeight - fontSize) * 0.5f;
  const ImU32 textColor =
      ImGui::GetColorU32(bEnabled ? ImGuiCol_Text : ImGuiCol_TextDisabled);
  ImDrawList* drawList = ImGui::GetWindowDrawList();
  drawList->AddText(ImVec2(x, textY), textColor, icon);
  x += ImGui::CalcTextSize(icon).x + style.ItemInnerSpacing.x * 2.0f;
  drawList->AddText(ImVec2(x, textY), textColor, name);

  const float buttonSize = headerHeight;
  ImGui::SetCursorScreenPos(ImVec2(headerMax.x - buttonSize, headerMin.y));
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
  if (ImGui::Button(ICON_FA_ELLIPSIS_V, ImVec2(buttonSize, buttonSize)) || bMenuClicked) {
    ImGui::OpenPopup("##componentMenu");
  }
  ImGui::PopStyleColor();
  ImGui::SetItemTooltip("Reset, remove, move, copy and paste");
  renderMenu(component, name);
  ImGui::PopID();

  ImGui::SetCursorScreenPos(after);
  if (bOpen) {
    ImGui::PushID(&component);
  }
  return bOpen;
}

/*
 */
void
ComponentSectionUI::end()
{
  ImGui::PopID();
  ImGui::Spacing();
}

/*
 */
void
ComponentSectionUI::applyPending(GameObject& gameObject)
{
  const PendingAction pending = g_pending;
  g_pending = {};
  if (pending.action == SectionAction::None) {
    return;
  }
  const SIZE_T index = findIndex(gameObject, *pending.component);
  if (index == gameObject.getComponents().size()) {
    return;
  }
  Component& component = *gameObject.getComponents()[index];
  const String name = getTypeInfo(component.getTypeId()).name;
  switch (pending.action) {
  case SectionAction::Reset:
  case SectionAction::Paste: {
    const bool bPaste = pending.action == SectionAction::Paste;
    UniquePtr<Component> replacement = makeReplacement(component, bPaste);
    if (replacement) {
      EditorScene::recordChange(gameObject, (bPaste ? "Paste " : "Reset ") + name);
      gameObject.replaceComponent(component, std::move(replacement));
    }
    break;
  }
  case SectionAction::Remove:
    EditorScene::recordChange(gameObject, "Remove " + name);
    gameObject.removeComponent(component);
    break;
  case SectionAction::MoveUp:
  case SectionAction::MoveDown:
    EditorScene::recordChange(gameObject, "Move " + name);
    gameObject.moveComponent(component, pending.action == SectionAction::MoveUp
                                            ? index - 1
                                            : index + 1);
    break;
  case SectionAction::Copy:
    copyComponent(component);
    break;
  case SectionAction::None:
    break;
  }
}

/*
 */
void
ComponentSectionUI::renderAddButton(GameObject& gameObject, float width)
{
  if (ImGui::Button(ICON_FA_PLUS "  Add Component", ImVec2(width, 0.0f))) {
    g_addSearch[0] = '\0';
    ImGui::OpenPopup("AddComponent");
  }
  // Under the button, its right edge on the button's, so it opens toward the panel.
  const ImVec2 popupPosition = ImGui::GetItemRectMax();
  ImGui::SetItemTooltip("Add a component, or drop a script here");
  if (ImGui::BeginDragDropTarget()) {
    if (SPtr<ScriptAsset> dropped = AssetDragDrop::acceptScript()) {
      addScript(gameObject, dropped);
    }
    ImGui::EndDragDropTarget();
  }
  if (ImGui::IsPopupOpen("AddComponent")) {
    ImGui::SetNextWindowPos(popupPosition, ImGuiCond_Appearing, ImVec2(1.0f, 0.0f));
  }
  if (!ImGui::BeginPopup("AddComponent")) {
    g_addScripts.clear();
    return;
  }
  if (ImGui::IsWindowAppearing()) {
    ImGui::SetKeyboardFocusHere();
    g_addScripts.clear();
    AssetManager::instance().getAssetsOfType(AssetTypeTraits<ScriptAsset>::getTypeId(),
                                             g_addScripts);
    Algorithm::sort(g_addScripts, [](const SPtr<IAsset>& a, const SPtr<IAsset>& b) {
      return StringUtils::compareIgnoreCase(a->getName(), b->getName()) < 0;
    });
  }
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
  ImGui::InputTextWithHint("##search", ICON_FA_SEARCH "  Search", g_addSearch,
                           sizeof(g_addSearch));
  const StringView search(g_addSearch);

  Vector<AddEntry> entries;
  collectAddEntries(entries);

  const AddEntry* picked = nullptr;
  SPtr<ScriptAsset> pickedScript;
  bool bAnyShown = false;
  // Grouped by category in the order the first type of each comes.
  for (SIZE_T first = 0; first < entries.size(); ++first) {
    const StringView category(entries[first].info.category);
    bool bNewCategory = true;
    for (SIZE_T earlier = 0; earlier < first && bNewCategory; ++earlier) {
      bNewCategory = StringView(entries[earlier].info.category) != category;
    }
    if (!bNewCategory) {
      continue;
    }
    bool bHeaderShown = false;
    for (SIZE_T i = first; i < entries.size(); ++i) {
      const AddEntry& entry = entries[i];
      if (StringView(entry.info.category) != category ||
          (!search.empty() && !StringUtils::containsIgnoreCase(entry.info.name, search))) {
        continue;
      }
      if (!bHeaderShown) {
        ImGui::SeparatorText(entry.info.category);
        bHeaderShown = true;
      }
      bAnyShown = true;
      const bool bBlocked = isBlocked(gameObject, entry.typeId, entry.info);
      ImGui::PushID(&entry);
      ImGui::BeginDisabled(bBlocked);
      ImGui::TextUnformatted(entry.info.icon);
      ImGui::SameLine();
      if (ImGui::Selectable(entry.info.name)) {
        picked = &entry;
      }
      ImGui::EndDisabled();
      if (bBlocked) {
        ImGui::SetItemTooltip(entry.info.exclusiveGroup != 0 ? "The object has one of these"
                                                             : "The object has one already");
      }
      ImGui::PopID();
    }
  }

  bool bScriptHeader = false;
  for (const SPtr<IAsset>& script : g_addScripts) {
    if (!search.empty() && !StringUtils::containsIgnoreCase(script->getName(), search)) {
      continue;
    }
    if (!bScriptHeader) {
      ImGui::SeparatorText("Scripts");
      bScriptHeader = true;
    }
    bAnyShown = true;
    ImGui::PushID(script.get());
    ImGui::TextUnformatted(ICON_FA_FILE_CODE);
    ImGui::SameLine();
    if (ImGui::Selectable(script->getName()) &&
        AssetManager::instance().syncLoadAsset(script)) {
      pickedScript = std::static_pointer_cast<ScriptAsset>(script);
    }
    ImGui::SetItemTooltip("%s", script->getAssetPath());
    ImGui::PopID();
  }
  if (!bAnyShown) {
    ImGui::TextDisabled("Nothing matches");
  }
  ImGui::EndPopup();

  if (picked) {
    addComponent(gameObject, *picked);
  }
  else if (pickedScript) {
    addScript(gameObject, pickedScript);
  }
}

} // namespace chEngineSDK
