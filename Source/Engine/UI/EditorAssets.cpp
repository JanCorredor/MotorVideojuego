// Ventana Assets: árbol de carpetas con favoritos, cuadrícula o lista con miniaturas, buscador, renombrar, borrar y
// mover arrastrando. Lo que toca ficheros se encola y se hace al principio del frame siguiente.
// También el Inspector de un asset y la ventana Resources
#include "ModuleUI.h"
#include "EditorDragDrop.h"
#include "EditorIcons.h"
#include "EditorWidgets.h"
#include "../Engine.h"
#include "../Scene/Scene.h"
#include "../Scene/GameObjects/GameObject.h"
#include "../ResourceManagement/ResourceManager.h"
#include "../ResourceManagement/ResourceTexture.h"
#include "../ResourceManagement/Importers/ImporterManager.h"
#include "../../Utils/Log.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>

#ifdef _DEBUG
#include <tracy/Tracy.hpp>
#endif


using EditorWidgets::FlatButton;
using EditorWidgets::IconTooltip;

namespace
{
	enum class AssetKind { Folder, Texture, Model, Scene, Other };

	constexpr uint64_t ASSETS_CACHE_LIFETIME_MS = 1000; // el listado se relee cada segundo (cambios desde fuera)
	constexpr float LIST_MODE_ICON_SIZE = 20.0f;         // con el deslizador al mínimo: vista de lista
	constexpr size_t MAX_THUMBNAILS = 256;
	const char* FAVORITES[] = { "All Models", "All Textures", "All Scenes" };
	const char* ASSET_PAYLOADS[] = { EditorDragDrop::ASSET_TEXTURE, EditorDragDrop::ASSET_MODEL, EditorDragDrop::ASSET_SCENE,
		EditorDragDrop::ASSET_FOLDER, EditorDragDrop::ASSET_OTHER };

	// Todos los ficheros de Assets (buscador y favoritos)
	std::vector<std::string> allAssetFiles;
	bool allAssetFilesValid = false;
	// Resultado de la búsqueda cacheado (cada entrada hace un stat a disco): se rehace si cambia el texto, el filtro o el listado
	std::vector<FileSystem::DirectoryEntry> assetsSearchResults;
	std::string assetsSearchResultsKey;
	bool assetsSearchResultsValid = false;

	AssetKind GetAssetKind(const FileSystem::DirectoryEntry& entry)
	{
		if (entry.isDirectory) return AssetKind::Folder;
		switch (ResourceManager::GetResourceTypeFromExtension(FileSystem::GetExtensionLower(entry.path)))
		{
		case ResourceType::Texture: return AssetKind::Texture;
		case ResourceType::Model:   return AssetKind::Model;
		case ResourceType::Scene:   return AssetKind::Scene;
		default:                    return AssetKind::Other;
		}
	}

	const char* KindIcon(AssetKind kind)
	{
		switch (kind)
		{
		case AssetKind::Folder:  return ICON_FA_FOLDER;
		case AssetKind::Texture: return ICON_FA_IMAGE;
		case AssetKind::Model:   return ICON_FA_CUBES;
		case AssetKind::Scene:   return ICON_FA_CLAPPERBOARD;
		default:                 return ICON_FA_FILE;
		}
	}

	ImVec4 KindColor(AssetKind kind)
	{
		switch (kind)
		{
		case AssetKind::Folder:  return EditorPalette::ICON_FOLDER;
		case AssetKind::Texture: return EditorPalette::ICON_TEXTURE;
		case AssetKind::Model:   return EditorPalette::ICON_MODEL;
		case AssetKind::Scene:   return EditorPalette::ICON_SCENE;
		default:                 return EditorPalette::ICON_NEUTRAL;
		}
	}

	const char* KindName(AssetKind kind)
	{
		switch (kind)
		{
		case AssetKind::Folder:  return "Folder";
		case AssetKind::Texture: return "Texture";
		case AssetKind::Model:   return "Model";
		case AssetKind::Scene:   return "Scene";
		default:                 return "File";
		}
	}

	const char* PayloadType(AssetKind kind)
	{
		switch (kind)
		{
		case AssetKind::Folder:  return EditorDragDrop::ASSET_FOLDER;
		case AssetKind::Texture: return EditorDragDrop::ASSET_TEXTURE;
		case AssetKind::Model:   return EditorDragDrop::ASSET_MODEL;
		case AssetKind::Scene:   return EditorDragDrop::ASSET_SCENE;
		default:                 return EditorDragDrop::ASSET_OTHER;
		}
	}

	const ResourceTexture* GetTextureResource(const ResourceManager* resources, UID uid)
	{
		const Resource* resource = resources ? resources->GetResource(uid) : nullptr;
		return (resource && resource->GetType() == ResourceType::Texture) ? static_cast<const ResourceTexture*>(resource) : nullptr;
	}

	std::string FormatBytes(size_t bytes)
	{
		char buffer[64];
		const double value = static_cast<double>(bytes);
		if (bytes >= 1024 * 1024) std::snprintf(buffer, sizeof(buffer), "%.2f MB", value / (1024.0 * 1024.0));
		else if (bytes >= 1024) std::snprintf(buffer, sizeof(buffer), "%.1f KB", value / 1024.0);
		else std::snprintf(buffer, sizeof(buffer), "%zu B", bytes);
		return buffer;
	}

	// Recorta con "..." para que quepa en 'width' (nombres bajo los iconos)
	std::string Ellipsize(const std::string& text, float width)
	{
		if (ImGui::CalcTextSize(text.c_str()).x <= width) return text;
		std::string result = text;
		while (!result.empty() && ImGui::CalcTextSize((result + "...").c_str()).x > width) result.pop_back();
		return result + "...";
	}

	bool IsValidFileName(const std::string& name)
	{
		return !name.empty() && name != "." && name != ".." && name.find_first_of("/\\:*?\"<>|") == std::string::npos;
	}

	// Con un layout guardado sin esta ventana, la primera vez se acopla junto a Console
	void DockNextToConsoleFirstTime()
	{
		if (ImGuiWindow* console = ImGui::FindWindowByName(EditorWindows::CONSOLE))
		{
			if (console->DockId != 0) ImGui::SetNextWindowDockID(console->DockId, ImGuiCond_FirstUseEver);
		}
	}

	FileSystem::DirectoryEntry MakeEntry(const std::string& path)
	{
		FileSystem::DirectoryEntry entry;
		entry.path = path;
		entry.name = FileSystem::GetFileName(path);
		entry.isDirectory = FileSystem::IsDirectory(path);
		return entry;
	}

	// Asset soltado sobre una carpeta: se mueve dentro
	void AcceptMoveIntoFolder(const std::string& folder, const std::function<void(const std::string&, const std::string&)>& move)
	{
		for (const char* type : ASSET_PAYLOADS)
		{
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(type))
			{
				const EditorDragDrop::AssetPayload asset = EditorDragDrop::ReadAssetPayload(payload->Data, payload->DataSize);
				const std::string target = FileSystem::Join(folder, FileSystem::GetFileName(asset.path));
				if (asset.path[0] != '\0' && asset.path != folder && target != asset.path) move(asset.path, target);
			}
		}
	}
}

// =====================================================================================
// OPERACIONES DIFERIDAS
// =====================================================================================
void ModuleUI::QueueAssetOperation(AssetOperation operation, const std::string& path, const std::string& newPath)
{
	PendingAssetOperation pending;
	pending.operation = operation;
	pending.path = path;
	pending.newPath = newPath;
	pending.textureSettings = editingTextureSettings;
	pending.modelSettings = editingModelSettings;
	pendingAssetOperations.push_back(std::move(pending));
}

