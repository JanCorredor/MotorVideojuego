#pragma once

#include "../Module.h"
#include "../Scene/GameObjects/Components/Component.h"
#include "UndoSystem.h"
#include "../FileSystem/FileSystem.h"
#include "../ResourceManagement/Resource.h"
#include "../ResourceManagement/ImportSettings.h"
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <memory>

class GameObject;
class CameraComponent;
struct ImVec2;
class MeshComponent;
class MaterialComponent;

// Editor. ModuleUI.cpp: arranque, layout, atajos, menú, About y escenas; cada ventana en su Editor*.cpp
class ModuleUI : public Module
{
public:
	ModuleUI();
	virtual ~ModuleUI();

	bool Awake() override;
	bool Start() override;
	bool PreUpdate() override;
	bool Update(float dt) override;
	bool PostUpdate() override;
	bool CleanUp() override;

	void ResetLayout() { resetLayout = true; }

	// Transiciones de escena protegidas: si hay cambios sin guardar (*), pregunta antes de descartar
	void RequestNewSceneWithGuard();
	void RequestOpenLoadSceneModal();
	void RequestLoadSceneWithGuard(const std::string& scenePath);
	void RequestExitWithGuard();
	bool IsExitConfirmed() const { return exitConfirmed; }

private:
	void RenderUI();
	bool DrawMainMenuBar();
	void DrawToolbar();
	void DrawScenePanel();
	// Herramientas de la vista Scene (Q W E R Y) y gizmo de ImGuizmo sobre la selección
	enum class Tool { View, Move, Rotate, Scale, Transform };
	enum class GizmoSpace { Local, World };
	enum class PivotMode { Pivot, Center };
	void DrawSceneToolbar(CameraComponent* camera);
	void DrawToolsOverlay(const ImVec2& imagePos);
	void DrawOrientationGizmo(const ImVec2& imagePos, const ImVec2& imageSize, CameraComponent* camera);
	void DrawSceneIcons(const ImVec2& imagePos, const ImVec2& imageSize, CameraComponent* camera);
	void DrawSceneOverlays(const ImVec2& imagePos, const ImVec2& imageSize, CameraComponent* camera);
	void HandleSceneSelection(const ImVec2& imagePos, const ImVec2& imageSize, CameraComponent* camera, bool imageHovered);
	bool WorldToScreen(const glm::vec3& world, const glm::mat4& viewProjection, const ImVec2& imagePos, const ImVec2& imageSize, ImVec2& out) const;
	void DrawTransformGizmo(const ImVec2& imagePos, const ImVec2& imageSize, CameraComponent* camera);
	void HandleSceneAssetDrop(const ImVec2& imagePos, const ImVec2& imageSize, CameraComponent* camera); // assets soltados en la imagen
	void HandleToolShortcuts();
	void DrawGamePanel();
	void DrawHierarchyPanel();
	bool DrawHierarchyNode(GameObject* node, GameObject* selected, bool hasChildren, bool isOpen, int depth);
	// Clic en una fila: normal = solo ese, Ctrl = alterna, Shift = rango desde el último clic
	void HierarchyRowClicked(GameObject* node);
	void DrawCreateMenuItems(GameObject* parent); // Create Empty, Camera y primitivas (con Undo)
	void BeginRename(GameObject* object);
	void CommitRename();
	std::vector<GameObject*> DraggedHierarchyObjects(GameObject* dropped, bool sortRows) const;
	void HandleHierarchyKeyboard();
	void DrawInspectorPanel();
	void DrawTransformInspector(GameObject* selectedGameObject);
	void DrawMeshInspector(const std::vector<MeshComponent*>& meshesToInspect);       // mallas de todo el subárbol
	void DrawMaterialInspector(const std::vector<MaterialComponent*>& materialsToInspect);
	void DrawCameraInspector(GameObject* selectedGameObject);
	void DrawAddComponentButton(GameObject* selectedGameObject);
	void DrawConsolePanel();
	void DrawConfigurationPanel();
	void DrawAboutPanel();
	void DrawDepthBufferPanel();
	void DrawSceneFileModals();
	void TriggerSaveScene();
	void TriggerSaveSceneAs();
	// Escena sustituida (cargar, nueva, Stop) o entrada en Play: el historial de Undo ya no sirve
	void TrackSceneChanges();
	// La selección se coloca en la vista (posición y orientación), se mueve al pivote, o la vista mira como el objeto
	void AlignWithView();
	void MoveToView();
	void AlignViewToSelected();
	CameraComponent* GetEditorCamera() const;
	// Undo de un widget del Inspector que edita la escena mientras se usa (arrastrar, escribir)
	void InspectorUndoGuard(const char* name);

