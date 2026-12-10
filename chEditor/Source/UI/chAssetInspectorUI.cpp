/************************************************************************/
/**
 * @file chAssetInspectorUI.cpp
 * @author AccelMR
 * @date 2026/10/20
 * @brief Window that shows what an asset holds.
 */
/************************************************************************/
#include "chAssetInspectorUI.h"

#include "chAlgorithm.h"
#include "chAnimationClip.h"
#include "chAnimationClipAsset.h"
#include "chAnimationPreviewUI.h"
#include "chAssetDragDrop.h"
#include "chAssetManager.h"
#include "chAssetThumbnails.h"
#include "chAudioClipAsset.h"
#include "chAudioManager.h"
#include "chConsoleVariable.h"
#include "chContentAssetUI.h"
#include "chEditorNotifications.h"
#include "chEngineConfig.h"
#include "chFont.h"
#include "chFontAsset.h"
#include "chITexture.h"
#include "chImGuiRenderer.h"
#include "chInspectorWidgetsUI.h"
#include "chLogger.h"
#include "chMaterialEditorUI.h"
#include "chMaterialInterfaceAsset.h"
#include "chMath.h"
#include "chMesh.h"
#include "chModel.h"
#include "chModelAsset.h"
#include "chRotator.h"
#include "chShaderAsset.h"
#include "chShaderHotReload.h"
#include "chSkeleton.h"
#include "chSkeletonAsset.h"
#include "chSpriteAtlasAsset.h"
#include "chSpriteAtlasEditorUI.h"
#include "chSpriteMaterialAsset.h"
#include "chStringUtils.h"
#include "chTextureAsset.h"
#include "chTextureCooker.h"
#include "chUIHelpers.h"

#include "imgui.h"

#include "../../Content/Fonts/IconsFontAwsome5.h"

