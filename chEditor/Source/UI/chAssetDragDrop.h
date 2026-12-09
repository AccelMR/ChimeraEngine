/************************************************************************/
/**
 * @file chAssetDragDrop.h
 * @author AccelMR
 * @date 2026/10/07
 * @details
 *  Assets dragged from the Content Browser and GameObjects dragged from the Scene Graph.
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"

#include "chUUID.h"

namespace chEngineSDK {
class AnimationClipAsset;
class AnimationGraphAsset;
class MaterialInterfaceAsset;
class ModelAsset;
class PrefabAsset;
class ScriptAsset;
class SpriteAtlasAsset;
class TextureAsset;

/**
 * Exists so every window that takes assets from the Content Browser, or GameObjects from the
 * Scene Graph, agrees on the payload: the UUID, under one payload name per asset type (and
 * one for GameObjects), so a window only highlights for the types it accepts.
 */
class AssetDragDrop
{
 public:
  /**
   * Makes the last ImGui item a drag source for the asset. Types that only a folder takes
   * (scenes, skeletons) share one payload name. With a count above one the drag shows how
   * many assets the selection holds; the payload is still this asset.
   */
  static void
  source(const IAsset& asset, uint32 selectedCount = 1);

  /**
   * Same as acceptModel, for an asset of any type, and not loaded. Used to move assets
   * between folders.
   */
  NODISCARD static SPtr<IAsset>
  acceptAnyAsset();

  /**
   * Call between BeginDragDropTarget and EndDragDropTarget. The asset dropped this frame,
   * loaded, when its type is one of typeIds; null otherwise (the target does not highlight
   * for other types).
   */
  NODISCARD static SPtr<IAsset>
  acceptAssetOfTypes(Span<const UUID> typeIds);

  /**
   * The asset dragged now, whatever its type, without accepting the drop: for targets that
   * take only some types of the assets that travel as any asset.
   */
  NODISCARD static SPtr<IAsset>
  peekAnyAsset();

  /**
   * Call between BeginDragDropSource and EndDragDropSource: drags a Content Browser folder by
   * its virtual path (/Game/Enemies).
   */
  static void
  setFolderPayload(const String& folder);

  /**
   * Call between BeginDragDropTarget and EndDragDropTarget. True, with the folder's virtual
   * path, when a folder was dropped this frame.
   */
  NODISCARD static bool
  acceptFolder(String& outFolder);

  /**
   * Call between BeginDragDropTarget and EndDragDropTarget. Returns the model dropped this
   * frame, already loaded, or null.
   */
  NODISCARD static SPtr<ModelAsset>
  acceptModel();

  /**
   * Same as acceptModel, for textures.
   */
  NODISCARD static SPtr<TextureAsset>
  acceptTexture();

  /**
   * Same as acceptModel, for materials and material instances.
   */
  NODISCARD static SPtr<MaterialInterfaceAsset>
  acceptMaterial();

  /**
   * Same as acceptModel, for prefabs.
   */
  NODISCARD static SPtr<PrefabAsset>
  acceptPrefab();

  /**
   * Same as acceptModel, for animation clips.
   */
  NODISCARD static SPtr<AnimationClipAsset>
  acceptAnimation();

  /**
   * Same as acceptModel, for animation graphs.
   */
  NODISCARD static SPtr<AnimationGraphAsset>
  acceptAnimationGraph();

  /**
   * Same as acceptModel, for scripts.
   */
  NODISCARD static SPtr<ScriptAsset>
  acceptScript();

  /**
   * Same as acceptModel, for sprite atlases.
   */
  NODISCARD static SPtr<SpriteAtlasAsset>
  acceptSpriteAtlas();

  /**
   * Call between BeginDragDropSource and EndDragDropSource: drags one frame of an atlas.
   */
  static void
  setSpriteFramePayload(const SpriteAtlasAsset& atlas, uint32 frame);

  /**
   * Call between BeginDragDropTarget and EndDragDropTarget. True, with the atlas (loaded) and
   * the frame's index, when an atlas frame was dropped this frame.
   */
  NODISCARD static bool
  acceptSpriteFrame(SPtr<SpriteAtlasAsset>& outAtlas, uint32& outFrame);

  /**
   * Makes the last ImGui item a drag source for gameObject, an object of the open scene. When
   * it is selected, the drop acts on the whole selection.
   */
  static void
  source(const GameObject& gameObject);

  /**
   * The object of the open scene being dragged, or null when the payload is something else.
   * Lets a target refuse a drop before it highlights.
   */
  NODISCARD static SPtr<GameObject>
  getDraggedGameObject();

  /**
   * Same as acceptModel, for an object of the open scene. imguiFlags are ImGuiDragDropFlags,
   * so a target can take the payload before the drop to draw where it would land.
   */
  NODISCARD static SPtr<GameObject>
  acceptGameObject(int32 imguiFlags = 0);

  /**
   * Adds a GameObject with the model under parent (a root object when null) and selects it.
   * The model is split as its import settings say, unless Alt is held.
   */
  static SPtr<GameObject>
  createModelObject(Scene& scene, const SPtr<ModelAsset>& modelAsset, GameObject* parent);

  /**
   * Adds an instance of the prefab under parent (a root object when null) and selects it.
   * Refused, with null, when it would put a prefab inside itself.
   */
  static SPtr<GameObject>
  createPrefabObject(Scene& scene, const SPtr<PrefabAsset>& prefab, GameObject* parent);
};

} // namespace chEngineSDK
