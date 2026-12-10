/************************************************************************/
/**
 * @file chSceneRenderer.h
 * @author AccelMR
 * @date 2026/10/07
 * @brief Builds and runs the render graph of each frame.
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"

#include "chGpuProfiler.h"
#include "chIRenderPath.h"
#include "chRenderFrame.h"
#include "chRenderGraph.h"
#include "chRenderSettings.h"
#include "chTransientTexturePool.h"

namespace chEngineSDK {

class DebugLinePass;
class DebugRenderPath;
class DeferredRenderPath;
class ForwardRenderPath;
class ImageBasedLighting;
class ShadowRenderer;
class SkinningPass;
class PostProcessRenderer;
class SkyPass;
class ScreenOverlay;
class SpritePass;
class TonemapPass;

/**
 * What one frame of a SceneRenderer drew, for the profiler.
 */
struct RenderFrameStats
{
  Span<const RenderPassStats> passes;
  // Every pass plus the barriers at the end of the frame.
  CommandListStats commands;
  uint32 visibleItems = 0;
  uint32 visibleLights = 0;
  uint32 visibleSprites = 0;
};

/**
 * How a SceneRenderer differs from the one that draws the main view.
 */
struct SceneRendererDesc
{
  // Only one renderer may time its passes: every GpuProfiler writes the frame's timestamps
  // from index 0.
  bool bProfileGpu = true;
  // Drawn instead of what Renderer.ViewMode names, for views that always show one mode.
  Optional<ViewMode> viewMode;
  // Used instead of what Renderer.Path names, for views of 3D assets in a 2D project.
  Optional<RenderPathType> renderPath{};
  // Off for asset thumbnails and previews, which show the asset, not the scene's look.
  bool bPostProcess = true;
};

/**
 * Exists so an application only says where the frame goes and what it draws on top: it
 * owns the frame's render graph, the textures the graph makes, and the render path that
 * draws a scene. Lit view modes draw the shadow maps first, then the scene (with the sky
 * light's image behind it) into an HDR scene color that a tonemap pass takes to the output;
 * with the Sprite2D path they draw only the sprites, then only encode the colors. The debug
 * views write the output directly. A frame is beginFrame(), imports and
 * addScenePasses() (plus any passes of the application, the editor UI), then execute().
 * The scene passes draw what extract() copied at the end of the update, never the Scene,
 * so the scene can change while the frame is built.
 * What the scene passes show follows the Renderer.ViewMode console variable, and the path
 * of the Lit modes follows Renderer.Path, both read once per frame.
 *
 * Several renderers can draw in one frame (the editor's asset previews), each with its own
 * graph, textures and GPU buffers.
 *
 * Needs a started IGraphicsAPI and must be destroyed before it shuts down.
 */
class CH_CORE_EXPORT SceneRenderer
{
 public:
  explicit SceneRenderer(const SceneRendererDesc& desc = {});

  ~SceneRenderer();

  SceneRenderer(const SceneRenderer&) = delete;

  SceneRenderer&
  operator=(const SceneRenderer&) = delete;

  /**
   * Copies what the scene passes of the next frame draw: the scene as it is now, seen by
   * camera, plus the application's lines (extraLines, may be null) and what it draws over
   * the final image (overlay, may be null; addScenePasses draws it last). Call it at the end
   * of the update, after Scene::updateTransforms.
   */
  void
  extract(const Scene& scene,
          const Camera& camera,
          const LinearColor& clearColor,
          const DebugDraw* extraLines = nullptr,
          const ScreenOverlay* overlay = nullptr);

  /**
   * What the last extract() copied.
   */
  NODISCARD FORCEINLINE const RenderFrame&
  getFrame() const
  {
    return m_frame;
  }

#if USING(CH_EDITOR)
  /**
   * See RenderFrame::setHiddenObjects.
   */
  FORCEINLINE void
  setHiddenObjects(const UnorderedSet<const GameObject*>* hiddenObjects)
  {
    m_frame.setHiddenObjects(hiddenObjects);
  }
#endif // USING(CH_EDITOR)

  /**
   * Forgets the last frame's graph and returns it empty.
   */
  NODISCARD RenderGraph&
  beginFrame();

  /**
   * Adds the passes that draw what the camera of the extracted frame sees into output, then
   * the frame's debug lines.
   *
   * @return the scene depth, for passes the application adds after; invalid in view modes
   *         without one.
   */
  RGTextureHandle
  addScenePasses(RGTextureHandle output);

  NODISCARD FORCEINLINE ViewMode
  getViewMode() const
  {
    return m_viewMode;
  }

  /**
   * Off draws no shadow maps, whatever Renderer.Shadows says, for small views where they
   * cost more than they show. On by default.
   */
  FORCEINLINE void
  setShadowsEnabled(bool bEnabled) noexcept
  {
    m_bShadows = bEnabled;
  }