void ModuleUI::ProcessPendingAssetOperations()
{
	if (pendingAssetOperations.empty()) return;

	ResourceManager* resources = Engine::GetInstance().resources.get();
	if (resources == nullptr)
	{
		pendingAssetOperations.clear();
		return;
	}

	// Las miniaturas pueden ser de texturas que se van a borrar o reimportar
	ReleaseThumbnails();

	std::vector<PendingAssetOperation> operations;
	operations.swap(pendingAssetOperations);

	for (const PendingAssetOperation& pending : operations)
	{
		switch (pending.operation)
		{
		case AssetOperation::Delete:
			resources->DeleteAsset(pending.path);
			break;
		case AssetOperation::DeleteFolder:
			resources->DeleteFolder(pending.path);
			break;
		case AssetOperation::Reimport:
			resources->ImportAsset(pending.path, true);
			break;
		case AssetOperation::ApplyTextureSettings:
			if (resources->SetTextureImportSettings(pending.path, pending.textureSettings)) savedTextureSettings = pending.textureSettings;
			break;
		case AssetOperation::ApplyModelSettings:
			if (resources->SetModelImportSettings(pending.path, pending.modelSettings))
			{
				savedModelSettings = pending.modelSettings;
				if (Scene* scene = Engine::GetInstance().scene.get()) scene->MarkSpacePartitioningDirty();
			}
			break;
		case AssetOperation::Refresh:
			resources->RefreshAssets();
			break;
		case AssetOperation::Rename:
			if (resources->RenameAsset(pending.path, pending.newPath))
			{
				const auto remap = [&](std::string& path)
				{
					if (path == pending.path) path = pending.newPath;
					else if (!path.empty() && FileSystem::IsInsideFolder(path, pending.path)) path = pending.newPath + path.substr(pending.path.size());
				};
				remap(selectedAssetPath);
				for (std::string& selected : selectedAssetPaths) remap(selected);
				remap(assetsCurrentFolder);
				remap(editingSettingsPath);
			}
			break;
		}

		if (pending.operation == AssetOperation::Delete || pending.operation == AssetOperation::DeleteFolder)
		{
			selectedAssetPaths.erase(std::remove_if(selectedAssetPaths.begin(), selectedAssetPaths.end(),
				[&](const std::string& selected) { return FileSystem::IsInsideFolder(selected, pending.path); }), selectedAssetPaths.end());
		}
		// Si se ha borrado lo seleccionado (o su carpeta), el Inspector deja de mostrarlo
		if ((pending.operation == AssetOperation::Delete || pending.operation == AssetOperation::DeleteFolder) &&
			!selectedAssetPath.empty() && FileSystem::IsInsideFolder(selectedAssetPath, pending.path))
		{
			selectedAssetPath.clear();
			editingSettingsPath.clear();
			inspectorShowsAsset = false;
		}
	}
	InvalidateAssetsCache();
}

// =====================================================================================
// CACHÉ DE CARPETAS, SELECCIÓN Y ABRIR
// =====================================================================================
const std::vector<FileSystem::DirectoryEntry>& ModuleUI::GetCachedDirectory(const std::string& folder)
{
	auto it = assetsDirectoryCache.find(folder);
	if (it == assetsDirectoryCache.end())
	{
		std::vector<FileSystem::DirectoryEntry> entries = FileSystem::ListDirectory(folder);
		// Los .meta son del motor: no se muestran
		entries.erase(std::remove_if(entries.begin(), entries.end(), [](const FileSystem::DirectoryEntry& entry)
			{
				return !entry.isDirectory && FileSystem::GetExtensionLower(entry.name) == FileSystem::META_EXTENSION;
			}), entries.end());
		it = assetsDirectoryCache.emplace(folder, std::move(entries)).first;
	}
	// Referencia estable en el frame: la caché solo se vacía al empezar el panel (InvalidateAssetsCache solo marca)
	return it->second;
}

const std::vector<FileSystem::DirectoryEntry>& ModuleUI::GetAssetsSearchResults()
{
	if (!allAssetFilesValid)
	{
		allAssetFiles.clear();
		FileSystem::ListFilesRecursive(FileSystem::ASSETS_DIR, allAssetFiles);
		std::sort(allAssetFiles.begin(), allAssetFiles.end(), FileSystem::LessCaseInsensitive);
		allAssetFilesValid = true;
		assetsSearchResultsValid = false;
	}

	const std::string searchLower = FileSystem::ToLower(assetsSearch);
	const std::string key = std::to_string(assetsFavorite) + '|' + searchLower;
	if (assetsSearchResultsValid && key == assetsSearchResultsKey) return assetsSearchResults;

	std::vector<FileSystem::DirectoryEntry>& results = assetsSearchResults;
	results.clear();
	for (const std::string& file : allAssetFiles)
	{
		if (FileSystem::GetExtensionLower(file) == FileSystem::META_EXTENSION) continue;
		const ResourceType type = ResourceManager::GetResourceTypeFromExtension(FileSystem::GetExtensionLower(file));
		if (assetsFavorite == 0 && type != ResourceType::Model) continue;
		if (assetsFavorite == 1 && type != ResourceType::Texture) continue;
		if (assetsFavorite == 2 && type != ResourceType::Scene) continue;
		if (!searchLower.empty() && FileSystem::ToLower(FileSystem::GetFileName(file)).find(searchLower) == std::string::npos) continue;
		results.push_back(MakeEntry(file));
	}
	assetsSearchResultsKey = key;
	assetsSearchResultsValid = true;
	return results;
}

void ModuleUI::SelectAsset(const std::string& path)
{
	selectedAssetPath = path;
	selectedAssetPaths.assign(1, path);
	assetsRangeAnchor = path;
	inspectorShowsAsset = true;
}

bool ModuleUI::IsAssetSelected(const std::string& path) const
{
	return std::find(selectedAssetPaths.begin(), selectedAssetPaths.end(), path) != selectedAssetPaths.end();
}

// Mover a una carpeta lo arrastrado: toda la selección si el asset arrastrado está en ella
void ModuleUI::QueueMoveAssets(const std::string& draggedPath, const std::string& folder)
{
	const std::vector<std::string> paths = (IsAssetSelected(draggedPath) && selectedAssetPaths.size() > 1) ? selectedAssetPaths : std::vector<std::string>{ draggedPath };
	for (const std::string& path : paths)
	{
		// Una carpeta no puede ir dentro de sí misma ni de una subcarpeta suya
		if (path == folder || FileSystem::IsInsideFolder(folder, path)) continue;
		const std::string target = FileSystem::Join(folder, FileSystem::GetFileName(path));
		if (target != path) QueueAssetOperation(AssetOperation::Rename, path, target);
	}
}

void ModuleUI::SetAssetsFolder(const std::string& folder)
{
	if (folder == assetsCurrentFolder && assetsFavorite < 0 && assetsSearch[0] == '\0') return;
	assetsCurrentFolder = folder;
	assetsFavorite = -1;
	assetsSearch[0] = '\0';
	renamingAssetPath.clear();
	ReleaseThumbnails();
}

void ModuleUI::OpenAsset(const std::string& path, bool isDirectory)
{
	ResourceManager* resources = Engine::GetInstance().resources.get();
	Scene* scene = Engine::GetInstance().scene.get();
	if (resources == nullptr || scene == nullptr) return;

	if (isDirectory)
	{
		SetAssetsFolder(path);
		return;
	}

	switch (ResourceManager::GetResourceTypeFromExtension(FileSystem::GetExtensionLower(path)))
	{
	case ResourceType::Model:
		// Doble clic en un modelo: se instancia en la escena
		undo.RecordSnapshot("Instanciar modelo");
		if (GameObject* instance = scene->InstantiateModel(resources->GetAssetUID(path))) scene->Select(instance);
		break;
	case ResourceType::Texture:
		// Doble clic en una textura: se aplica al GameObject activo y a sus hijos
		if (GameObject* selected = scene->GetSelected())
		{
			undo.RecordSnapshot("Asignar textura");
			if (ImporterManager::AssignTextureToHierarchy(resources->GetAssetUID(path), selected)) scene->MarkSceneDirty();
		}
		else
		{
			LOG_WARNING("[Assets] Selecciona un GameObject para aplicarle la textura");
		}
		break;
	case ResourceType::Scene:
		RequestLoadSceneWithGuard(path);
		break;
	default:
		break;
	}
}

// Abre la carpeta en el explorador del sistema (la del fichero si es un fichero)
void ModuleUI::RevealInExplorer(const std::string& projectPath)
{
	const std::string folder = FileSystem::IsDirectory(projectPath) ? projectPath : FileSystem::GetParentPath(projectPath);
	std::error_code ec;
	const std::filesystem::path absolute = std::filesystem::absolute(std::filesystem::u8path(FileSystem::ToDiskPath(folder)), ec);
	const std::string target = ec ? FileSystem::ToDiskPath(folder) : absolute.u8string();
	if (!SDL_OpenURL(target.c_str()))
	{
		LOG_ERROR("[Assets] No se pudo abrir '%s' en el explorador: %s", target.c_str(), SDL_GetError());
	}
}

// =====================================================================================
// MINIATURAS (texturas cargadas en la GPU mientras se ven)
// =====================================================================================
unsigned int ModuleUI::GetAssetThumbnail(UID textureUID)
{
	ResourceManager* resources = Engine::GetInstance().resources.get();
	if (resources == nullptr || textureUID == INVALID_UID) return 0;

	const ResourceTexture* texture = GetTextureResource(resources, textureUID);
	if (texture == nullptr) return 0;
	if (texture->IsLoaded()) return texture->GetGLID();

	// +1 referencia para ver la miniatura; se suelta al cambiar de carpeta o de búsqueda
	if (thumbnailRefs.size() >= MAX_THUMBNAILS) return 0;
	if (thumbnailRefs.insert(textureUID).second) resources->RequestResource(textureUID);
	texture = GetTextureResource(resources, textureUID);
	return (texture && texture->IsLoaded()) ? texture->GetGLID() : 0;
}

void ModuleUI::ReleaseThumbnails()
{
	ResourceManager* resources = Engine::GetInstance().resources.get();
	if (resources != nullptr)
	{
		for (UID uid : thumbnailRefs) resources->ReleaseResource(uid);
	}
	thumbnailRefs.clear();
}