	// ----------------- Assets (EditorAssets.cpp) -----------------
	void DrawAssetsPanel();
	void DrawAssetsToolbar();
	void DrawAssetsFolderTree(const std::string& folder);
	void DrawAssetsContent();
	void DrawAssetsGridItem(const FileSystem::DirectoryEntry& entry, float tileWidth);
	void DrawAssetsListItem(const FileSystem::DirectoryEntry& entry);
	void HandleAssetItemInteraction(const FileSystem::DirectoryEntry& entry, UID assetUID);
	void DrawAssetContextMenu(const FileSystem::DirectoryEntry& entry);
	void DrawAssetsPopups();
	void OpenAsset(const std::string& path, bool isDirectory); // doble clic: entra, instancia, aplica o carga
	void SelectAsset(const std::string& path);
	void SetAssetsFolder(const std::string& folder);
	static void RevealInExplorer(const std::string& projectPath);
	unsigned int GetAssetThumbnail(UID textureUID);   // id de OpenGL (0 si no hay miniatura)
	void ReleaseThumbnails();
	void BeginAssetRename(const std::string& path);
	void CommitAssetRename();
	const std::vector<FileSystem::DirectoryEntry>& GetCachedDirectory(const std::string& folder);
	const std::vector<FileSystem::DirectoryEntry>& GetAssetsSearchResults();
	void InvalidateAssetsCache() { assetsCacheInvalid = true; }
	void DrawAssetInspector();                         // el Inspector cuando hay un asset seleccionado
	void ShowAssetInInspector(const std::string& path); // lo selecciona y abre su carpeta en Assets
	void DrawResourcesPanel();                         // recursos registrados y su conteo de referencias

	// Lo que toca ficheros se hace al principio del frame siguiente, fuera de los bucles de dibujo
	enum class AssetOperation { Delete, DeleteFolder, Reimport, ApplyTextureSettings, ApplyModelSettings, Refresh, Rename };
	struct PendingAssetOperation
	{
		AssetOperation operation = AssetOperation::Refresh;
		std::string path;
		std::string newPath;
		TextureImportSettings textureSettings;
		ModelImportSettings modelSettings;
	};
	void QueueAssetOperation(AssetOperation operation, const std::string& path, const std::string& newPath = std::string());
	void QueueMoveAssets(const std::string& draggedPath, const std::string& folder);
	bool IsAssetSelected(const std::string& path) const;
	void ProcessPendingAssetOperations();

	bool resetLayout = false;

	UndoSystem undo;
	uint64_t lastSceneLoadVersion = 0;

	// Vista Scene: herramienta y gizmo
	Tool currentTool = Tool::Move;
	GizmoSpace gizmoSpace = GizmoSpace::World;      // X alterna Local / Global
	PivotMode pivotMode = PivotMode::Pivot;         // Z alterna Pivot / Center
	float snapMove = 0.25f;                         // pasos con Ctrl pulsado
	float snapRotate = 15.0f;
	float snapScale = 0.1f;
	bool gizmoHovered = false;
	bool gizmoInUse = false;
	bool gizmoWasInUse = false;
	float gizmoWrapX = 0.0f, gizmoWrapY = 0.0f; // salto acumulado del cursor al envolver la vista con el gizmo
	std::vector<std::pair<uint64_t, glm::mat4>> gizmoStartWorld; // matrices de mundo al empezar a arrastrar
	glm::mat4 gizmoStartMatrix = glm::mat4(1.0f);
	glm::mat4 gizmoMatrix = glm::mat4(1.0f);
	bool sceneShowStats = false;
	float sceneStatsX = 0.0f, sceneStatsY = 0.0f; // sitio de las estadísticas sobre la imagen
	bool sceneStatsPlaced = false;                // false: arriba a la derecha

	// Hierarchy: buscador, renombrar en la fila y teclado
	char hierarchySearch[128] = "";
	uint64_t renamingUID = 0;
	char renameBuffer[128] = "";
	bool renameFocusPending = false;
	bool hierarchyFocused = false;
	std::unordered_map<uint64_t, bool> pendingOpenState; // abrir / cerrar con las flechas
	std::unordered_set<uint64_t> openHierarchyNodes;      // nodos desplegados (fuente de verdad del árbol)
	// Rectángulo de selección: clic en la imagen pendiente de saber si es clic o arrastre
	bool marqueePending = false;
	bool marqueeActive = false;
	float marqueeStartX = 0.0f;
	float marqueeStartY = 0.0f;
	bool marqueeAdditive = false;
	std::vector<uint64_t> marqueeBaseSelection;
	std::string layoutIniPath; // ImGui guarda un puntero: debe vivir mientras exista el contexto

	// Estado de modales de serialización de escena (Save As / Load / Unsaved Changes)
	enum class PendingSceneAction { None, NewScene, OpenLoadModal, LoadPath, ExitApp };
	void ExecutePendingSceneAction();
	void ClearPendingSceneAction();

	bool openSaveSceneAsPopup = false;
	bool openLoadScenePopup = false;
	bool openUnsavedChangesPopup = false;
	PendingSceneAction pendingSceneAction = PendingSceneAction::None;
	std::string pendingActionScenePath;
	bool executePendingAfterSaveAs = false;
	bool exitConfirmed = false;
	char saveSceneFileNameBuffer[256] = "";
	char loadSceneFilePathBuffer[512] = "";
	std::string pendingOverwriteScenePath;