namespace chEngineSDK {
CH_LOG_DECLARE_STATIC(AssetInspectorLog, All);

namespace {
ConsoleVariable<bool> g_cvarShowAssetInspector("Editor.ShowAssetInspector", true,
                                               "Shows the Asset Inspector window.",
                                               "ShowAssetInspector");

// Size the window gets the first time it opens; ImGui remembers it after.
constexpr float kWindowWidth = 420.0f;
constexpr float kWindowHeight = 560.0f;
constexpr SIZE_T kMaxHistory = 32;
constexpr const ANSICHAR* kUnappliedPopup = "Unapplied Changes###AssetInspectorUnapplied";
const ImVec4 kErrorColor(1.0f, 0.4f, 0.4f, 1.0f);
const ImVec4 kWarningColor(1.0f, 0.8f, 0.35f, 1.0f);

// In Format order.
constexpr const ANSICHAR* kFormatNames[] = {
    "Unknown",   "RGBA8",      "BGRA8",     "BGRA8 sRGB",   "RGBA16 float", "D32 float",
    "D24 S8",    "R8",         "RG8",       "RGBA8 sRGB",   "RGB10 A2",     "RG11 B10 float",
    "R16 float", "RG16 float", "R32 float", "RGBA32 float", "R32 uint",     "D32 float S8",
    "BC1",       "BC1 sRGB",   "BC4",       "BC5",          "BC7",          "BC7 sRGB"};
static_assert(sizeof(kFormatNames) / sizeof(kFormatNames[0])
              == static_cast<SIZE_T>(Format::COUNT));

/**
 * How the asset to show was asked for, so the history moves the right way once it shows.
 */
enum class Navigation { Open, Back, Forward };

struct InspectorState {
  SPtr<IAsset> asset;
  bool bFocus = false;
  // While on, opening another asset only notifies; the window stays on this one.
  bool bLocked = false;
  Vector<UUID> backHistory;
  Vector<UUID> forwardHistory;
  // Waits for the answer to the question about unapplied changes.
  SPtr<IAsset> pendingAsset;
  Navigation pendingNavigation = Navigation::Open;
  bool bAskUnapplied = false;
  // Built when an asset opens, so drawing it every frame walks nothing else: the children
  // of each bone (skeletons only store parents) and the clips that fit a model.
  Vector<Vector<uint32>> boneChildren;
  Vector<SPtr<IAsset>> modelClips;
  uint32 modelVertices = 0;
  uint32 modelTriangles = 0;
  // What Package Project makes of the shown texture, worked out again when its compression
  // changes: the gray check reads every pixel.
  TextureCookFormat textureCook;
  SIZE_T textureSize = 0;
  SIZE_T textureCookSize = 0;
};

InspectorState&
getState()
{
  static InspectorState state;
  return state;
}

/**
 * The settings being edited for the font shown, applied only on Apply: making the font again
 * draws its glyphs again, which is too slow for every drag of a slider.
 */
struct FontEditState {
  UUID asset = UUID::null();
  FontSettings settings;
  ANSICHAR preloadCharacters[1024] = "";
};

FontEditState&
getFontEditState()
{
  static FontEditState s_state;
  return s_state;
}

/**
 * The settings being edited for the clip shown, applied only on Apply (a new clip is decoded
 * again), and the voice of the preview.
 */
struct AudioEditState {
  UUID asset = UUID::null();
  AudioClipSettings settings;
  AudioVoice preview;
};

AudioEditState&
getAudioEditState()
{
  static AudioEditState s_state;
  return s_state;
}

void
stopAudioPreview()
{
  AudioEditState& state = getAudioEditState();
  if (AudioManager::isStarted()) {
    AudioManager::instance().stop(state.preview);
  }
  state.preview = {};
}

NODISCARD bool
sameSettings(const FontSettings& a, const FontSettings& b)
{
  return a.mode == b.mode && a.rasterSize == b.rasterSize && a.sdfSpread == b.sdfSpread
         && a.bPreloadAscii == b.bPreloadAscii && a.bPreloadLatin1 == b.bPreloadLatin1
         && a.preloadCharacters == b.preloadCharacters;
}

NODISCARD bool
sameSettings(const AudioClipSettings& a, const AudioClipSettings& b)
{
  return a.loadMode == b.loadMode && a.bus == b.bus && a.volume == b.volume
         && a.maxVoices == b.maxVoices;
}

const ANSICHAR*
getFormatName(Format format)
{
  const uint32 index = static_cast<uint32>(format);
  return index < static_cast<uint32>(Format::COUNT) ? kFormatNames[index] : "Unknown";
}

/*
 * Shows the asset without letting it change: a click opens it and it drags like the asset
 * in the Content Browser.
 */
void
renderReadOnlySlot(const ANSICHAR* label, UUID assetId, const ANSICHAR* missingText)
{
  CH_PARAMETER_UNUSED(InspectorWidgetsUI::assetSlot(
      {.label = label, .missingText = missingText, .bReadOnly = true}, assetId));
}

/*
 * A line in yellow under settings that wait for Apply.
 */
void
renderUnappliedNote(const ANSICHAR* text)
{
  ImGui::PushStyleColor(ImGuiCol_Text, kWarningColor);
  ImGui::TextWrapped(ICON_FA_EXCLAMATION_TRIANGLE "  %s", text);
  ImGui::PopStyleColor();
}

/*
 */
void
renderBone(const Skeleton& skeleton, uint32 bone)
{
  const SkeletonBone& data = skeleton.getBones()[bone];
  const Vector<uint32>& children = getState().boneChildren[bone];
  ImGuiTreeNodeFlags flags =
      ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
  if (children.empty()) {
    flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
  }
  const bool bOpen =
      ImGui::TreeNodeEx(static_cast<const void*>(&data), flags, "%s", data.name.c_str());
  if (ImGui::BeginItemTooltip()) {
    const Rotator rotator = data.rotation.toRotator();
    ImGui::Text("Index %u", bone);
    ImGui::Text("Position %.3f, %.3f, %.3f", data.position.x, data.position.y,
                data.position.z);
    ImGui::Text("Rotation %.1f, %.1f, %.1f (roll, pitch, yaw)", rotator.roll.valueDegree(),
                rotator.pitch.valueDegree(), rotator.yaw.valueDegree());
    ImGui::Text("Scale %.3f, %.3f, %.3f", data.scale.x, data.scale.y, data.scale.z);
    ImGui::EndTooltip();
  }
  if (!bOpen || children.empty()) {
    return;
  }
  for (const uint32 child : children) {
    renderBone(skeleton, child);
  }
  ImGui::TreePop();
}

/*
 */
void
renderSkeleton(const Skeleton& skeleton)
{
  const Vector<SkeletonBone>& bones = skeleton.getBones();
  InspectorWidgetsUI::valueRow("Bones", "%u", skeleton.getBoneCount());
  if (!ImGui::TreeNodeEx(ICON_FA_SITEMAP "  Bones###Bones", ImGuiTreeNodeFlags_DefaultOpen)) {
    return;
  }
  for (uint32 bone = 0; bone < bones.size(); ++bone) {
    if (bones[bone].parent == SkeletonBone::NO_PARENT) {
      renderBone(skeleton, bone);
    }
  }
  ImGui::TreePop();
}

/*
 */
void
renderAnimationClip(const AnimationClip& clip)
{
  InspectorWidgetsUI::valueRow("Duration", "%.2f s", clip.getDuration());
  InspectorWidgetsUI::valueRow("Keys", "%u, %.1f per second", clip.getFrameCount(),
                               clip.getSampleRate());
  if (!clip.getSkeletonId().isNull()) {
    renderReadOnlySlot("Skeleton", clip.getSkeletonId(), "Missing skeleton");
  }

  const Vector<AnimationTrack>& tracks = clip.getTracks();
  if (!ImGui::TreeNodeEx("##tracks", ImGuiTreeNodeFlags_DefaultOpen, "Tracks (%u)",
                         static_cast<uint32>(tracks.size()))) {
    return;
  }
  ImGui::TextDisabled("Moving channels: P position, R rotation, S scale");
  ImGuiListClipper clipper;
  clipper.Begin(static_cast<int32>(tracks.size()));
  while (clipper.Step()) {
    for (int32 i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
      const AnimationTrack& track = tracks[static_cast<SIZE_T>(i)];
      ImGui::Text("%s%s%s  %s", track.positionCount > 1 ? "P" : "-",
                  track.rotationCount > 1 ? "R" : "-", track.scaleCount > 1 ? "S" : "-",
                  track.nodeName.c_str());
    }
  }
  ImGui::TreePop();
}

/*
 */
void
renderTextureImage(const ITexture& texture)
{
  const uint64 textureId = ImGuiRenderer::getTextureId(texture);
  if (textureId == 0) {
    return;
  }
  // As wide as the window, keeping the image's proportions.
  const float width = Math::max(ImGui::GetContentRegionAvail().x, 1.0f);
  const float aspect = static_cast<float>(texture.getHeight())
                       / static_cast<float>(Math::max(texture.getWidth(), 1u));
  ImGui::Image(static_cast<ImTextureID>(textureId), ImVec2(width, width * aspect));
}

/*
 */
void
renderTextureInfo(const ITexture& texture)
{
  InspectorWidgetsUI::valueRow("Size", "%u x %u", texture.getWidth(), texture.getHeight());
  InspectorWidgetsUI::valueRow("Mips", "%u", texture.getMipLevels());
  InspectorWidgetsUI::valueRowText("Format", getFormatName(texture.getFormat()));
}

/*
 */
void
renderModel(const Model& model)
{
  const InspectorState& state = getState();
  InspectorWidgetsUI::valueRow("Nodes", "%u", model.getNodeCount());
  InspectorWidgetsUI::valueRow("Meshes", "%u", model.getMeshCount());
  InspectorWidgetsUI::valueRow("Vertices", "%u", state.modelVertices);
  InspectorWidgetsUI::valueRow("Triangles", "%u", state.modelTriangles);
  if (model.hasSkeleton()) {
    renderReadOnlySlot("Skeleton", model.getSkeletonId(), "Missing skeleton");
  }

  ImGui::SeparatorText("Materials");
  int32 slotIndex = 0;
  for (const ModelMaterialSlot& slot : model.getMaterialSlots()) {
    ImGui::PushID(slotIndex++);
    renderReadOnlySlot(slot.name.c_str(), slot.materialId, "Missing material");
    ImGui::PopID();
  }

  if (state.modelClips.empty()) {
    return;
  }
  ImGui::SeparatorText("Animations");
  ImGui::TextDisabled("Drag one onto the model's Animator in the Object Inspector.");
  for (const SPtr<IAsset>& clip : state.modelClips) {
    ImGui::PushID(clip.get());
    renderReadOnlySlot("", clip->getUUID(), "Missing clip");
    ImGui::PopID();
  }
}

/*
 * The format a texture asset is packaged in and both sizes, read once per open and per
 * compression change.
 */
void
prepareTextureCook(InspectorState& state, const TextureAsset& texture)
{
  const TextureCookSource source{.format = texture.getFormat(),
                                 .width = texture.getWidth(),
                                 .height = texture.getHeight(),
                                 .mipLevels = texture.getMipLevels(),
                                 .data = texture.getTextureData()};
  state.textureCook = TextureCooker::resolveFormat(texture.getCompression(), source, false);
  state.textureSize = source.data.size();
  state.textureCookSize = 0;
  if (state.textureCook.format != Format::Unknown) {
    for (uint32 mip = 0; mip < source.mipLevels; ++mip) {
      state.textureCookSize +=
          FormatUtils::getMipSize(state.textureCook.format, Math::max(source.width >> mip, 1u),
                                  Math::max(source.height >> mip, 1u));
    }
  }
}

/*
 * The compression combo of a texture and what it gives in packages. A change is saved at
 * once, like the other asset settings of this window.
 */
void
renderTextureCompression(InspectorState& state, const SPtr<TextureAsset>& texture)
{
  const TextureCompression current = texture->getCompression();
  const String currentName(TextureCooker::getCompressionName(current));
  InspectorWidgetsUI::label(
      "Compression", "How Package Project compresses this texture. Auto: BC7 for color, "
                     "BC5 for normal maps, BC4 for gray linear images; textures without "
                     "mips (sprites, UI) stay as they are. The editor always shows it "
                     "uncompressed.");
  if (ImGui::BeginCombo("##Compression", currentName.c_str())) {
    for (uint32 i = 0; i < static_cast<uint32>(TextureCompression::COUNT); ++i) {
      const auto value = static_cast<TextureCompression>(i);
      const String name(TextureCooker::getCompressionName(value));
      if (ImGui::Selectable(name.c_str(), value == current) && value != current) {
        texture->setCompression(value);
        if (!AssetManager::instance().saveAsset(texture)) {
          CH_LOG_ERROR(AssetInspectorLog, "Could not save {0}.", texture->getName());
        }
        prepareTextureCook(state, *texture);
      }
    }
    ImGui::EndCombo();
  }

  constexpr float kMegabyte = 1024.0f * 1024.0f;
  const float sizeNow = static_cast<float>(state.textureSize) / kMegabyte;
  if (state.textureCook.format == Format::Unknown) {
    const String reason(state.textureCook.reason);
    InspectorWidgetsUI::valueRow("In Packages", "As it is, %.2f MB", sizeNow);
    ImGui::SetItemTooltip("%s", reason.c_str());
    return;
  }
  InspectorWidgetsUI::valueRow("In Packages", "%s, %.2f MB (now %.2f MB)",
                               getFormatName(state.textureCook.format),
                               static_cast<float>(state.textureCookSize) / kMegabyte, sizeNow);
  if (current == TextureCompression::Auto) {
    ImGui::SetItemTooltip("BC5 instead when a packaged material uses it as its normal map.");
  }
}

/*
 * Builds what drawing the asset needs, once per open.
 */
void
prepare(InspectorState& state)
{
  state.boneChildren.clear();
  state.modelClips.clear();
  state.modelVertices = 0;
  state.modelTriangles = 0;
  state.textureCook = {};

  if (const SPtr<TextureAsset> texture = state.asset->as<TextureAsset>()) {
    prepareTextureCook(state, *texture);
  }

  if (const SPtr<SkeletonAsset> skeletonAsset = state.asset->as<SkeletonAsset>()) {
    if (const SPtr<Skeleton>& skeleton = skeletonAsset->getSkeleton()) {
      const Vector<SkeletonBone>& bones = skeleton->getBones();
      state.boneChildren.assign(bones.size(), {});
      for (uint32 bone = 0; bone < bones.size(); ++bone) {
        if (bones[bone].parent != SkeletonBone::NO_PARENT) {
          state.boneChildren[bones[bone].parent].push_back(bone);
        }
      }
    }
  }

  const SPtr<ModelAsset> modelAsset = state.asset->as<ModelAsset>();
  if (!modelAsset || !modelAsset->getModel()) {
    return;
  }
  const Model& model = *modelAsset->getModel();
  for (const SPtr<Mesh>& mesh : model.getMeshes()) {
    state.modelVertices += mesh->getVertexCount();
    state.modelTriangles += mesh->getIndexCount() / 3;
  }
  // Clips made for the model's skeleton, or for a model without one the clips next to it.
  AnimationPreviewUI::findClips(model.getSkeletonId(), modelAsset->getAssetPath(),
                                state.modelClips);
}

/*
 */
void
applyFont(const SPtr<FontAsset>& asset)
{
  FontEditState& state = getFontEditState();
  asset->setSettings(state.settings);
  if (!AssetManager::instance().saveAsset(asset)) {
    CH_LOG_ERROR(AssetInspectorLog, "Could not save font {0}.", asset->getName());
  }
  // Read back, since the font keeps its values in range.
  state.asset = UUID::null();
}

/*
 */
void
applyAudioClip(const SPtr<AudioClipAsset>& asset)
{
  AudioEditState& state = getAudioEditState();
  stopAudioPreview();
  asset->setSettings(state.settings);
  if (!AssetManager::instance().saveAsset(asset)) {
    CH_LOG_ERROR(AssetInspectorLog, "Could not save audio clip {0}.", asset->getName());
  }
  state.asset = UUID::null();
}

/*
 * True when the asset shown has settings edited and not applied yet.
 */
NODISCARD bool
hasUnappliedChanges(const SPtr<IAsset>& asset)
{
  if (!asset) {
    return false;
  }
  if (const SPtr<FontAsset> font = asset->as<FontAsset>()) {
    const FontEditState& state = getFontEditState();
    return state.asset == font->getUUID()
           && !sameSettings(state.settings, font->getSettings());
  }
  if (const SPtr<AudioClipAsset> audio = asset->as<AudioClipAsset>()) {
    const AudioEditState& state = getAudioEditState();
    return state.asset == audio->getUUID() && audio->getClip()
           && !sameSettings(state.settings, audio->getClip()->getSettings());
  }
  return false;
}

/*
 */
void
applyUnappliedChanges(const SPtr<IAsset>& asset)
{
  if (const SPtr<FontAsset> font = asset->as<FontAsset>()) {
    applyFont(font);
  }
  else if (const SPtr<AudioClipAsset> audio = asset->as<AudioClipAsset>()) {
    applyAudioClip(audio);
  }
}

void
discardUnappliedChanges()
{
  getFontEditState().asset = UUID::null();
  getAudioEditState().asset = UUID::null();
}

/*
 */
void
renderFont(const SPtr<FontAsset>& asset)
{
  FontEditState& state = getFontEditState();
  if (state.asset != asset->getUUID()) {
    state.asset = asset->getUUID();
    state.settings = asset->getSettings();
    StringUtils::copyToBuffer(state.preloadCharacters, state.settings.preloadCharacters);
  }

  const SPtr<Font>& font = asset->getFont();
  if (font) {
    InspectorWidgetsUI::valueRow("Glyphs Drawn", "%u", font->getGlyphCount());
    InspectorWidgetsUI::valueRow("Atlas", "%u x %u", font->getAtlasWidth(),
                                 font->getAtlasHeight());
    InspectorWidgetsUI::valueRow("File Size", "%u KB",
                                 static_cast<uint32>(font->getFontData().size() / 1024));
  }
  else {
    ImGui::TextDisabled("The file is not a font.");
  }

  ImGui::SeparatorText("Glyphs");
  static constexpr const ANSICHAR* kModes[] = {"SDF (sharp at any size, outlines)",
                                               "Pixel (one size, point filter)"};
  int32 mode = static_cast<int32>(state.settings.mode);
  InspectorWidgetsUI::label("Mode");
  if (ImGui::Combo("##Mode", &mode, kModes, 2)) {
    state.settings.mode = static_cast<FontRenderMode>(mode);
  }
  int32 rasterSize = static_cast<int32>(state.settings.rasterSize);
  InspectorWidgetsUI::label("Raster Size",
                            "Pixels the glyphs are drawn at: a pixel font's own size, or the "
                            "detail of an SDF font (48 is plenty)");
  if (ImGui::SliderInt("##RasterSize", &rasterSize, FontSettings::MIN_RASTER_SIZE,
                       FontSettings::MAX_RASTER_SIZE)) {
    state.settings.rasterSize = static_cast<uint32>(rasterSize);
  }
  if (state.settings.mode == FontRenderMode::Sdf) {
    int32 spread = static_cast<int32>(state.settings.sdfSpread);
    InspectorWidgetsUI::label("SDF Spread",
                              "Pixels of distance around each glyph: the widest outline it "
                              "can draw");
    if (ImGui::SliderInt("##SdfSpread", &spread, 1, FontSettings::MAX_SDF_SPREAD)) {
      state.settings.sdfSpread = static_cast<uint32>(spread);
    }
  }
  InspectorWidgetsUI::label("Preload ASCII");
  ImGui::Checkbox("##PreloadAscii", &state.settings.bPreloadAscii);
  InspectorWidgetsUI::label("Preload Latin-1");
  ImGui::Checkbox("##PreloadLatin1", &state.settings.bPreloadLatin1);
  InspectorWidgetsUI::label(
      "More Characters", "Drawn when the font loads, so the first frame that shows them "
                         "does not have to. Any character is drawn when first used anyway.");
  if (ImGui::InputText("##MoreCharacters", state.preloadCharacters,
                       sizeof(state.preloadCharacters))) {
    state.settings.preloadCharacters = state.preloadCharacters;
  }

  const bool bChanged = !sameSettings(state.settings, asset->getSettings());
  ImGui::BeginDisabled(!bChanged);
  if (ImGui::Button(ICON_FA_CHECK "  Apply")) {
    applyFont(asset);
  }
  ImGui::SameLine();
  if (ImGui::Button("Revert")) {
    state.asset = UUID::null();
  }
  ImGui::EndDisabled();
  if (bChanged) {
    renderUnappliedNote("Unapplied changes: the font keeps its old glyphs until Apply.");
  }

  if (!font) {
    return;
  }
  ImGui::SeparatorText("Atlas");
  ImGui::TextDisabled("One channel, shown in red; glyphs are added as texts use them.");
  CH_PARAMETER_UNUSED(font->prepareGpuAtlas());
  if (font->getAtlasTexture()) {
    renderTextureImage(*font->getAtlasTexture());
  }
}

/*
 * One widget for a shader parameter's value; true when it changed. bSave is set when the
 * edit is finished (a drag released, a box ticked), the moment to write the asset.
 */
bool
renderShaderValue(const ShaderParameter& parameter, Vector4& value, bool& bSave)
{
  const bool bRange = parameter.minimum < parameter.maximum;
  bool bChanged = false;
  switch (parameter.type) {
  case ShaderParameterType::Float:
    bChanged =
        bRange ? ImGui::SliderFloat("##value", &value.x, parameter.minimum, parameter.maximum)
               : ImGui::DragFloat("##value", &value.x, 0.01f);
    break;
  case ShaderParameterType::Int: {
    int32 number = static_cast<int32>(value.x);
    bChanged =
        bRange ? ImGui::SliderInt("##value", &number, static_cast<int32>(parameter.minimum),
                                  static_cast<int32>(parameter.maximum))
               : ImGui::DragInt("##value", &number);
    value.x = static_cast<float>(number);
    break;
  }
  case ShaderParameterType::Bool: {
    bool bValue = value.x != 0.0f;
    if (ImGui::Checkbox("##value", &bValue)) {
      value.x = bValue ? 1.0f : 0.0f;
      bSave = true;
      return true;
    }
    return false;
  }
  case ShaderParameterType::Float2:
    bChanged = ImGui::DragFloat2("##value", &value.x, 0.01f);
    break;
  case ShaderParameterType::Float3:
    bChanged = ImGui::DragFloat3("##value", &value.x, 0.01f);
    break;
  case ShaderParameterType::Float4:
    bChanged = ImGui::DragFloat4("##value", &value.x, 0.01f);
    break;
  case ShaderParameterType::Color:
  case ShaderParameterType::COUNT:
    bChanged = ImGui::ColorEdit4("##value", &value.x, ImGuiColorEditFlags_Float);
    break;
  }
  bSave |= ImGui::IsItemDeactivatedAfterEdit();
  return bChanged;
}

/*
 * The shader and its values, written to the asset when an edit ends. Every sprite using
 * the material shows the change at once.
 */
void
renderSpriteMaterial(const SPtr<SpriteMaterialAsset>& material)
{
  bool bSave = false;
  static const UUID kShaderTypes[] = {AssetTypeTraits<ShaderAsset>::getTypeId()};
  UUID shaderId = material->getShaderId();
  if (InspectorWidgetsUI::assetSlot({.label = "Shader",
                                     .typeIds = kShaderTypes,
                                     .noneText = "None (pick a sprite shader)",
                                     .missingText = "Missing shader",
                                     .tooltip = "A .hlsl with // CH_SHADER Sprite, imported "
                                                "into the project"},
                                    shaderId)) {
    const SPtr<IAsset> picked = InspectorWidgetsUI::loadAsset(shaderId);
    bSave |= material->setShader(picked ? picked->as<ShaderAsset>() : nullptr);
  }

  const SPtr<ShaderAsset>& shader = material->getShader();
  if (!shader) {
    ImGui::TextDisabled("Sprites using it draw as the engine draws them until it has a "
                        "shader.");
  }
  else {
    if (shader->getKind() != ShaderAssetKind::Sprite) {
      ImGui::TextColored(kErrorColor, "Not a sprite shader; add // CH_SHADER Sprite to it.");
    }
    if (!shader->getCompileError().empty()) {
      ImGui::TextColored(kErrorColor,
                         "The shader's last compile failed; see its Asset Inspector.");
    }
    ImGui::SeparatorText("Values");
    if (shader->getParameters().empty()) {
      ImGui::TextDisabled("The shader declares no CH_PARAM values.");
    }
    const float resetWidth = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x;
    for (const ShaderParameter& parameter : shader->getParameters()) {
      ImGui::PushID(parameter.name.c_str());
      const ShaderValueOverride* entry = material->findOverride(parameter.name);
      Vector4 value = entry ? entry->value : parameter.defaultValue;
      InspectorWidgetsUI::label(parameter.name.c_str(), parameter.tooltip.empty()
                                                            ? nullptr
                                                            : parameter.tooltip.c_str());
      ImGui::SetNextItemWidth(Math::max(ImGui::GetContentRegionAvail().x - resetWidth, 1.0f));
      if (renderShaderValue(parameter, value, bSave)) {
        static_cast<void>(material->setValue(parameter.name, value));
      }
      if (entry) {
        ImGui::SameLine();
        if (InspectorWidgetsUI::iconButton(ICON_FA_UNDO, "Back to the shader's default")) {
          material->resetValue(parameter.name);
          bSave = true;
        }
      }
      ImGui::PopID();
    }
  }

  if (bSave && !AssetManager::instance().saveAsset(material)) {
    CH_LOG_ERROR(AssetInspectorLog, "Failed to save sprite material {0}", material->getName());
  }
}

/*
 */
void
renderShader(const SPtr<ShaderAsset>& asset)
{
  const String& error = asset->getCompileError();
  if (!error.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, kErrorColor);
    ImGui::TextWrapped("The last compile failed; the asset keeps the code that worked.");
    ImGui::TextWrapped("%s", error.c_str());
    ImGui::PopStyleColor();
  }