// =====================================================================================
// RENOMBRAR (F2)
// =====================================================================================
void ModuleUI::BeginAssetRename(const std::string& path)
{
	if (path.empty() || path == FileSystem::ASSETS_DIR) return;
	renamingAssetPath = path;
	const std::string name = FileSystem::IsDirectory(path) ? FileSystem::GetFileName(path) : FileSystem::GetFileNameNoExtension(path);
	strncpy_s(assetRenameBuffer, sizeof(assetRenameBuffer), name.c_str(), _TRUNCATE);
	assetRenameFocusPending = true;
}

void ModuleUI::CommitAssetRename()
{
	if (renamingAssetPath.empty()) return;
	const std::string oldPath = renamingAssetPath;
	renamingAssetPath.clear();

	const std::string newName = assetRenameBuffer;
	if (!IsValidFileName(newName)) return;

	// La extensión no se toca (se conserva tal cual, con sus mayúsculas)
	const bool isFolder = FileSystem::IsDirectory(oldPath);
	const size_t extensionLength = isFolder ? 0 : FileSystem::GetExtensionLower(oldPath).size();
	const std::string extension = oldPath.substr(oldPath.size() - extensionLength);
	const std::string newPath = FileSystem::Join(FileSystem::GetParentPath(oldPath), newName + extension);
	if (newPath == oldPath) return;
	if (FileSystem::Exists(newPath))
	{
		LOG_WARNING("[Assets] Ya existe '%s'", newPath.c_str());
		return;
	}
	QueueAssetOperation(AssetOperation::Rename, oldPath, newPath);
}

// =====================================================================================
// VENTANA ASSETS
// =====================================================================================
void ModuleUI::DrawAssetsPanel()
{
	#ifdef _DEBUG
		ZoneScoped;
	#endif
	assetsFocused = false;
	if (!showAssets) return;

	ResourceManager* resources = Engine::GetInstance().resources.get();

	// Listado cacheado y releído como mucho una vez por segundo: así ve lo que se añade o borra desde fuera
	const uint64_t now = SDL_GetTicks();
	if (assetsCacheInvalid || now - assetsCacheTime > ASSETS_CACHE_LIFETIME_MS)
	{
		assetsDirectoryCache.clear();
		allAssetFilesValid = false;
		assetsSearchResultsValid = false;
		assetsCacheTime = now;
		assetsCacheInvalid = false;
	}

	DockNextToConsoleFirstTime();

	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	const bool open = ImGui::Begin(EditorWindows::ASSETS, &showAssets);
	ImGui::PopStyleVar();
	if (!open)
	{
		ImGui::End();
		return;
	}
	assetsFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

	// Si la carpeta abierta ya no existe (borrada desde fuera) se vuelve a Assets
	if (!FileSystem::IsDirectory(assetsCurrentFolder)) assetsCurrentFolder = FileSystem::ASSETS_DIR;
	if (resources) resources->SetImportFolder(assetsCurrentFolder);

	DrawAssetsToolbar();

	// --------------------- Árbol de carpetas (izquierda) --------------------
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f, 4.0f));
	ImGui::BeginChild("AssetsTree", ImVec2(220.0f, 0.0f), ImGuiChildFlags_ResizeX | ImGuiChildFlags_AlwaysUseWindowPadding);
	{
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 1.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 2.0f));

		// Favoritos: búsquedas guardadas por tipo
		const ImVec2 favPos = ImGui::GetCursorScreenPos();
		const bool favoritesOpen = ImGui::TreeNodeEx("##Favorites", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding, "%s", "");
		EditorIcons::DrawIconLabel(ImVec2(favPos.x + ImGui::GetTreeNodeToLabelSpacing(), favPos.y + 2.0f), ICON_FA_STAR, EditorPalette::ICON_FOLDER, "Favorites", ImGui::GetStyleColorVec4(ImGuiCol_Text));
		if (favoritesOpen)
		{
			for (int i = 0; i < IM_ARRAYSIZE(FAVORITES); ++i)
			{
				const ImVec2 pos = ImGui::GetCursorScreenPos();
				ImGui::TreeNodeEx(FAVORITES[i], ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth |
					ImGuiTreeNodeFlags_FramePadding | (assetsFavorite == i ? ImGuiTreeNodeFlags_Selected : 0), "%s", "");
				const bool clicked = ImGui::IsItemClicked();
				EditorIcons::DrawIconLabel(ImVec2(pos.x + ImGui::GetTreeNodeToLabelSpacing(), pos.y + 2.0f), ICON_FA_MAGNIFYING_GLASS, ImVec4(0.7f, 0.7f, 0.7f, 1.0f), FAVORITES[i], ImGui::GetStyleColorVec4(ImGuiCol_Text));
				if (clicked)
				{
					ReleaseThumbnails();
					assetsFavorite = i;
					assetsSearch[0] = '\0';
				}
			}
			ImGui::TreePop();
		}
		ImGui::Spacing();
		DrawAssetsFolderTree(FileSystem::ASSETS_DIR);
		ImGui::PopStyleVar(2);
	}
	ImGui::EndChild();
	ImGui::PopStyleVar();

	ImGui::SameLine(0.0f, 0.0f);

	// --------------------- Contenido de la carpeta (derecha) -----------------
	ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.06f));
	ImGui::BeginChild("AssetsContentArea", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
	ImGui::PopStyleColor();
	previousAssetsRowOrder.swap(assetsRowOrder);
	assetsRowOrder.clear();
	DrawAssetsContent();
	ImGui::EndChild();

	// Atajos: Supr borra, F2 renombra, Intro abre, Retroceso sube de carpeta
	const bool typing = ImGui::GetIO().WantTextInput || !renamingAssetPath.empty();
	if (assetsFocused && !typing && !selectedAssetPath.empty())
	{
		if (ImGui::IsKeyPressed(ImGuiKey_Delete, false))
		{
			pendingDeletePath = selectedAssetPath;
			pendingDeleteIsFolder = FileSystem::IsDirectory(selectedAssetPath);
			pendingDeletePaths = selectedAssetPaths.size() > 1 ? selectedAssetPaths : std::vector<std::string>{ selectedAssetPath };
			// El aviso de carpeta sale si cualquiera de los seleccionados lo es
			pendingDeleteIsFolder = std::any_of(pendingDeletePaths.begin(), pendingDeletePaths.end(), [](const std::string& path) { return FileSystem::IsDirectory(path); });
			openDeletePopup = true;
		}
		if (ImGui::IsKeyPressed(ImGuiKey_F2, false)) BeginAssetRename(selectedAssetPath);
		if (ImGui::IsKeyPressed(ImGuiKey_Enter, false)) OpenAsset(selectedAssetPath, FileSystem::IsDirectory(selectedAssetPath));
	}
	if (assetsFocused && !typing && ImGui::IsKeyPressed(ImGuiKey_Backspace, false) && assetsCurrentFolder != FileSystem::ASSETS_DIR)
	{
		SetAssetsFolder(FileSystem::GetParentPath(assetsCurrentFolder));
	}

	ImGui::End();
}

void ModuleUI::DrawAssetsToolbar()
{
	ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorPalette::PANEL_TOOLBAR);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f, 2.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 2.0f));
	ImGui::BeginChild("AssetsToolbar", ImVec2(0.0f, ImGui::GetFrameHeight() + 4.0f), ImGuiChildFlags_AlwaysUseWindowPadding,
		ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

	if (FlatButton(ICON_FA_PLUS " " ICON_FA_CARET_DOWN "##AssetsCreate")) ImGui::OpenPopup("AssetsCreatePopup");
	IconTooltip("Create");
	if (ImGui::BeginPopup("AssetsCreatePopup"))
	{
		if (ImGui::MenuItem(ICON_FA_FOLDER "  Folder")) openNewFolderPopup = true;
		ImGui::Separator();
		if (ImGui::MenuItem(ICON_FA_CLAPPERBOARD "  Scene (save current as...)")) TriggerSaveSceneAs();
		ImGui::EndPopup();
	}
	ImGui::SameLine();
	if (FlatButton(ICON_FA_ARROWS_ROTATE "##AssetsRefresh")) QueueAssetOperation(AssetOperation::Refresh, std::string());
	IconTooltip("Refresh (Ctrl+R): import new files and clean deleted ones");

	const float searchWidth = std::min(260.0f, std::max(100.0f, ImGui::GetContentRegionAvail().x * 0.4f));
	ImGui::SameLine(ImGui::GetWindowWidth() - searchWidth - 8.0f);
	ImGui::SetNextItemWidth(searchWidth);
	const bool wasSearching = assetsSearch[0] != '\0';
	if (ImGui::InputTextWithHint("##AssetsSearch", ICON_FA_MAGNIFYING_GLASS " Search", assetsSearch, sizeof(assetsSearch)))
	{
		// Al empezar o terminar de buscar cambia lo que se ve: fuera las miniaturas de antes
		if (wasSearching != (assetsSearch[0] != '\0')) ReleaseThumbnails();
	}

	ImGui::EndChild();
	ImGui::PopStyleVar(2);
	ImGui::PopStyleColor();
}

