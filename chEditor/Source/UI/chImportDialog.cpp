/************************************************************************/
/**
 * @file chImportDialog.cpp
 * @author AccelMR
 * @date 2026/10/14
 * @brief
 *  Asks for a file and the options to import it with.
 */
/************************************************************************/
#include "chImportDialog.h"

#include "chAlgorithm.h"
#include "chAssetCodec.h"
#include "chAssetCodecManager.h"
#include "chAssetThumbnails.h"
#include "chAudioClipAsset.h"
#include "chEditorNotifications.h"
#include "chEnginePaths.h"
#include "chFileSystem.h"
#include "chFontAsset.h"
#include "chJobSystem.h"
#include "chLogger.h"
#include "chMath.h"
#include "chAssetManager.h"
#include "chModelAsset.h"
#include "chShaderAsset.h"
#include "chShaderHotReload.h"
#include "chSkeletonAsset.h"
#include "chSTDThreading.h"
#include "chStringUtils.h"
#include "chTextureAsset.h"
#include "chUIHelpers.h"

#include "imgui.h"

#if USING(CH_DISPLAY_SDL3)
#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_video.h>
#endif // USING(CH_DISPLAY_SDL3)

namespace chEngineSDK {
using namespace chUIHelpers;

CH_LOG_DECLARE_STATIC(ImportDialogLog, All);

namespace {
constexpr const ANSICHAR* kPopupName = "Import###ImportDialog";

constexpr const ANSICHAR* kSkeletonAuto = "Auto (reuse a compatible one)";
constexpr const ANSICHAR* kSkeletonCreateNew = "Create new";
constexpr const ANSICHAR* kSkeletonNone = "None (import as static)";
// Indexed by ModelExpandMode.
constexpr const ANSICHAR* kExpandModeLabels[] = {"Whole model", "One object per node",
                                                 "One object per mesh"};

struct QueuedImport
{
  Path file{};
  Path assetFolder{};
  // Set for a reimport: the asset the result replaces, and the options it had.
  UUID replaceTarget = UUID::null();
  ImportSettings settings{};
};

struct DialogState
{
  // Files waiting for the dialog, oldest first.
  Vector<QueuedImport> queue;
  UUID replaceTarget = UUID::null();
  // Raw, because codecs live in plugins and must not be kept alive past their unloading;
  // the dialog only uses it while it is open. Not null from open() until the options close,
  // so a second import waits for the first.
  IAssetCodec* codec = nullptr;
  // The file dialog keeps pointers to these until it answers.
  String filterPattern;
  String defaultLocation;
#if USING(CH_DISPLAY_SDL3)
  SDL_DialogFileFilter filter{};
#endif // USING(CH_DISPLAY_SDL3)
  bool bBrowsing = false;
  // Written by the file dialog's callback, which may run on another thread; chosenFile is
  // only read after bFileChosen is seen true.
  String chosenFile;
  Atomic<bool> bFileChosen{false};
  Path sourceFile;
  Path assetFolder;
  String fileName;
  ImportSettings settings;
  bool bModelOptions = false;
  bool bTextureOptions = false;
  bool bOpenRequested = false;
  // The running import. The worker only touches task, progress and bReadSucceeded, and
  // bReadSucceeded is only read after bReadDone is seen true.
  UniquePtr<IImportTask> task;
  UniquePtr<ImportProgress> progress;
  JobHandle worker;
  bool bReadSucceeded = false;
  Atomic<bool> bReadDone{false};
  EditorNotifications::TaskId taskId = EditorNotifications::NO_TASK;
  Event<void(const SPtr<IAsset>&)> onImported;
};

DialogState&
getState()
{
  static DialogState state;
  return state;
}

/*
 * Only models with bones read it. The project's skeletons are listed only while the combo
 * is open.
 */
void
renderSkeletonOption(ImportSettings& settings)
{
  SPtr<IAsset> existing;
  if (settings.skeletonMode == ImportSkeletonMode::Existing) {
    existing = AssetManager::instance().getAsset(settings.skeleton);
  }
  const ANSICHAR* preview = kSkeletonAuto;
  if (settings.skeletonMode == ImportSkeletonMode::CreateNew) {
    preview = kSkeletonCreateNew;
  }
  else if (settings.skeletonMode == ImportSkeletonMode::None) {
    preview = kSkeletonNone;
  }
  else if (existing) {
    preview = existing->getName();
  }
  if (ImGui::BeginCombo("Skeleton", preview)) {
    if (ImGui::Selectable(kSkeletonAuto, settings.skeletonMode == ImportSkeletonMode::Auto)) {
      settings.skeletonMode = ImportSkeletonMode::Auto;
    }
    if (ImGui::Selectable(kSkeletonCreateNew,
                          settings.skeletonMode == ImportSkeletonMode::CreateNew)) {
      settings.skeletonMode = ImportSkeletonMode::CreateNew;
    }
    if (ImGui::Selectable(kSkeletonNone, settings.skeletonMode == ImportSkeletonMode::None)) {
      settings.skeletonMode = ImportSkeletonMode::None;
    }
    for (const SPtr<IAsset>& asset : AssetManager::instance().getAllAssets()) {
      if (!asset->isTypeOf<SkeletonAsset>()) {
        continue;
      }
      ImGui::PushID(asset.get());
      if (ImGui::Selectable(asset->getName(), asset == existing)) {
        settings.skeletonMode = ImportSkeletonMode::Existing;
        settings.skeleton = asset->getUUID();
      }
      ImGui::SetItemTooltip("%s", asset->getAssetPath());
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  ImGui::SetItemTooltip("Ignored when the file has no skin. Auto reuses the skeleton an earlier import "
                        "of this file made, or any skeleton every bone of the file fits, so "
                        "they share animations; else a new one is made. A chosen skeleton "
                        "that does not fit also makes a new one. Animations imported without "
                        "their model never make one: they take the chosen skeleton or, with "
                        "Auto or New, any that fits, else none. None imports skinned meshes "
                        "as static meshes in their bind pose, without bones.");
}

/*
 */
void
renderModelOptions(ImportSettings& settings)
{
  ImGui::SeparatorText("Model");
  ImGui::Checkbox("Import model", &settings.importModel);
  ImGui::SetItemTooltip("Off imports only the animations of the file, for animation files "
                        "made for a character already imported. Files without meshes are "
                        "always imported that way.");

  ImGui::BeginDisabled(!settings.importModel);
  int32 expandMode = static_cast<int32>(settings.expandMode);
  if (ImGui::Combo("Place as", &expandMode, kExpandModeLabels,
                   static_cast<int32>(std::size(kExpandModeLabels)))) {
    settings.expandMode = static_cast<ModelExpandMode>(expandMode);
  }
  ImGui::SetItemTooltip("What dropping the model in a scene makes. Hold Alt while dropping "
                        "to place the whole model instead.");

  ImGui::Checkbox("Split into separate parts", &settings.splitParts);
  ImGui::SetItemTooltip("Cuts each mesh into the pieces that do not touch, so props the file "
                        "merged into one mesh can be moved one by one. Pieces whose bounds "
                        "overlap stay together. More parts mean more draw calls.");

  ImGui::Checkbox("Mask materials by texture alpha", &settings.autoAlphaMask);
  ImGui::SetItemTooltip("Materials the file gives no alpha mode become masked when their "
                        "base color texture has transparent pixels.");
  ImGui::EndDisabled();

  renderSkeletonOption(settings);

  // Without the model the animations are all that is imported.
  ImGui::BeginDisabled(!settings.importModel);
  ImGui::Checkbox("Import animations", &settings.importAnimations);
  ImGui::EndDisabled();
  ImGui::SetItemTooltip("Each animation of the file becomes an animation clip asset next to "
                        "the model.");
  ImGui::BeginDisabled(settings.importModel && !settings.importAnimations);
  if (ImGui::DragFloat("Sample rate", &settings.animationSampleRate, 1.0f, 1.0f, 240.0f,
                       "%.0f keys/s", ImGuiSliderFlags_AlwaysClamp)) {
    settings.animationSampleRate = Math::max(settings.animationSampleRate, 1.0f);
  }
  ImGui::SetItemTooltip("Keys are taken this many times per second, so finding the keys "
                        "around a time costs nothing while playing. More keys follow fast "
                        "motion closer and take more memory.");
  ImGui::EndDisabled();
}

/*
 */
void
renderTextureOptions(ImportSettings& settings)
{
  ImGui::SeparatorText("Texture");
  ImGui::Checkbox("sRGB (color data)", &settings.srgb);
  ImGui::SetItemTooltip("On for colors (base color, emissive); off for data such as normal "
                        "maps and masks.");
  ImGui::Checkbox("Generate mips", &settings.generateMips);
}

/*
 */
void
cancelImport(void* userData)
{
  DialogState& state = *static_cast<DialogState*>(userData);
  if (state.progress) {
    state.progress->cancel();
  }
}

/*
 */
void
startImport(DialogState& state)
{
  state.task = state.codec->createImportTask(state.sourceFile, state.fileName, state.settings);
  if (!state.task) {
    CH_LOG_ERROR(ImportDialogLog, "Failed to import asset: {0}", state.sourceFile);
    state.codec = nullptr;
    return;
  }
  state.progress = chMakeUnique<ImportProgress>();
  state.taskId = EditorNotifications::beginTask(
      String("Importing ") + state.sourceFile.getFileName(), cancelImport, &state);
  state.bReadSucceeded = false;
  state.bReadDone.store(false, std::memory_order_relaxed);
  state.worker = JobSystem::submit(
      "ImportAsset",
      [&state]() {
        state.bReadSucceeded = state.task->readSource(*state.progress);
        state.bReadDone.store(true, std::memory_order_release);
      },
      JobPriority::Background);
}

/*
 */
void
endImport(DialogState& state)
{
  EditorNotifications::endTask(state.taskId);
  state.taskId = EditorNotifications::NO_TASK;
  state.task.reset();
  state.progress.reset();
  state.codec = nullptr;
  state.replaceTarget = UUID::null();
}

/*
 */
void
updateProgress(DialogState& state)
{
  const ImportProgress& progress = *state.progress;
  EditorNotifications::setTaskProgress(state.taskId, progress.getFraction(),
                                       progress.getLabel());
}

/*
 */
void
showOptions(DialogState& state, const Path& file)
{
  const Vector<UUID> assetTypes = state.codec->getSupportedAssetTypes();
  state.sourceFile = file;
  state.fileName = file.getFileName(false);
  state.settings = ImportSettings{};
  state.bModelOptions =
      Algorithm::contains(assetTypes, AssetTypeTraits<ModelAsset>::getTypeId());
  state.bTextureOptions =
      Algorithm::contains(assetTypes, AssetTypeTraits<TextureAsset>::getTypeId());
  state.bOpenRequested = true;
}

#if USING(CH_DISPLAY_SDL3)
/*
 */
void SDLCALL
onFileChosen(void* userData, const ANSICHAR* const* fileList, int32 filter)
{
  CH_PARAMETER_UNUSED(userData);
  CH_PARAMETER_UNUSED(filter);
  DialogState& state = getState();
  state.chosenFile.clear();
  if (!fileList) {
    // SDL keeps the error per thread, so it must be read here.
    CH_LOG_ERROR(ImportDialogLog, "Could not open the file dialog: {0}", SDL_GetError());
  }
  else if (fileList[0]) {
    state.chosenFile = fileList[0];
  }
  state.bFileChosen.store(true, std::memory_order_release);
}
#endif // USING(CH_DISPLAY_SDL3)

/*
 */
void
takeChosenFile(DialogState& state)
{
  if (!state.bBrowsing || !state.bFileChosen.load(std::memory_order_acquire)) {
    return;
  }
  state.bFileChosen.store(false, std::memory_order_relaxed);
  state.bBrowsing = false;
  if (state.chosenFile.empty()) {
    state.codec = nullptr;
    return;
  }
  CH_LOG_INFO(ImportDialogLog, "Selected file: {0}", state.chosenFile);
  showOptions(state, Path(state.chosenFile));
}

/*
 * One file at a time, once nothing else is open or running.
 */
void
showNextQueued(DialogState& state)
{
  while (!state.codec && !state.queue.empty()) {
    QueuedImport next = std::move(state.queue.front());
    state.queue.erase(state.queue.begin());
    const SPtr<IAssetCodec> codec =
        AssetCodecManager::instance().getCodecForExtension(next.file.getExtension());
    if (!codec) {
      EditorNotifications::notify(NotificationLevel::Warning,
                                  "Cannot import " + next.file.getFileName(),
                                  "No importer reads this kind of file.");
      continue;
    }
    state.codec = codec.get();
    state.assetFolder = next.assetFolder;
    showOptions(state, next.file);
    state.replaceTarget = next.replaceTarget;
    if (!next.replaceTarget.isNull()) {
      state.settings = next.settings;
    }
  }
}

/*
 * The new asset's file takes the place of the old one's, so the old UUID stays.
 */
SPtr<IAsset>
replaceTarget(const DialogState& state, const SPtr<IAsset>& imported)
{
  AssetManager& assetManager = AssetManager::instance();
  const SPtr<IAsset> target = assetManager.getAsset(state.replaceTarget);
  const ANSICHAR* reason = nullptr;
  if (!target || !ImportDialog::canReimport(*target, reason)) {
    EditorNotifications::notify(NotificationLevel::Warning, "Reimport kept as a new asset",
                                String(imported->getName()) + ": " +
                                    (target ? reason : "the asset it replaced is gone."));
    return imported;
  }
  AssetThumbnails::forget(*target);
  const SPtr<IAsset> replaced = assetManager.replaceWithImported(target, imported);
  return replaced;
}
} // namespace

/*
 */
void
ImportDialog::open(IAssetCodec& codec, const Path& assetFolder)
{
  DialogState& state = getState();
  if (state.codec) {
    CH_LOG_WARNING(ImportDialogLog, "An import is already open; finish it first.");
    return;
  }

#if USING(CH_DISPLAY_SDL3)
  state.codec = &codec;
  state.assetFolder = assetFolder;
  state.filterPattern = StringUtils::join(codec.getSupportedExtensions(), ";");
  // A trailing separator tells SDL the location is a folder, not a file name, and the
  // Windows shell does not parse forward slashes.
  state.defaultLocation = EnginePaths::getAbsoluteGameAssetDirectory().toString() + "/";
#if USING(CH_PLATFORM_WIN32)
  state.defaultLocation = StringUtils::replaceAllChars(state.defaultLocation, '/', '\\');
#endif // USING(CH_PLATFORM_WIN32)
  state.bBrowsing = true;

  state.filter = {"Supported files", state.filterPattern.c_str()};
  // The SDL3 platform backend keeps the SDL window id in PlatformHandle.
  SDL_Window* window = SDL_GetWindowFromID(static_cast<SDL_WindowID>(
      reinterpret_cast<SIZE_T>(ImGui::GetMainViewport()->PlatformHandle)));
  SDL_ShowOpenFileDialog(onFileChosen, nullptr, window, &state.filter, 1,
                         state.defaultLocation.c_str(), false);
#else
  CH_PARAMETER_UNUSED(codec);
  CH_PARAMETER_UNUSED(assetFolder);
  CH_LOG_ERROR(ImportDialogLog, "There is no file dialog without SDL3.");
#endif // USING(CH_DISPLAY_SDL3)
}

/*
 */
void
ImportDialog::importFiles(Span<const Path> files, const Path& assetFolder)
{
  DialogState& state = getState();
  for (const Path& file : files) {
    state.queue.push_back({.file = file, .assetFolder = assetFolder});
  }
}

/*
 * Only types an import makes alone: a model brings materials, textures and clips along,
 * which an import into its folder would make again next to the old ones.
 */
bool
ImportDialog::canReimport(const IAsset& asset, const ANSICHAR*& outReason)
{
  const bool bSingleAsset = asset.isTypeOf<TextureAsset>() ||
                            asset.isTypeOf<AudioClipAsset>() || asset.isTypeOf<FontAsset>() ||
                            asset.isTypeOf<ShaderAsset>();
  if (!bSingleAsset) {
    outReason = "Only textures, sounds, fonts and shaders can be imported again in place.";
    return false;
  }
  const Path& source = asset.getEditorData().sourceFile;
  if (source.empty()) {
    outReason = "It was not imported from a file.";
    return false;
  }
  if (!FileSystem::isFile(source)) {
    outReason = "Its source file is gone.";
    return false;
  }
  // A shader compiles into its own asset, which may stay loaded.
  if (!asset.isTypeOf<ShaderAsset>() && !asset.isUnloaded()) {
    outReason = "It is in use: what uses it would keep the old data. Close the scene or "
                "editor that shows it first.";
    return false;
  }
  outReason = nullptr;
  return true;
}

/*
 */
void
ImportDialog::reimport(const SPtr<IAsset>& asset)
{
  const ANSICHAR* reason = nullptr;
  if (!asset || !canReimport(*asset, reason)) {
    return;
  }
  if (const SPtr<ShaderAsset> shader = asset->as<ShaderAsset>()) {
    static_cast<void>(ShaderHotReload::compileAgain(shader));
    return;
  }
  const AssetEditorData& editorData = asset->getEditorData();
  getState().queue.push_back({.file = editorData.sourceFile,
                              .assetFolder = Path(asset->getAssetPath()),
                              .replaceTarget = asset->getUUID(),
                              .settings = editorData.importSettings});
}

/*
 */
void
ImportDialog::render()
{
  DialogState& state = getState();
  takeChosenFile(state);
  if (!state.bBrowsing) {
    showNextQueued(state);
  }
  if (state.task) {
    updateProgress(state);
  }
  if (state.bOpenRequested) {
    ImGui::OpenPopup(kPopupName);
    state.bOpenRequested = false;
  }

  const ImGuiViewport* viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  if (!ImGui::BeginPopupModal(kPopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    return;
  }

  ImGui::Text("File: %s", state.sourceFile.getFileName().c_str());
  const SPtr<IAsset> target = state.replaceTarget.isNull()
                                   ? nullptr
                                   : AssetManager::instance().getAsset(state.replaceTarget);
  if (target) {
    ImGui::Text("Replaces: %s/%s", target->getAssetPath(), target->getName());
  }
  else {
    ImGui::Text("Into: %s", state.assetFolder.toString().c_str());
  }
  if (!state.queue.empty()) {
    ImGui::TextDisabled("%u more files wait", static_cast<uint32>(state.queue.size()));
  }
  if (state.bModelOptions) {
    renderModelOptions(state.settings);
  }
  if (state.bTextureOptions) {
    renderTextureOptions(state.settings);
  }

  ImGui::Separator();
  const float buttonWidth = ImGui::GetFontSize() * 7.0f;
  const bool bImport = ImGui::Button("Import", ImVec2(buttonWidth, 0.0f));
  ImGui::SameLine();
  const bool bCancel = ImGui::Button("Cancel", ImVec2(buttonWidth, 0.0f)) ||
                       ImGui::IsKeyPressed(ImGuiKey_Escape);
  if (bImport || bCancel) {
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();

  if (bImport && state.codec) {
    startImport(state);
  }
  else if (bCancel) {
    state.codec = nullptr;
    state.replaceTarget = UUID::null();
  }
}

/*
 */
void
ImportDialog::update()
{
  DialogState& state = getState();
  if (!state.task || !state.bReadDone.load(std::memory_order_acquire)) {
    return;
  }
  JobSystem::wait(state.worker);
  state.worker = {};

  const String fileName = state.sourceFile.getFileName();
  if (state.progress->isCancelled()) {
    CH_LOG_INFO(ImportDialogLog, "Import of {0} cancelled", state.sourceFile);
    EditorNotifications::notify(NotificationLevel::Info, "Import cancelled", fileName);
  }
  else if (!state.bReadSucceeded) {
    CH_LOG_ERROR(ImportDialogLog, "Failed to import asset: {0}", state.sourceFile);
  }
  else if (SPtr<IAsset> asset = state.task->createAssets(state.assetFolder)) {
    const bool bReimport = !state.replaceTarget.isNull();
    if (bReimport) {
      asset = replaceTarget(state, asset);
    }
    if (asset) {
      CH_LOG_INFO(ImportDialogLog, "Imported {0} as {1}", state.sourceFile, asset->getName());
      EditorNotifications::notify(NotificationLevel::Success,
                                  String(bReimport ? "Reimported " : "Imported ") +
                                      asset->getName(),
                                  state.assetFolder.toString());
      endImport(state);
      state.onImported(asset);
      return;
    }
  }
  else {
    CH_LOG_ERROR(ImportDialogLog, "Failed to import asset: {0}", state.sourceFile);
  }
  if (!state.progress->isCancelled()) {
    EditorNotifications::notify(NotificationLevel::Error, "Could not import " + fileName,
                                "See the Output Log for the reason.");
  }
  endImport(state);
}

/*
 */
void
ImportDialog::shutDown()
{
  DialogState& state = getState();
  if (!JobSystem::isDone(state.worker)) {
    state.progress->cancel();
    JobSystem::wait(state.worker);
  }
  state.worker = {};
  endImport(state);
}

/*
 */
HEvent
ImportDialog::onAssetImported(const Function<void(const SPtr<IAsset>&)>& callback)
{
  return getState().onImported.connect(callback);
}

/*
 */
void
ImportDialog::notifyImported(const SPtr<IAsset>& asset)
{
  getState().onImported(asset);
}

} // namespace chEngineSDK