  if (asset->getKind() == ShaderAssetKind::Sprite) {
    InspectorWidgetsUI::valueRowText("Kind", "Sprite material shader");
  }
  else {
    InspectorWidgetsUI::valueRowText("Kind", "Post-process");
    InspectorWidgetsUI::valueRowText("Stage",
                                     asset->getStage() == PostProcessStage::BeforeTonemap
                                         ? "Before the tonemap (linear HDR)"
                                         : "After the tonemap (final image)");
  }
  const Vector<Path>& includes = asset->getIncludedFiles();
  if (!includes.empty()
      && ImGui::TreeNode("##Includes", "Includes (%u)",
                         static_cast<uint32>(includes.size()))) {
    for (const Path& file : includes) {
      ImGui::TextUnformatted(file.toString().c_str());
    }
    ImGui::TreePop();
  }

  ImGui::SeparatorText("Code");
  for (const ShaderBinary& binary : asset->getData().binaries) {
    if (binary.vertexCode.empty()) {
      InspectorWidgetsUI::valueRow(binary.format.c_str(),
                                   "Pixel %.1f KB, the engine's vertex shader",
                                   static_cast<float>(binary.pixelCode.size()) / 1024.0f);
    }
    else {
      InspectorWidgetsUI::valueRow(binary.format.c_str(), "Pixel %.1f KB, vertex %.1f KB",
                                   static_cast<float>(binary.pixelCode.size()) / 1024.0f,
                                   static_cast<float>(binary.vertexCode.size()) / 1024.0f);
    }
  }