void ModuleUI::DrawAssetsFolderTree(const std::string& folder)
{
	const std::vector<FileSystem::DirectoryEntry>& entries = GetCachedDirectory(folder);
	const bool hasSubfolders = std::any_of(entries.begin(), entries.end(),
		[](const FileSystem::DirectoryEntry& entry) { return entry.isDirectory; });

	ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding;
	if (folder == FileSystem::ASSETS_DIR) flags |= ImGuiTreeNodeFlags_DefaultOpen;
	if (!hasSubfolders) flags |= ImGuiTreeNodeFlags_Leaf;
	const bool isCurrent = (folder == assetsCurrentFolder && assetsFavorite < 0 && assetsSearch[0] == '\0');
	if (isCurrent) flags |= ImGuiTreeNodeFlags_Selected;
	// La carpeta abierta y sus padres se despliegan
	if (FileSystem::IsInsideFolder(assetsCurrentFolder, folder) && folder != assetsCurrentFolder) ImGui::SetNextItemOpen(true, ImGuiCond_Appearing);

	const ImVec2 nodePos = ImGui::GetCursorScreenPos();
	const bool open = ImGui::TreeNodeEx(folder.c_str(), flags, "%s", "");
	const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen();
	if (ImGui::BeginDragDropTarget())
	{
		AcceptMoveIntoFolder(folder, [this](const std::string& from, const std::string& to) { QueueMoveAssets(from, FileSystem::GetParentPath(to)); });
		ImGui::EndDragDropTarget();
	}
	EditorIcons::DrawIconLabel(ImVec2(nodePos.x + ImGui::GetTreeNodeToLabelSpacing(), nodePos.y + 2.0f),
		isCurrent ? ICON_FA_FOLDER_OPEN : ICON_FA_FOLDER, EditorPalette::ICON_FOLDER,
		FileSystem::GetFileName(folder).c_str(), ImGui::GetStyleColorVec4(ImGuiCol_Text));
	if (clicked) SetAssetsFolder(folder);

	if (open)
	{
		for (const FileSystem::DirectoryEntry& entry : entries)
		{
			if (entry.isDirectory) DrawAssetsFolderTree(entry.path);
		}
		ImGui::TreePop();
	}
}

void ModuleUI::DrawAssetsContent()
{
	// ---------------------- Ruta clicable ----------------------
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 3.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 1.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, 2.0f));
	ImGui::BeginChild("AssetsBreadcrumbs", ImVec2(0.0f, ImGui::GetFrameHeight() + 6.0f), ImGuiChildFlags_AlwaysUseWindowPadding,
		ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
	const bool searching = assetsSearch[0] != '\0' || assetsFavorite >= 0;
	if (searching)
	{
		ImGui::AlignTextToFramePadding();
		if (assetsFavorite >= 0) ImGui::TextUnformatted(FAVORITES[assetsFavorite]);
		else ImGui::Text("Search: In Assets  \"%s\"", assetsSearch);
	}
	else
	{
		// "Assets > Carpeta > Subcarpeta": cada parte lleva a esa carpeta
		std::vector<std::string> parts;
		std::string path = assetsCurrentFolder;
		while (!path.empty())
		{
			parts.push_back(path);
			if (path == FileSystem::ASSETS_DIR) break;
			const std::string parent = FileSystem::GetParentPath(path);
			if (parent == path) break;
			path = parent;
		}
		std::reverse(parts.begin(), parts.end());
		for (size_t i = 0; i < parts.size(); ++i)
		{
			if (i > 0)
			{
				ImGui::SameLine();
				ImGui::AlignTextToFramePadding();
				ImGui::TextDisabled(ICON_FA_ANGLE_RIGHT);
				ImGui::SameLine();
			}
			ImGui::PushID(static_cast<int>(i));
			const bool last = (i + 1 == parts.size());
			if (last) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
			if (FlatButton(FileSystem::GetFileName(parts[i]).c_str())) SetAssetsFolder(parts[i]);
			if (last) ImGui::PopStyleColor();
			if (!last && ImGui::BeginDragDropTarget())
			{
				AcceptMoveIntoFolder(parts[i], [this](const std::string& from, const std::string& to) { QueueMoveAssets(from, FileSystem::GetParentPath(to)); });
				ImGui::EndDragDropTarget();
			}
			ImGui::PopID();
		}
	}
	ImGui::EndChild();
	ImGui::PopStyleVar(3);

	// ---------------------- Lista / cuadrícula ----------------------
	const float bottomBarHeight = ImGui::GetFrameHeight() + 6.0f;
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
	ImGui::BeginChild("AssetsItems", ImVec2(0.0f, -bottomBarHeight), ImGuiChildFlags_AlwaysUseWindowPadding);
	{
		const std::vector<FileSystem::DirectoryEntry>& entries = searching ? GetAssetsSearchResults() : GetCachedDirectory(assetsCurrentFolder);
		if (entries.empty())
		{
			ImGui::TextDisabled(searching ? "No results" : "This folder is empty.\nDrag files from the OS file explorer to import them here.");
		}

		const bool listMode = assetsIconSize <= LIST_MODE_ICON_SIZE;
		if (listMode)
		{
			ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 1.0f));
			for (const FileSystem::DirectoryEntry& entry : entries) DrawAssetsListItem(entry);
			ImGui::PopStyleVar();
		}
		else
		{
			const float tileWidth = assetsIconSize + 20.0f;
			const float availWidth = ImGui::GetContentRegionAvail().x;
			const int columns = std::max(1, static_cast<int>((availWidth + 6.0f) / (tileWidth + 6.0f)));
			int column = 0;
			ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 6.0f));

			ResourceManager* resources = Engine::GetInstance().resources.get();
			for (const FileSystem::DirectoryEntry& entry : entries)
			{
				if (column > 0) ImGui::SameLine();
				DrawAssetsGridItem(entry, tileWidth);
				column = (column + 1) % columns;

				// Mallas de un modelo desplegado (sub-assets)
				if (GetAssetKind(entry) != AssetKind::Model || expandedModels.count(entry.path) == 0 || resources == nullptr) continue;
				const std::vector<UID> uids = resources->GetAssetResources(entry.path);
				for (size_t i = 1; i < uids.size(); ++i)
				{
					const Resource* mesh = resources->GetResource(uids[i]);
					if (mesh == nullptr) continue;
					if (column > 0) ImGui::SameLine();
					column = (column + 1) % columns;

					ImGui::PushID(entry.path.c_str());
					ImGui::PushID(static_cast<int>(i));
					const ImVec2 pos = ImGui::GetCursorScreenPos();
					const ImVec2 tile(tileWidth, assetsIconSize + ImGui::GetTextLineHeight() + 12.0f);
					ImGui::InvisibleButton("##meshTile", tile);
					ImDrawList* drawList = ImGui::GetWindowDrawList();
					drawList->AddRectFilled(pos, ImVec2(pos.x + tile.x, pos.y + tile.y), IM_COL32(255, 255, 255, ImGui::IsItemHovered() ? 22 : 10), 3.0f);
					const float iconSize = assetsIconSize * 0.55f;
					const ImVec2 iconTextSize = ImGui::GetFont()->CalcTextSizeA(iconSize, FLT_MAX, 0.0f, ICON_FA_DRAW_POLYGON);
					drawList->AddText(ImGui::GetFont(), iconSize, ImVec2(pos.x + (tile.x - iconTextSize.x) * 0.5f, pos.y + 4.0f + (assetsIconSize - iconTextSize.y) * 0.5f),
						ImGui::GetColorU32(EditorPalette::ICON_MESH), ICON_FA_DRAW_POLYGON);
					const std::string name = Ellipsize(mesh->GetName(), tile.x - 4.0f);
					const float nameWidth = ImGui::CalcTextSize(name.c_str()).x;
					drawList->AddText(ImVec2(pos.x + (tile.x - nameWidth) * 0.5f, pos.y + assetsIconSize + 8.0f), ImGui::GetColorU32(ImGuiCol_Text), name.c_str());
					if (ImGui::BeginDragDropSource())
					{
						const EditorDragDrop::AssetPayload payload = EditorDragDrop::MakeAssetPayload(mesh->GetUID(), entry.path);
						ImGui::SetDragDropPayload(EditorDragDrop::ASSET_MESH, &payload, sizeof(payload));
						ImGui::TextColored(EditorPalette::ICON_MESH, ICON_FA_DRAW_POLYGON);
						ImGui::SameLine();
						ImGui::TextUnformatted(mesh->GetName().c_str());
						ImGui::EndDragDropSource();
					}
					ImGui::SetItemTooltip("%s (Mesh)\nRefs: %u | Loaded: %s\nDrag it to the Scene view or to a Mesh",
						mesh->GetName().c_str(), mesh->GetReferenceCount(), mesh->IsLoaded() ? "yes" : "no");
					ImGui::PopID();
					ImGui::PopID();
				}
			}
			ImGui::PopStyleVar();
		}

		// Clic en zona vacía: deselecciona | clic derecho: menú de la carpeta
		if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			selectedAssetPath.clear();
			selectedAssetPaths.clear();
			renamingAssetPath.clear();
		}
		if (ImGui::BeginPopupContextWindow("AssetsContentContext", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems))
		{
			if (ImGui::BeginMenu("Create"))
			{
				if (ImGui::MenuItem(ICON_FA_FOLDER "  Folder")) openNewFolderPopup = true;
				ImGui::EndMenu();
			}
			if (ImGui::MenuItem("Show in Explorer")) RevealInExplorer(assetsCurrentFolder);
			ImGui::Separator();
			if (ImGui::MenuItem("Refresh", "Ctrl+R")) QueueAssetOperation(AssetOperation::Refresh, std::string());
			ImGui::EndPopup();
		}

		// Ctrl + rueda: tamaño de los iconos
		if (ImGui::IsWindowHovered() && ImGui::GetIO().KeyCtrl && ImGui::GetIO().MouseWheel != 0.0f)
		{
			assetsIconSize = std::clamp(assetsIconSize + ImGui::GetIO().MouseWheel * 8.0f, 16.0f, 128.0f);
		}
	}
	ImGui::EndChild();
	ImGui::PopStyleVar();

	// ---------------------- Barra inferior: ruta seleccionada + tamaño de iconos ----------------------
	ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorPalette::PANEL_TOOLBAR);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 3.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 1.0f));
	ImGui::BeginChild("AssetsBottomBar", ImVec2(0.0f, bottomBarHeight), ImGuiChildFlags_AlwaysUseWindowPadding,
		ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
	ImGui::AlignTextToFramePadding();
	if (!selectedAssetPath.empty())
	{
		const AssetKind kind = GetAssetKind(MakeEntry(selectedAssetPath));
		ImGui::TextColored(KindColor(kind), "%s", KindIcon(kind));
		ImGui::SameLine();
		ImGui::TextUnformatted(selectedAssetPath.c_str());
	}
	else
	{
		ImGui::TextDisabled(" ");
	}
	ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 8.0f, ImGui::GetWindowWidth() - 120.0f));
	ImGui::SetNextItemWidth(100.0f);
	ImGui::SliderFloat("##IconSize", &assetsIconSize, 16.0f, 128.0f, "");
	ImGui::SetItemTooltip("Icon size (minimum = list view). Ctrl + wheel also works.");
	ImGui::EndChild();
	ImGui::PopStyleVar(2);
	ImGui::PopStyleColor();
}