  /**
   * Off skips the scene's post-process passes, whatever Renderer.PostProcess says (the
   * editor's toolbar button). On by default.
   */
  FORCEINLINE void
  setPostProcessEnabled(bool bEnabled) noexcept
  {
    m_bPostProcessEnabled = bEnabled;
  }

  /**
   * Off skips the screen space ambient occlusion, whatever Renderer.SSAO says. On by
   * default.
   */
  FORCEINLINE void
  setScreenSpaceAOEnabled(bool bEnabled) noexcept
  {
    m_bScreenSpaceAO = bEnabled;
  }

  /**
   * Compiles the graph and records it into the command list of the frame.
   */
  void
  execute(ICommandList& commandList);

  /**
   * What the last frame drew. Kept until the next execute().
   */
  NODISCARD RenderFrameStats
  getLastFrameStats() const
  {
    return {.passes = m_graph.getExecutedPassStats(),
            .commands = m_frameCommandStats,
            .visibleItems = static_cast<uint32>(m_visibleItems.size()),
            .visibleLights = static_cast<uint32>(m_visibleLights.size()),
            .visibleSprites = m_visibleSprites};
  }

 private:
  /**
   * What the view mode draws; returns the scene depth like addScenePasses.
   */
  RGTextureHandle
  addViewModePasses(const RenderView& view, RGTextureHandle output);

  /**
   * The shadow maps, the active render path into an HDR scene color, then the tonemap into
   * output.
   */
  RGTextureHandle
  addLitPasses(const RenderView& view, RGTextureHandle output);

  /**
   * The sprites into a linear scene color, then its colors encoded into output. Returns no
   * depth: sprites sort instead of testing it.
   */
  RGTextureHandle
  addSpritePasses(const RenderView& view, RGTextureHandle output);

  /**
   * Drops the visible lights of the types the Renderer.*Lights settings turn off.
   */
  void
  filterLightTypes();

  /**
   * Tonemaps sceneColor into output with the frame's post-process passes around it.
   */
  void
  addTonemapAndPostProcess(RGTextureHandle sceneColor, RGTextureHandle output, bool bEncodeOnly);

  /**
   * Draws the ScreenOverlay the frame copied over output, when it holds anything.
   */
  void
  addOverlayPass(RGTextureHandle output);

  void
  updateSettings();

  SceneRendererDesc m_desc;
  // Written by extract() in the update, read while the next frame is built.
  RenderFrame m_frame;
  RenderGraph m_graph;
  TransientTexturePool m_texturePool;
  UniquePtr<ForwardRenderPath> m_forwardRenderPath;
  UniquePtr<DeferredRenderPath> m_deferredRenderPath;
  // The one of the two above that draws the Lit view modes, unless m_bSpritePath.
  IRenderPath* m_renderPath = nullptr;
  UniquePtr<SpritePass> m_spritePass;
  // Its own pass: a SpritePass keeps per-frame buffers, which the scene's sprites fill.
  UniquePtr<SpritePass> m_overlayPass;
  bool m_bSpritePath = false;
  UniquePtr<DebugRenderPath> m_debugRenderPath;
#if USING(CH_DEBUG_DRAW)
  UniquePtr<DebugLinePass> m_debugLinePass;
#endif // USING(CH_DEBUG_DRAW)
  UniquePtr<ShadowRenderer> m_shadowRenderer;
  UniquePtr<SkinningPass> m_skinningPass;
  UniquePtr<ImageBasedLighting> m_imageBasedLighting;
  UniquePtr<SkyPass> m_skyPass;
  UniquePtr<TonemapPass> m_tonemapPass;
  UniquePtr<PostProcessRenderer> m_postProcessRenderer;

  ViewMode m_viewMode = ViewMode::Lit;
  bool m_bShadows = true;
  bool m_bPostProcessEnabled = true;
  // Decided once per frame in addScenePasses.
  bool m_bRunPostProcess = false;
  bool m_bScreenSpaceAO = true;
  // The console variable texts the settings were parsed from, so they are parsed only on
  // change.
  String m_viewModeText;
  String m_renderPathText;
  String m_disabledPassesText;
  // Parsed from Renderer.DisabledPasses; the graph keeps views of them.
  Vector<String> m_disabledPasses;

  // Kept between frames, so gathering the visible items and lights does not allocate.
  Vector<const RenderItem*> m_visibleItems;
  Vector<const LightItem*> m_visibleLights;
  uint32 m_visibleSprites = 0;
  CommandListStats m_frameCommandStats;
  GpuProfiler m_gpuProfiler;
};

} // namespace chEngineSDK