  ImGui::SeparatorText("Parameters");
  const Span<const ShaderParameter> parameters = asset->getParameters();
  if (parameters.empty()) {
    ImGui::TextDisabled("None. Declare them with // CH_PARAM lines in the source.");
    return;
  }
  if (!ImGui::BeginTable("##ShaderParameters", 4,
                         ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV
                             | ImGuiTableFlags_SizingStretchProp)) {
    return;
  }
  ImGui::TableSetupColumn("Name");
  ImGui::TableSetupColumn("Type");
  ImGui::TableSetupColumn("Default");
  ImGui::TableSetupColumn("Range");
  ImGui::TableHeadersRow();
  for (const ShaderParameter& parameter : parameters) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(parameter.name.c_str());
    if (!parameter.tooltip.empty()) {
      ImGui::SetItemTooltip("%s", parameter.tooltip.c_str());
    }
    ImGui::TableNextColumn();
    const StringView typeName = ShaderParameters::getTypeName(parameter.type);
    ImGui::TextUnformatted(typeName.data(), typeName.data() + typeName.size());
    ImGui::TableNextColumn();
    const Vector4& value = parameter.defaultValue;
    switch (ShaderParameters::getComponentCount(parameter.type)) {
    case 1:
      ImGui::Text("%g", value.x);
      break;
    case 2:
      ImGui::Text("%g, %g", value.x, value.y);
      break;
    case 3:
      ImGui::Text("%g, %g, %g", value.x, value.y, value.z);
      break;
    default:
      ImGui::Text("%g, %g, %g, %g", value.x, value.y, value.z, value.w);
      break;
    }
    ImGui::TableNextColumn();
    if (parameter.minimum < parameter.maximum) {
      ImGui::Text("%g to %g", parameter.minimum, parameter.maximum);
    }
  }
  ImGui::EndTable();
}