// Clic, doble clic, arrastrar, tooltip y menú contextual de un asset (cuadrícula y lista)
void ModuleUI::HandleAssetItemInteraction(const FileSystem::DirectoryEntry& entry, UID assetUID)
{
	ResourceManager* resources = Engine::GetInstance().resources.get();
	const AssetKind kind = GetAssetKind(entry);

	// Con el izquierdo se selecciona al soltar sin arrastrar: así arrastrar una textura al Inspector no lo cambia antes
	const float dragThreshold = ImGui::GetIO().MouseDragThreshold;
	const bool leftReleasedInPlace = ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
		ImGui::GetIO().MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < dragThreshold * dragThreshold;
	assetsRowOrder.push_back(entry.path);
	const bool rightClick = ImGui::IsItemClicked(ImGuiMouseButton_Right);
	if (leftReleasedInPlace || rightClick)
	{
		const ImGuiIO& io = ImGui::GetIO();
		if (rightClick && IsAssetSelected(entry.path))
		{
			selectedAssetPath = entry.path; // el menú actúa sobre la selección que ya hay
		}
		else if (leftReleasedInPlace && io.KeyCtrl)
		{
			const auto it = std::find(selectedAssetPaths.begin(), selectedAssetPaths.end(), entry.path);
			const bool wasSelected = (it != selectedAssetPaths.end());
			if (wasSelected) selectedAssetPaths.erase(it);
			else selectedAssetPaths.push_back(entry.path);
			// El activo es el que se acaba de añadir; al quitar uno, pasa a ser el último que queda
			selectedAssetPath = selectedAssetPaths.empty() ? std::string() : (wasSelected ? selectedAssetPaths.back() : entry.path);
			assetsRangeAnchor = entry.path;
			inspectorShowsAsset = !selectedAssetPath.empty();
		}
		else if (leftReleasedInPlace && io.KeyShift && !assetsRangeAnchor.empty())
		{
			// Rango entre el ancla y este asset, en el orden en que se ven
			const auto a = std::find(previousAssetsRowOrder.begin(), previousAssetsRowOrder.end(), assetsRangeAnchor);
			const auto b = std::find(previousAssetsRowOrder.begin(), previousAssetsRowOrder.end(), entry.path);
			if (a != previousAssetsRowOrder.end() && b != previousAssetsRowOrder.end())
			{
				selectedAssetPaths.assign(std::min(a, b), std::max(a, b) + 1);
				selectedAssetPath = entry.path;
				inspectorShowsAsset = true;
			}
			else
			{
				SelectAsset(entry.path);
			}
		}
		else
		{
			SelectAsset(entry.path);
		}
		if (renamingAssetPath != entry.path) renamingAssetPath.clear();
	}
	if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
	{
		OpenAsset(entry.path, entry.isDirectory);
	}

	// Todo se puede arrastrar (a otra carpeta y, según el tipo, a otras ventanas)
	if (renamingAssetPath != entry.path && ImGui::BeginDragDropSource())
	{
		const EditorDragDrop::AssetPayload payload = EditorDragDrop::MakeAssetPayload(assetUID, entry.path);
		ImGui::SetDragDropPayload(PayloadType(kind), &payload, sizeof(payload));
		ImGui::TextColored(KindColor(kind), "%s", KindIcon(kind));
		ImGui::SameLine();
		if (IsAssetSelected(entry.path) && selectedAssetPaths.size() > 1) ImGui::Text("%zu assets", selectedAssetPaths.size());
		else ImGui::TextUnformatted(entry.name.c_str());
		ImGui::EndDragDropSource();
	}

	if (kind == AssetKind::Folder && ImGui::BeginDragDropTarget())
	{
		AcceptMoveIntoFolder(entry.path, [this](const std::string& from, const std::string& to) { QueueMoveAssets(from, FileSystem::GetParentPath(to)); });
		ImGui::EndDragDropTarget();
	}

	if (kind != AssetKind::Folder && ImGui::BeginItemTooltip())
	{
		ImGui::TextUnformatted(entry.name.c_str());
		ImGui::TextDisabled("%s | %s", KindName(kind), entry.path.c_str());
		if (const Resource* resource = resources ? resources->GetResource(assetUID) : nullptr)
		{
			ImGui::TextDisabled("UID: %llu | Refs: %u | Loaded: %s", (unsigned long long)resource->GetUID(), resource->GetReferenceCount(), resource->IsLoaded() ? "yes" : "no");
		}
		ImGui::EndTooltip();
	}

	DrawAssetContextMenu(entry);
}