	// Estado de sincronización de selección para desplegar automáticamente padres en Hierarchy
	uint64_t lastHierarchySelectionRevision = 0;
	bool expandToSelectedInHierarchy = false;
	bool scrollToSelectedInHierarchy = false;

	// Selección por rangos: filas visibles por UID (no punteros: entre frames se pueden borrar objetos)
	std::vector<uint64_t> hierarchyRows;
	std::vector<uint64_t> previousHierarchyRows;
	// Filas visibles aplanadas (para el clipper) y su pila de recorrido: se reutilizan entre frames
	struct HierarchyFlatRow { GameObject* node; int depth; bool hasChildren; bool open; };
	std::vector<HierarchyFlatRow> hierarchyFlat;
	std::vector<std::pair<GameObject*, int>> hierarchyStack;
	mutable std::unordered_map<uint64_t, size_t> hierarchyRowIndex; // UID -> fila de previousHierarchyRows
	mutable int hierarchyRowIndexFrame = -1;
	size_t hierarchyPruneThreshold = 256; // tamaño de openHierarchyNodes a partir del cual se purga
	uint64_t hierarchyRangeAnchorUID = 0;
	uint64_t pendingHierarchyClickUID = 0; // clic sobre una fila de una selección múltiple: se decide al soltar

	// Visibilidad de ventanas del Editor
	bool showScene = true;
	bool showGame = true;
	bool showHierarchy = true;
	bool showInspector = true;
	bool showConsole = true;
	bool showConfiguration = true;
	bool showAssets = true;
	bool showResources = true;
	bool showAbout = false;

	// Ventana Assets
	bool assetsFocused = false;
	std::string assetsCurrentFolder = FileSystem::ASSETS_DIR;
	std::string selectedAssetPath;                 // el activo (el que muestra el Inspector)
	std::vector<std::string> selectedAssetPaths;   // todos los seleccionados (Ctrl / Shift)
	std::string assetsRangeAnchor;                 // último clic sin Shift
	std::vector<std::string> assetsRowOrder, previousAssetsRowOrder; // orden en que se ven (para Shift)
	std::unordered_map<std::string, std::vector<FileSystem::DirectoryEntry>> assetsDirectoryCache;
	uint64_t assetsCacheTime = 0;
	bool assetsCacheInvalid = true;
	std::vector<PendingAssetOperation> pendingAssetOperations;
	std::vector<std::string> pendingDeletePaths; // con varios seleccionados
	std::string pendingDeletePath;     // asset o carpeta pendiente de confirmar su borrado
	bool pendingDeleteIsFolder = false;
	bool openDeletePopup = false;
	bool openNewFolderPopup = false;
	char newFolderName[128] = "New Folder";
	float assetsIconSize = 64.0f;      // tamaño de las miniaturas (el mínimo pasa a vista de lista)
	char assetsSearch[128] = "";
	int assetsFavorite = -1;           // -1 carpeta | 0 modelos | 1 texturas | 2 escenas
	std::string renamingAssetPath;
	char assetRenameBuffer[128] = "";
	bool assetRenameFocusPending = false;
	std::unordered_set<std::string> expandedModels; // modelos con las mallas desplegadas
	std::unordered_set<UID> thumbnailRefs;          // texturas pedidas para las miniaturas
	int resourcesFilter = 0;                        // Resources: 0 todos, 1 texturas, 2 mallas, 3 modelos
	bool resourcesOnlyLoaded = false;
	// Inspector del asset: lo que se edita y lo que hay en el .meta (Apply/Revert)
	bool inspectorShowsAsset = false;
	uint64_t inspectorSelectionRevision = 0;
	bool scaleLinked = false; // escala proporcional del Transform en el Inspector
	char inspectorNameBuffer[128] = ""; // nombre del objeto mientras se edita en el Inspector
	bool inspectorNameEditing = false;
	std::string editingSettingsPath;
	TextureImportSettings editingTextureSettings;
	ModelImportSettings editingModelSettings;
	TextureImportSettings savedTextureSettings;
	ModelImportSettings savedModelSettings;

	// Foco para atajos de teclado (Supr / Delete)
	bool sceneOrHierarchyFocused = false;

	// Estado del panel Console
	struct ConsoleDisplayItem
	{
		int logIndex = -1;
		int collapsedCount = 1;
	};
	std::vector<ConsoleDisplayItem> consoleViewCache;
	uint64_t lastConsoleRevision = UINT64_MAX;
	bool consoleFilterDirty = true;
	bool scrollToBottom = false;

	bool showInfo = true;
	bool showWarnings = true;
	bool showErrors = true;
	bool collapseLogs = false;
	bool autoScroll = true;
	char consoleFilter[128] = "";
	int selectedLogIndex = -1;

	// Estado del panel Configuration
	char windowTitleBuffer[128] = "Motor Videojuego";

	// Portapapeles para copiar y pegar componentes en el Editor
	std::unique_ptr<Component> copiedComponent;
};