/*
 */
void
renderAudioClip(const SPtr<AudioClipAsset>& asset)
{
  AudioEditState& state = getAudioEditState();
  if (state.asset != asset->getUUID()) {
    stopAudioPreview();
    state.asset = asset->getUUID();
    if (asset->getClip()) {
      state.settings = asset->getClip()->getSettings();
    }
  }
  const SPtr<AudioClip>& clip = asset->getClip();
  if (!clip) {
    ImGui::TextDisabled("The file is not a sound this build reads.");
    return;
  }

  const AudioClipInfo& info = clip->getInfo();
  InspectorWidgetsUI::valueRow("Duration", "%.2f s", info.getDuration());
  InspectorWidgetsUI::valueRow("Channels", "%u", info.channels);
  InspectorWidgetsUI::valueRow("Sample Rate", "%u Hz", info.sampleRate);
  InspectorWidgetsUI::valueRow("File Size", "%u KB",
                               static_cast<uint32>(clip->getEncodedData().size() / 1024));
  if (!clip->isStreamed()) {
    InspectorWidgetsUI::valueRow("Decoded Size", "%u KB",
                                 static_cast<uint32>(clip->getSamples().size_bytes() / 1024));
  }

  AudioManager* audio = AudioManager::isStarted() ? &AudioManager::instance() : nullptr;
  const bool bPlaying = audio && audio->isPlaying(state.preview);
  InspectorWidgetsUI::label("Preview");
  if (bPlaying) {
    if (ImGui::Button(ICON_FA_STOP "  Stop")) {
      stopAudioPreview();
    }
    ImGui::SameLine();
    ImGui::Text("%.2f / %.2f s", audio->getTime(state.preview), info.getDuration());
  }
  else {
    ImGui::BeginDisabled(!audio);
    if (ImGui::Button(ICON_FA_PLAY "  Play")) {
      state.preview = audio->play(clip);
    }
    ImGui::EndDisabled();
  }

  ImGui::SeparatorText("Playback");
  static constexpr const ANSICHAR* kModes[] = {"Decompress (decoded when it loads)",
                                               "Stream (decoded while it plays)"};
  int32 mode = static_cast<int32>(state.settings.loadMode);
  InspectorWidgetsUI::label("Load Mode",
                            "Decompress for short sounds played often (no decoding while they "
                            "play); Stream for music and long sounds (little memory)");
  if (ImGui::Combo("##LoadMode", &mode, kModes, 2)) {
    state.settings.loadMode = static_cast<AudioClipLoadMode>(mode);
  }
  static constexpr const ANSICHAR* kBuses[] = {"Sound Effects", "Music"};
  int32 bus = static_cast<int32>(state.settings.bus);
  InspectorWidgetsUI::label("Bus",
                            "Whose volume (Audio.SfxVolume or Audio.MusicVolume) it follows");
  if (ImGui::Combo("##Bus", &bus, kBuses, 2)) {
    state.settings.bus = static_cast<AudioBus>(bus);
  }
  InspectorWidgetsUI::label("Volume",
                            "Multiplies the volume every voice of the clip plays with");
  ImGui::SliderFloat("##Volume", &state.settings.volume, 0.0f, 2.0f, "%.2f");
  int32 maxVoices = static_cast<int32>(state.settings.maxVoices);
  InspectorWidgetsUI::label("Max Voices",
                            "Voices of this clip at once; a new one stops the oldest. Keeps a "
                            "sound played by every bullet from taking every voice.");
  if (ImGui::SliderInt("##MaxVoices", &maxVoices, 0, 32, maxVoices == 0 ? "No limit" : "%d")) {
    state.settings.maxVoices = static_cast<uint32>(Math::max(maxVoices, 0));
  }

  const bool bChanged = !sameSettings(state.settings, clip->getSettings());
  ImGui::BeginDisabled(!bChanged);
  if (ImGui::Button(ICON_FA_CHECK "  Apply")) {
    applyAudioClip(asset);
  }
  ImGui::SameLine();
  if (ImGui::Button("Revert")) {
    state.asset = UUID::null();
  }
  ImGui::EndDisabled();
  if (bChanged) {
    renderUnappliedNote("Unapplied changes. Sources and sounds already playing keep the old "
                        "settings after Apply.");
  }
}