void ModuleUI::DrawAssetsGridItem(const FileSystem::DirectoryEntry& entry, float tileWidth)
{
	ResourceManager* resources = Engine::GetInstance().resources.get();
	const AssetKind kind = GetAssetKind(entry);
	const bool isSelected = IsAssetSelected(entry.path);
	const bool renaming = (renamingAssetPath == entry.path);
	const UID assetUID = (resources && kind != AssetKind::Folder) ? resources->GetAssetUID(entry.path) : INVALID_UID;

	ImGui::PushID(entry.path.c_str());
	// El tile entero es un grupo: para ImGui cuenta como un elemento aunque lleve dentro la flecha o el campo de renombrar
	ImGui::BeginGroup();
	const ImVec2 pos = ImGui::GetCursorScreenPos();
	const float textHeight = ImGui::GetTextLineHeight();
	const ImVec2 tile(tileWidth, assetsIconSize + textHeight + 12.0f);

	ImGui::SetNextItemAllowOverlap();
	ImGui::InvisibleButton("##tile", tile);
	const bool hovered = ImGui::IsItemHovered();
	HandleAssetItemInteraction(entry, assetUID);

	ImDrawList* drawList = ImGui::GetWindowDrawList();
	const ImVec2 iconMin(pos.x + (tile.x - assetsIconSize) * 0.5f, pos.y + 4.0f);
	const ImVec2 iconMax(iconMin.x + assetsIconSize, iconMin.y + assetsIconSize);
	if (hovered && !isSelected) drawList->AddRectFilled(pos, ImVec2(pos.x + tile.x, pos.y + tile.y), IM_COL32(255, 255, 255, 14), 3.0f);
	if (isSelected) drawList->AddRectFilled(ImVec2(iconMin.x - 3.0f, iconMin.y - 3.0f), ImVec2(iconMax.x + 3.0f, iconMax.y + 3.0f), IM_COL32(60, 95, 140, 120), 3.0f);

	// ----- Miniatura o icono -----
	const unsigned int thumbnail = (kind == AssetKind::Texture) ? GetAssetThumbnail(assetUID) : 0;
	const ResourceTexture* texture = (kind == AssetKind::Texture) ? GetTextureResource(resources, assetUID) : nullptr;
	if (thumbnail != 0 && texture && texture->GetWidth() > 0 && texture->GetHeight() > 0)
	{
		const float aspect = static_cast<float>(texture->GetWidth()) / static_cast<float>(texture->GetHeight());
		const ImVec2 size = (aspect >= 1.0f) ? ImVec2(assetsIconSize, assetsIconSize / aspect) : ImVec2(assetsIconSize * aspect, assetsIconSize);
		const ImVec2 imgMin(iconMin.x + (assetsIconSize - size.x) * 0.5f, iconMin.y + (assetsIconSize - size.y) * 0.5f);
		// En OpenGL la fila 0 es la de abajo: se invierte la V
		drawList->AddImage((ImTextureID)(intptr_t)thumbnail, imgMin, ImVec2(imgMin.x + size.x, imgMin.y + size.y), ImVec2(0, 1), ImVec2(1, 0));
	}
	else
	{
		const char* icon = KindIcon(kind);
		const float iconSize = assetsIconSize * 0.78f;
		const ImVec2 textSize = ImGui::GetFont()->CalcTextSizeA(iconSize, FLT_MAX, 0.0f, icon);
		drawList->AddText(ImGui::GetFont(), iconSize, ImVec2(iconMin.x + (assetsIconSize - textSize.x) * 0.5f, iconMin.y + (assetsIconSize - textSize.y) * 0.5f),
			ImGui::GetColorU32(KindColor(kind)), icon);
	}

	// ----- Flecha para desplegar las mallas de un modelo -----
	if (kind == AssetKind::Model && resources && resources->GetAssetResources(entry.path).size() > 1)
	{
		const bool expanded = expandedModels.count(entry.path) > 0;
		const float arrowSize = std::max(14.0f, assetsIconSize * 0.25f);
		const ImVec2 arrowPos(pos.x + tile.x - arrowSize - 1.0f, iconMin.y + (assetsIconSize - arrowSize) * 0.5f);
		const ImVec2 cursorBackup = ImGui::GetCursorScreenPos();
		ImGui::SetCursorScreenPos(arrowPos);
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
		if (FlatButton(expanded ? ICON_FA_ANGLE_LEFT "##collapse" : ICON_FA_ANGLE_RIGHT "##expand", ImVec2(arrowSize, arrowSize)))
		{
			if (expanded) expandedModels.erase(entry.path);
			else expandedModels.insert(entry.path);
		}
		ImGui::PopStyleVar();
		IconTooltip(expanded ? "Hide meshes" : "Show meshes");
		ImGui::SetCursorScreenPos(cursorBackup);
	}

	// ----- Nombre (o campo para renombrar) -----
	const std::string displayName = entry.isDirectory ? entry.name : FileSystem::GetFileNameNoExtension(entry.name);
	const float nameY = iconMax.y + 4.0f;
	if (renaming)
	{
		const ImVec2 cursorBackup = ImGui::GetCursorScreenPos();
		ImGui::SetCursorScreenPos(ImVec2(pos.x, nameY - 2.0f));
		ImGui::SetNextItemWidth(tile.x);
		if (assetRenameFocusPending)
		{
			ImGui::SetKeyboardFocusHere();
			assetRenameFocusPending = false;
		}
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2.0f, 0.0f));
		const bool enter = ImGui::InputText("##assetRename", assetRenameBuffer, sizeof(assetRenameBuffer), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
		ImGui::PopStyleVar();
		const bool cancel = ImGui::IsItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape);
		if (enter || (ImGui::IsItemDeactivated() && !cancel)) CommitAssetRename();
		else if (cancel) renamingAssetPath.clear();
		ImGui::SetCursorScreenPos(cursorBackup);
	}
	else
	{
		const std::string name = Ellipsize(displayName, tile.x - 4.0f);
		const ImVec2 nameSize = ImGui::CalcTextSize(name.c_str());
		const ImVec2 namePos(pos.x + (tile.x - nameSize.x) * 0.5f, nameY);
		if (isSelected) drawList->AddRectFilled(ImVec2(namePos.x - 3.0f, namePos.y - 1.0f), ImVec2(namePos.x + nameSize.x + 3.0f, namePos.y + nameSize.y + 1.0f), IM_COL32(44, 93, 135, 255), 2.0f);
		drawList->AddText(namePos, ImGui::GetColorU32(ImGuiCol_Text), name.c_str());
	}

	// El grupo ocupa exactamente el tile
	ImGui::SetCursorScreenPos(pos);
	ImGui::Dummy(tile);
	ImGui::EndGroup();
	ImGui::PopID();
}

void ModuleUI::DrawAssetsListItem(const FileSystem::DirectoryEntry& entry)
{
	ResourceManager* resources = Engine::GetInstance().resources.get();
	const AssetKind kind = GetAssetKind(entry);
	const bool isSelected = IsAssetSelected(entry.path);
	const UID assetUID = (resources && kind != AssetKind::Folder) ? resources->GetAssetUID(entry.path) : INVALID_UID;

	ImGui::PushID(entry.path.c_str());
	const ImVec2 labelPos = ImGui::GetCursorScreenPos();
	ImGui::Selectable("##entry", isSelected, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_SpanAllColumns);
	HandleAssetItemInteraction(entry, assetUID);

	if (renamingAssetPath == entry.path)
	{
		const ImVec2 cursorBackup = ImGui::GetCursorScreenPos();
		ImGui::SetCursorScreenPos(ImVec2(labelPos.x + 22.0f, labelPos.y - 1.0f));
		ImGui::SetNextItemWidth(220.0f);
		if (assetRenameFocusPending)
		{
			ImGui::SetKeyboardFocusHere();
			assetRenameFocusPending = false;
		}
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2.0f, 0.0f));
		const bool enter = ImGui::InputText("##assetRename", assetRenameBuffer, sizeof(assetRenameBuffer), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
		ImGui::PopStyleVar();
		const bool cancel = ImGui::IsItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape);
		if (enter || (ImGui::IsItemDeactivated() && !cancel)) CommitAssetRename();
		else if (cancel) renamingAssetPath.clear();
		ImGui::SetCursorScreenPos(cursorBackup);
		ImGui::Dummy(ImVec2(0, 0));
	}
	else
	{
		const std::string displayName = entry.isDirectory ? entry.name : FileSystem::GetFileNameNoExtension(entry.name);
		EditorIcons::DrawIconLabel(labelPos, KindIcon(kind), KindColor(kind), displayName.c_str(), ImGui::GetStyleColorVec4(ImGuiCol_Text));
	}
	ImGui::PopID();
}

void ModuleUI::DrawAssetContextMenu(const FileSystem::DirectoryEntry& entry)
{
	if (!ImGui::BeginPopupContextItem("AssetContext")) return;

	Scene* scene = Engine::GetInstance().scene.get();
	switch (GetAssetKind(entry))
	{
	case AssetKind::Folder:
		if (ImGui::MenuItem("Open")) SetAssetsFolder(entry.path);
		break;
	case AssetKind::Model:
		if (ImGui::MenuItem("Instantiate in Scene")) OpenAsset(entry.path, false);
		if (ImGui::MenuItem("Reimport")) QueueAssetOperation(AssetOperation::Reimport, entry.path);
		break;
	case AssetKind::Texture:
		if (ImGui::MenuItem("Apply to Selected GameObject", nullptr, false, scene && scene->GetSelected())) OpenAsset(entry.path, false);
		if (ImGui::MenuItem("Reimport")) QueueAssetOperation(AssetOperation::Reimport, entry.path);
		break;
	case AssetKind::Scene:
		if (ImGui::MenuItem("Open Scene")) OpenAsset(entry.path, false);
		break;
	default:
		break;
	}

	ImGui::Separator();
	if (ImGui::MenuItem("Rename", "F2")) BeginAssetRename(entry.path);
	if (ImGui::MenuItem("Show in Explorer")) RevealInExplorer(entry.path);
	if (ImGui::MenuItem("Copy Path")) ImGui::SetClipboardText(entry.path.c_str());
	ImGui::Separator();
	if (ImGui::MenuItem("Delete", "Del"))
	{
		pendingDeletePath = entry.path;
		pendingDeleteIsFolder = entry.isDirectory;
		openDeletePopup = true;
	}
	ImGui::EndPopup();
}