/*
 * Shows the asset and moves the history the way it was asked for.
 */
void
showAsset(const SPtr<IAsset>& asset, Navigation navigation)
{
  InspectorState& state = getState();
  if (state.asset && state.asset != asset) {
    Vector<UUID>& history =
        navigation == Navigation::Back ? state.forwardHistory : state.backHistory;
    history.push_back(state.asset->getUUID());
    if (history.size() > kMaxHistory) {
      history.erase(history.begin());
    }
    if (navigation == Navigation::Open) {
      state.forwardHistory.clear();
    }
  }
  if (state.asset != asset) {
    stopAudioPreview();
  }
  if (!asset->isLoaded() && !AssetManager::instance().syncLoadAsset(asset)) {
    CH_LOG_ERROR(AssetInspectorLog, "Failed to load asset: {0}", asset->getName());
  }
  state.asset = asset;
  if (asset->isLoaded()) {
    prepare(state);
  }
}

/*
 * Shows the asset, or first asks what to do with settings the shown one did not apply.
 */
void
navigate(const SPtr<IAsset>& asset, Navigation navigation)
{
  InspectorState& state = getState();
  if (!asset || asset == state.asset) {
    return;
  }
  if (hasUnappliedChanges(state.asset)) {
    state.pendingAsset = asset;
    state.pendingNavigation = navigation;
    state.bAskUnapplied = true;
    return;
  }
  showAsset(asset, navigation);
}

/*
 * The newest asset of the history that still exists, taken out of it.
 */
SPtr<IAsset>
takeFromHistory(Vector<UUID>& history)
{
  while (!history.empty()) {
    const UUID id = history.back();
    history.pop_back();
    if (SPtr<IAsset> asset = AssetManager::instance().getAsset(id)) {
      return asset;
    }
  }
  return nullptr;
}

void
goBack()
{
  InspectorState& state = getState();
  if (state.bLocked || state.backHistory.empty()) {
    return;
  }
  const SPtr<IAsset> asset = takeFromHistory(state.backHistory);
  navigate(asset, Navigation::Back);
}

void
goForward()
{
  InspectorState& state = getState();
  if (state.bLocked || state.forwardHistory.empty()) {
    return;
  }
  const SPtr<IAsset> asset = takeFromHistory(state.forwardHistory);
  navigate(asset, Navigation::Forward);
}

/*
 * The mouse side buttons over the window, and Alt with the arrows while it has the focus,
 * like the Content Browser.
 */
void
handleNavigationShortcuts()
{
  // ImGui numbers the mouse side buttons 3 (back) and 4 (forward).
  constexpr ImGuiMouseButton kMouseBack = 3;
  constexpr ImGuiMouseButton kMouseForward = 4;
  if (ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows)) {
    if (ImGui::IsMouseClicked(kMouseBack)) {
      goBack();
    }
    else if (ImGui::IsMouseClicked(kMouseForward)) {
      goForward();
    }
  }
  const ImGuiIO& io = ImGui::GetIO();
  if (!io.KeyAlt || io.WantTextInput
      || !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
    return;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false)) {
    goBack();
  }
  else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, false)) {
    goForward();
  }
}

/*
 * Thumbnail, name, type and folder, then the buttons that act on the asset itself.
 */
void
renderHeader(InspectorState& state)
{
  const SPtr<IAsset>& asset = state.asset;
  const float thumbnailSize = ImGui::GetFrameHeight() * 2.0f + ImGui::GetStyle().ItemSpacing.y;
  const uint64 thumbnail = AssetThumbnails::get(asset);
  if (thumbnail != 0) {
    ImGui::Image(static_cast<ImTextureID>(thumbnail), ImVec2(thumbnailSize, thumbnailSize));
  }
  else {
    ImGui::Button(chUIHelpers::UIHelpers::getIconFromAssetType(asset).icon,
                  ImVec2(thumbnailSize, thumbnailSize));
  }
  AssetDragDrop::source(*asset);
  ImGui::SameLine();
  ImGui::BeginGroup();
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(asset->getName());
  ImGui::TextDisabled("%s  %s", asset->getTypeName(), asset->getAssetPath());
  ImGui::EndGroup();

  ImGui::BeginDisabled(state.bLocked || state.backHistory.empty());
  if (InspectorWidgetsUI::iconButton(ICON_FA_ARROW_LEFT,
                                     "Back (Alt+Left, mouse back button)")) {
    goBack();
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::BeginDisabled(state.bLocked || state.forwardHistory.empty());
  if (InspectorWidgetsUI::iconButton(ICON_FA_ARROW_RIGHT,
                                     "Forward (Alt+Right, mouse forward button)")) {
    goForward();
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (state.bLocked) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
  }
  if (InspectorWidgetsUI::iconButton(state.bLocked ? ICON_FA_LOCK : ICON_FA_LOCK_OPEN,
                                     state.bLocked
                                         ? "Locked: stays on this asset. Click to unlock."
                                         : "Lock: keep showing this asset when others open")) {
    state.bLocked = !state.bLocked;
  }
  if (state.bLocked) {
    ImGui::PopStyleColor();
  }
  ImGui::SameLine();
  if (InspectorWidgetsUI::iconButton(ICON_FA_SEARCH_LOCATION, "Show in Content Browser")) {
    ContentAssetUI::revealAsset(asset);
  }
  ImGui::SameLine();
  if (InspectorWidgetsUI::iconButton(ICON_FA_COPY, "Copy the asset's path")) {
    String path(asset->getAssetPath());
    path += '/';
    path += asset->getName();
    ImGui::SetClipboardText(path.c_str());
    EditorNotifications::notifyBrief(NotificationLevel::Info, "Path copied", path);
  }

  const Path& sourceFile = asset->getEditorData().sourceFile;
  if (!sourceFile.empty()) {
    ImGui::SameLine();
    if (InspectorWidgetsUI::iconButton(ICON_FA_FILE_IMPORT, "Open the file it was imported "
                                                            "from")) {
      if (asset->isTypeOf<ShaderAsset>()) {
        chUIHelpers::UIHelpers::openScript(sourceFile);
      }
      else {
        chUIHelpers::UIHelpers::openFileInSystem(sourceFile);
      }
    }
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("Open the file it was imported from:\n%s",
                        sourceFile.toString().c_str());
    }
  }
  if (const SPtr<ShaderAsset> shader = asset->as<ShaderAsset>();
      shader && !sourceFile.empty()) {
    ImGui::SameLine();
    if (InspectorWidgetsUI::iconButton(ICON_FA_SYNC,
                                       "Compile the source again now; it also compiles by "
                                       "itself when the file or one it includes is saved")) {
      static_cast<void>(ShaderHotReload::compileAgain(shader));
    }
  }
  if (asset->isLoaded() && AnimationPreviewUI::canOpen(*asset)) {
    ImGui::SameLine();
    if (InspectorWidgetsUI::iconButton(ICON_FA_RUNNING, "Open in Animation Preview")) {
      AnimationPreviewUI::open(asset);
    }
  }
  ImGui::Separator();
}

/*
 */