void ModuleUI::DrawAssetsPopups()
{
	ImGuiViewport* mainViewport = ImGui::GetMainViewport();
	const ImVec2 mainCenter = mainViewport->GetCenter();

	// Fuera de cualquier ventana: así OpenPopup y BeginPopupModal comparten el ID
	if (openDeletePopup)
	{
		ImGui::OpenPopup("Delete Asset?");
		openDeletePopup = false;
	}
	ImGui::SetNextWindowViewport(mainViewport->ID);
	ImGui::SetNextWindowPos(mainCenter, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	if (ImGui::BeginPopupModal("Delete Asset?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
	{
		if (pendingDeletePaths.size() > 1) ImGui::Text("%zu assets seleccionados", pendingDeletePaths.size());
		else ImGui::Text("%s", pendingDeletePath.c_str());
		if (pendingDeleteIsFolder) ImGui::TextColored(EditorPalette::LEVEL_WARNING, "The folder and ALL its contents will be deleted.");
		ImGui::TextDisabled("Its .meta and Library files are deleted too. You cannot undo this action.");
		ImGui::TextDisabled("GameObjects using it will lose the mesh / show the 'missing' texture.");
		ImGui::Spacing();

		if (ImGui::Button("Delete", ImVec2(120.0f, 0.0f)))
		{
			if (pendingDeletePaths.empty()) pendingDeletePaths.push_back(pendingDeletePath);
			for (const std::string& path : pendingDeletePaths)
			{
				QueueAssetOperation(FileSystem::IsDirectory(path) ? AssetOperation::DeleteFolder : AssetOperation::Delete, path);
			}
			pendingDeletePaths.clear();
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
	}

	if (openNewFolderPopup)
	{
		ImGui::OpenPopup("New Folder");
		openNewFolderPopup = false;
		strncpy_s(newFolderName, sizeof(newFolderName), "New Folder", _TRUNCATE); // no se arrastra el nombre anterior
	}
	ImGui::SetNextWindowViewport(mainViewport->ID);
	ImGui::SetNextWindowPos(mainCenter, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	if (ImGui::BeginPopupModal("New Folder", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
	{
		ImGui::Text("Inside: %s", assetsCurrentFolder.c_str());
		if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
		const bool enterPressed = ImGui::InputText("Name", newFolderName, sizeof(newFolderName), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
		const std::string folderName = newFolderName;
		const bool validName = IsValidFileName(folderName);

		ImGui::BeginDisabled(!validName);
		if (ImGui::Button("Create", ImVec2(120.0f, 0.0f)) || (enterPressed && validName))
		{
			const std::string path = FileSystem::MakeUniquePath(FileSystem::Join(assetsCurrentFolder, folderName));
			if (FileSystem::CreateDirectories(path))
			{
				LOG("[Assets] Carpeta creada: '%s'", path.c_str());
				SelectAsset(path);
				inspectorShowsAsset = false;
			}
			InvalidateAssetsCache();
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
	}
}

// =====================================================================================
// INSPECTOR DE UN ASSET (opciones de importación, en su .meta)
// =====================================================================================
void ModuleUI::DrawAssetInspector()
{
	ResourceManager* resources = Engine::GetInstance().resources.get();
	Scene* scene = Engine::GetInstance().scene.get();
	const std::string path = selectedAssetPath;

	if (resources == nullptr || path.empty() || !FileSystem::Exists(path))
	{
		ImGui::TextDisabled("The selected asset no longer exists.");
		return;
	}

	const bool isFolder = FileSystem::IsDirectory(path);
	const AssetKind kind = GetAssetKind(MakeEntry(path));

	// Cabecera: icono grande, nombre y tipo
	ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 2.0f);
	ImGui::TextColored(KindColor(kind), "%s", KindIcon(kind));
	ImGui::PopFont();
	ImGui::SameLine();
	ImGui::BeginGroup();
	ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.1f);
	ImGui::TextUnformatted(FileSystem::GetFileName(path).c_str());
	ImGui::PopFont();
	if (isFolder) ImGui::TextDisabled("%s", KindName(kind));
	else ImGui::TextDisabled("%s Import Settings", KindName(kind));
	ImGui::EndGroup();
	ImGui::Separator();

	if (isFolder)
	{
		ImGui::TextDisabled("%s", path.c_str());
		if (ImGui::Button("Open Folder")) SetAssetsFolder(path);
		return;
	}

	// Al cambiar de asset se leen sus opciones del .meta
	if (editingSettingsPath != path)
	{
		editingSettingsPath = path;
		savedTextureSettings = TextureImportSettings();
		savedModelSettings = ModelImportSettings();
		resources->GetTextureImportSettings(path, savedTextureSettings);
		resources->GetModelImportSettings(path, savedModelSettings);
		editingTextureSettings = savedTextureSettings;
		editingModelSettings = savedModelSettings;
	}

	const UID uid = resources->GetAssetUID(path);
	const Resource* resource = resources->GetResource(uid);

	// Revert y Apply alineados a la derecha; solo activos si algo ha cambiado
	const auto applyRevertButtons = [](bool changed, bool& revert, bool& apply)
	{
		const float buttonWidth = 70.0f;
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - buttonWidth * 2.0f - ImGui::GetStyle().ItemSpacing.x);
		ImGui::BeginDisabled(!changed);
		revert = ImGui::Button("Revert", ImVec2(buttonWidth, 0));
		ImGui::SameLine();
		apply = ImGui::Button("Apply", ImVec2(buttonWidth, 0));
		ImGui::EndDisabled();
	};

	switch (ResourceManager::GetResourceTypeFromExtension(FileSystem::GetExtensionLower(path)))
	{
	// ------------------------------ TEXTURAS ------------------------------------------
	case ResourceType::Texture:
	{
		ImGui::SeparatorText("Opciones de Importado (Textura)");
		static const char* minFilters[] = {
			"GL_NEAREST (Vecino más cercano)",
			"GL_LINEAR (Bilineal)",
			"GL_LINEAR_MIPMAP_LINEAR (Trilineal)"
		};
		ImGui::Combo("Filtro Minificación", &editingTextureSettings.minFilter, minFilters, IM_ARRAYSIZE(minFilters));
		static const char* magFilters[] = {
			"GL_NEAREST (Pixelado)",
			"GL_LINEAR (Suave)"
		};
		ImGui::Combo("Filtro Magnificación", &editingTextureSettings.magFilter, magFilters, IM_ARRAYSIZE(magFilters));
		static const char* wrapModes[] = {
			"GL_REPEAT (Repetición)",
			"GL_CLAMP_TO_EDGE (Abrazar bordes)",
			"GL_MIRRORED_REPEAT (Espejado)"
		};
		ImGui::Combo("Modo Wrap (S/T)", &editingTextureSettings.wrapMode, wrapModes, IM_ARRAYSIZE(wrapModes));
		ImGui::Checkbox("Flip Horizontal (X)", &editingTextureSettings.flipX);
		ImGui::SameLine();
		ImGui::Checkbox("Flip Vertical (Y)", &editingTextureSettings.flipY);

		static const int maxSizes[] = { 256, 512, 1024, 2048, 4096, 8192 };
		static const char* maxSizeNames[] = { "256", "512", "1024", "2048", "4096", "8192" };
		int sizeIndex = 3;
		for (int i = 0; i < IM_ARRAYSIZE(maxSizes); ++i) if (maxSizes[i] == editingTextureSettings.maxSize) sizeIndex = i;
		if (ImGui::Combo("Tamaño máximo", &sizeIndex, maxSizeNames, IM_ARRAYSIZE(maxSizeNames))) editingTextureSettings.maxSize = maxSizes[sizeIndex];
		ImGui::TextDisabled("Afecta a todos los materiales que usan esta textura.");

		bool revert = false, apply = false;
		applyRevertButtons(editingTextureSettings != savedTextureSettings, revert, apply);
		if (revert) editingTextureSettings = savedTextureSettings;
		if (apply) QueueAssetOperation(AssetOperation::ApplyTextureSettings, path);

		ImGui::SeparatorText("Preview");
		if (resource)
		{
			const ResourceTexture* texture = GetTextureResource(resources, uid);
			const unsigned int glid = GetAssetThumbnail(uid);
			if (texture && glid != 0 && texture->GetWidth() > 0 && texture->GetHeight() > 0)
			{
				const float side = std::min(ImGui::GetContentRegionAvail().x, 256.0f);
				const float aspect = static_cast<float>(texture->GetWidth()) / static_cast<float>(texture->GetHeight());
				const ImVec2 size = (aspect >= 1.0f) ? ImVec2(side, side / aspect) : ImVec2(side * aspect, side);
				ImGui::Image((ImTextureID)(intptr_t)glid, size, ImVec2(0, 1), ImVec2(1, 0));
				ImGui::TextDisabled("%d x %d %s | %s", texture->GetWidth(), texture->GetHeight(), texture->GetChannels() == 4 ? "RGBA" : "RGB",
					FormatBytes(texture->GetMemoryUsage()).c_str());
			}
			ImGui::TextDisabled("UID %llu | refs %u | %s", (unsigned long long)uid, resource->GetReferenceCount(), resource->GetLibraryPath().c_str());
		}
		else
		{
			ImGui::TextColored(EditorPalette::LEVEL_ERROR, "This texture could not be imported (see the Console).");
		}

		ImGui::Spacing();
		ImGui::BeginDisabled(scene == nullptr || scene->GetSelected() == nullptr);
		if (ImGui::Button("Apply to Selected GameObject", ImVec2(-FLT_MIN, 0))) OpenAsset(path, false);
		ImGui::EndDisabled();
		if (ImGui::Button("Reimport", ImVec2(-FLT_MIN, 0))) QueueAssetOperation(AssetOperation::Reimport, path);
		break;
	}
	// ------------------------------ MODELOS -------------------------------------------
	case ResourceType::Model:
	{
		ImGui::SeparatorText("Opciones de Importado (Modelo)");
		ImGui::DragFloat("Escala Global", &editingModelSettings.globalScale, 0.01f, 0.001f, 100.0f, "%.3f");
		EditorWidgets::WrapMouseWhileDragging();
		if (editingModelSettings.globalScale <= 0.0f) editingModelSettings.globalScale = 0.001f;
		ImGui::Checkbox("Convertir unidades del FBX a metros", &editingModelSettings.convertUnits);
		static const char* upAxes[] = { "+Y arriba", "+Z arriba", "+X arriba", "-Z arriba", "-X arriba", "-Y arriba" };
		ImGui::Combo("Eje vertical", &editingModelSettings.upAxis, upAxes, IM_ARRAYSIZE(upAxes));
		ImGui::Checkbox("Espejo X", &editingModelSettings.mirrorX);
		ImGui::SameLine();
		ImGui::Checkbox("Espejo Z", &editingModelSettings.mirrorZ);
		ImGui::Checkbox("Ignorar Camaras", &editingModelSettings.ignoreCameras);
		ImGui::SameLine();
		ImGui::Checkbox("Ignorar Luces", &editingModelSettings.ignoreLights);
		ImGui::TextDisabled("Afecta a todas las instancias del modelo.\nEscala y ejes se aplican al volver a colocarlo en la escena.");

		bool revert = false, apply = false;
		applyRevertButtons(editingModelSettings != savedModelSettings, revert, apply);
		if (revert) editingModelSettings = savedModelSettings;
		if (apply) QueueAssetOperation(AssetOperation::ApplyModelSettings, path);

		if (resource)
		{
			const std::vector<UID> uids = resources->GetAssetResources(path);
			ImGui::SeparatorText("Meshes");
			for (size_t i = 1; i < uids.size(); ++i)
			{
				const Resource* mesh = resources->GetResource(uids[i]);
				if (mesh == nullptr) continue;
				ImGui::TextColored(EditorPalette::ICON_MESH, ICON_FA_DRAW_POLYGON);
				ImGui::SameLine();
				ImGui::TextUnformatted(mesh->GetName().c_str());
				ImGui::SameLine();
				ImGui::TextDisabled("refs %u %s", mesh->GetReferenceCount(), mesh->IsLoaded() ? "(loaded)" : "");
			}
			ImGui::Spacing();
			if (ImGui::Button("Instantiate in Scene", ImVec2(-FLT_MIN, 0))) OpenAsset(path, false);
		}
		else
		{
			ImGui::TextColored(EditorPalette::LEVEL_ERROR, "This model could not be imported (see the Console).");
		}
		if (ImGui::Button("Reimport", ImVec2(-FLT_MIN, 0))) QueueAssetOperation(AssetOperation::Reimport, path);
		break;
	}
	// ------------------------------ ESCENAS -------------------------------------------
	case ResourceType::Scene:
		ImGui::TextDisabled("Engine scene (.scene, JSON)");
		if (scene && ImGui::Button("Open Scene", ImVec2(-FLT_MIN, 0))) RequestLoadSceneWithGuard(path);
		break;
	default:
		ImGui::TextDisabled("File type not supported by the engine.");
		break;
	}

	ImGui::Spacing();
	ImGui::Separator();
	if (ImGui::Button(ICON_FA_TRASH_CAN "  Delete Asset...", ImVec2(-FLT_MIN, 0)))
	{
		pendingDeletePath = path;
		pendingDeleteIsFolder = false;
		openDeletePopup = true;
	}
}

// El Inspector del objeto lleva a las opciones de su asset: lo selecciona y abre su carpeta en Assets
void ModuleUI::ShowAssetInInspector(const std::string& path)
{
	if (path.empty() || !FileSystem::Exists(path)) return;
	SetAssetsFolder(FileSystem::GetParentPath(path));
	SelectAsset(path);
}

// =====================================================================================
// VENTANA RESOURCES (conteo de referencias)
// =====================================================================================
void ModuleUI::DrawResourcesPanel()
{
	#ifdef _DEBUG
		ZoneScoped;
	#endif
	if (!showResources) return;

	DockNextToConsoleFirstTime();
	if (ImGui::Begin(EditorWindows::RESOURCES, &showResources))
	{
		ResourceManager* resources = Engine::GetInstance().resources.get();
		if (resources == nullptr)
		{
			ImGui::End();
			return;
		}

		const auto& all = resources->GetAllResources();
		ImGui::Text("Registered resources: %zu", all.size());
		ImGui::SameLine();
		ImGui::TextDisabled("|  Loaded memory: %s", FormatBytes(resources->GetTotalMemoryUsage()).c_str());
		ImGui::Text("Loaded -> Textures: %zu   Meshes: %zu   Models: %zu",
			resources->GetLoadedCount(ResourceType::Texture), resources->GetLoadedCount(ResourceType::Mesh), resources->GetLoadedCount(ResourceType::Model));
		ImGui::TextDisabled("Every component using a resource adds 1 reference; at 0 references the resource is unloaded.");

		static const char* filters[] = { "All", "Textures", "Meshes", "Models" };
		ImGui::SetNextItemWidth(140.0f);
		ImGui::Combo("Type", &resourcesFilter, filters, IM_ARRAYSIZE(filters));
		ImGui::SameLine();
		ImGui::Checkbox("Only loaded", &resourcesOnlyLoaded);

		std::vector<const Resource*> list;
		list.reserve(all.size());
		for (const auto& entry : all)
		{
			const Resource* resource = entry.second.get();
			if (resourcesFilter == 1 && resource->GetType() != ResourceType::Texture) continue;
			if (resourcesFilter == 2 && resource->GetType() != ResourceType::Mesh) continue;
			if (resourcesFilter == 3 && resource->GetType() != ResourceType::Model) continue;
			if (resourcesOnlyLoaded && !resource->IsLoaded()) continue;
			list.push_back(resource);
		}
		std::sort(list.begin(), list.end(), [](const Resource* a, const Resource* b)
			{
				if (a->GetType() != b->GetType()) return a->GetType() < b->GetType();
				if (a->GetName() != b->GetName()) return FileSystem::LessCaseInsensitive(a->GetName(), b->GetName());
				return a->GetUID() < b->GetUID();
			});

		const ImGuiTableFlags flags = ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
			ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp;
		if (ImGui::BeginTable("ResourcesTable", 7, flags, ImVec2(0.0f, 0.0f)))
		{
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 2.0f);
			ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch, 0.7f);
			ImGui::TableSetupColumn("Refs", ImGuiTableColumnFlags_WidthStretch, 0.5f);
			ImGui::TableSetupColumn("Loaded", ImGuiTableColumnFlags_WidthStretch, 0.6f);
			ImGui::TableSetupColumn("Memory", ImGuiTableColumnFlags_WidthStretch, 0.8f);
			ImGui::TableSetupColumn("UID", ImGuiTableColumnFlags_WidthStretch, 1.3f);
			ImGui::TableSetupColumn("Asset", ImGuiTableColumnFlags_WidthStretch, 2.0f);
			ImGui::TableHeadersRow();

			// Solo se dibujan las filas visibles
			ImGuiListClipper clipper;
			clipper.Begin(static_cast<int>(list.size()));
			while (clipper.Step())
			{
				for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
				{
					const Resource* resource = list[row];
					ImGui::TableNextRow();
					ImGui::TableSetColumnIndex(0);
					ImGui::TextUnformatted(resource->GetName().c_str());
					ImGui::TableSetColumnIndex(1);
					ImGui::TextUnformatted(resource->GetTypeName());
					ImGui::TableSetColumnIndex(2);
					if (resource->GetReferenceCount() > 0) ImGui::TextColored(EditorPalette::STATE_PLAY, "%u", resource->GetReferenceCount());
					else ImGui::TextDisabled("0");
					ImGui::TableSetColumnIndex(3);
					if (resource->IsLoaded()) ImGui::TextColored(EditorPalette::STATE_PLAY, "Yes");
					else ImGui::TextDisabled("No");
					ImGui::TableSetColumnIndex(4);
					if (resource->IsLoaded()) ImGui::TextUnformatted(FormatBytes(resource->GetMemoryUsage()).c_str());
					else ImGui::TextDisabled("-");
					ImGui::TableSetColumnIndex(5);
					ImGui::Text("%llu", (unsigned long long)resource->GetUID());
					ImGui::TableSetColumnIndex(6);
					if (resource->IsBuiltIn()) ImGui::TextDisabled("(built-in)");
					else ImGui::TextUnformatted(resource->GetAssetPath().empty() ? "(deleted)" : resource->GetAssetPath().c_str());
				}
			}
			ImGui::EndTable();
		}
	}
	ImGui::End();
}