void
renderAsset(InspectorState& state)
{
  renderHeader(state);
  const SPtr<IAsset> asset = state.asset;
  if (!asset->isLoaded()) {
    ImGui::TextDisabled("The asset could not be loaded.");
    return;
  }
  if (const SPtr<ModelAsset> model = asset->as<ModelAsset>()) {
    if (model->getModel()) {
      renderModel(*model->getModel());
    }
  }
  else if (const SPtr<TextureAsset> texture = asset->as<TextureAsset>()) {
    if (texture->getTexture()) {
      renderTextureInfo(*texture->getTexture());
    }
    renderTextureCompression(state, texture);
    if (texture->getTexture()) {
      renderTextureImage(*texture->getTexture());
    }
  }
  else if (const SPtr<MaterialInterfaceAsset> material =
               MaterialInterfaceAsset::fromAsset(asset)) {
    MaterialEditorUI::render(material);
  }
  else if (const SPtr<SkeletonAsset> skeleton = asset->as<SkeletonAsset>()) {
    if (skeleton->getSkeleton()) {
      renderSkeleton(*skeleton->getSkeleton());
    }
  }
  else if (const SPtr<AnimationClipAsset> clip = asset->as<AnimationClipAsset>()) {
    if (clip->getClip()) {
      renderAnimationClip(*clip->getClip());
    }
  }
  else if (const SPtr<SpriteAtlasAsset> atlas = asset->as<SpriteAtlasAsset>()) {
    SpriteAtlasEditorUI::render(atlas);
  }
  else if (const SPtr<FontAsset> font = asset->as<FontAsset>()) {
    renderFont(font);
  }
  else if (const SPtr<AudioClipAsset> audioClip = asset->as<AudioClipAsset>()) {
    renderAudioClip(audioClip);
  }
  else if (const SPtr<ShaderAsset> shader = asset->as<ShaderAsset>()) {
    renderShader(shader);
  }
  else if (const SPtr<SpriteMaterialAsset> spriteMaterial = asset->as<SpriteMaterialAsset>()) {
    renderSpriteMaterial(spriteMaterial);
  }
  else {
    ImGui::TextDisabled("Nothing to show for this type.");
  }
}

/*
 * Asked when another asset would show while the one shown has settings not applied.
 */
void
renderUnappliedPopup(InspectorState& state)
{
  if (state.bAskUnapplied) {
    ImGui::OpenPopup(kUnappliedPopup);
    state.bAskUnapplied = false;
  }
  if (!ImGui::BeginPopupModal(kUnappliedPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    return;
  }
  ImGui::Text("%s has settings that were not applied.",
              state.asset ? state.asset->getName() : "The asset");
  bool bClose = false;
  if (ImGui::Button(ICON_FA_CHECK "  Apply")) {
    if (state.asset) {
      applyUnappliedChanges(state.asset);
    }
    bClose = true;
  }
  ImGui::SameLine();
  if (ImGui::Button("Discard")) {
    discardUnappliedChanges();
    bClose = true;
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel")) {
    state.pendingAsset.reset();
    ImGui::CloseCurrentPopup();
  }
  if (bClose) {
    if (state.pendingAsset) {
      showAsset(state.pendingAsset, state.pendingNavigation);
    }
    state.pendingAsset.reset();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}
} // namespace

/*
 */
void
AssetInspectorUI::render()
{
  if (!g_cvarShowAssetInspector.get()) {
    return;
  }

  InspectorState& state = getState();
  ImGui::SetNextWindowSize(ImVec2(kWindowWidth, kWindowHeight), ImGuiCond_FirstUseEver);
  if (state.bFocus) {
    ImGui::SetNextWindowFocus();
    state.bFocus = false;
  }
  bool bVisible = true;
  if (ImGui::Begin(ICON_FA_FILE_ALT "  Asset Inspector###AssetInspector", &bVisible)) {
    handleNavigationShortcuts();
    if (state.asset) {
      renderAsset(state);
    }
    else {
      ImGui::TextDisabled("Double click an asset in the Content Browser to inspect it.");
    }
    renderUnappliedPopup(state);
  }
  ImGui::End();

  if (!bVisible) {
    setWindowVisible(false);
  }
}

/*
 */
void
AssetInspectorUI::open(const SPtr<IAsset>& asset)
{
  if (!asset) {
    return;
  }
  InspectorState& state = getState();
  if (!isWindowVisible()) {
    setWindowVisible(true);
  }
  state.bFocus = true;
  if (state.bLocked && state.asset && state.asset != asset) {
    const WeakPtr<IAsset> weakAsset = asset;
    EditorNotifications::notify({.level = NotificationLevel::Info,
                                 .title = "Asset Inspector is locked",
                                 .text = String("It stays on ") + state.asset->getName() + "; "
                                         + asset->getName() + " was not shown.",
                                 .actionLabel = "Unlock and Show",
                                 .action = [weakAsset]() {
                                   if (const SPtr<IAsset> shown = weakAsset.lock()) {
                                     getState().bLocked = false;
                                     AssetInspectorUI::open(shown);
                                   }
                                 }});
    return;
  }
  navigate(asset, Navigation::Open);
}

/*
 */
void
AssetInspectorUI::close(const IAsset& asset)
{
  InspectorState& state = getState();
  if (state.asset.get() == &asset) {
    state.asset.reset();
    state.bLocked = false;
    stopAudioPreview();
  }
  if (state.pendingAsset.get() == &asset) {
    state.pendingAsset.reset();
  }
  // Rows of the shown model may point at it too.
  Algorithm::removeAllIf(state.modelClips,
                         [&asset](const SPtr<IAsset>& clip) { return clip.get() == &asset; });
}

/*
 */
bool
AssetInspectorUI::isWindowVisible()
{
  return g_cvarShowAssetInspector.get();
}

/*
 */
void
AssetInspectorUI::setWindowVisible(bool bVisible)
{
  g_cvarShowAssetInspector.set(bVisible, ConsoleVariableSource::Console);
  EngineConfig::setUserValue("Editor", "Editor", "ShowAssetInspector",
                             bVisible ? "true" : "false");
}

/*
 */
void
AssetInspectorUI::shutDown()
{
  InspectorState& state = getState();
  state.asset.reset();
  state.pendingAsset.reset();
  stopAudioPreview();
  state.modelClips.clear();
  state.boneChildren.clear();
  state.backHistory.clear();
  state.forwardHistory.clear();
}

} // namespace chEngineSDK
