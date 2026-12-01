#pragma once

#include "../Module.h"
#include "../Scene/GameObjects/Components/Component.h"
#include "UndoSystem.h"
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
	void HandleToolShortcuts();
	void DrawGamePanel();
	void DrawHierarchyPanel();
	bool DrawHierarchyNode(GameObject* node, GameObject* selected, bool hasChildren);
	// Clic en una fila: normal = solo ese, Ctrl = alterna, Shift = rango desde el último clic
	void HierarchyRowClicked(GameObject* node);
	void DrawCreateMenuItems(GameObject* parent); // Create Empty, Camera y primitivas (con Undo)
	void BeginRename(GameObject* object);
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
	void InspectorTransformGuard(GameObject* object, const char* name); // igual, con entrada de Transform

	bool resetLayout = false;

	UndoSystem undo;
	uint64_t lastSceneLoadVersion = 0;
	bool wasStopped = true;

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
	std::vector<std::pair<uint64_t, glm::mat4>> gizmoStartWorld; // matrices de mundo al empezar a arrastrar
	glm::mat4 gizmoStartMatrix = glm::mat4(1.0f);
	glm::mat4 gizmoMatrix = glm::mat4(1.0f);
	bool sceneShowStats = false;

	// Hierarchy: buscador, renombrar en la fila y teclado
	char hierarchySearch[128] = "";
	uint64_t renamingUID = 0;
	char renameBuffer[128] = "";
	bool renameFocusPending = false;
	bool hierarchyFocused = false;
	std::unordered_map<uint64_t, bool> pendingOpenState; // abrir / cerrar con las flechas
	std::unordered_set<uint64_t> openHierarchyNodes;      // nodos desplegados el último frame
	// Rectángulo de selección: clic en la imagen pendiente de saber si es clic o arrastre
	bool marqueePending = false;
	bool marqueeActive = false;
	float marqueeStartX = 0.0f;
	float marqueeStartY = 0.0f;
	bool marqueeAdditive = false;
	std::vector<uint64_t> marqueeBaseSelection;
	std::string layoutIniPath; // ImGui guarda un puntero: debe vivir mientras exista el contexto

	// Estado de modales de serialización de escena (Save As / Load)
	bool openSaveSceneAsPopup = false;
	bool openLoadScenePopup = false;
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
	uint64_t hierarchyRangeAnchorUID = 0;

	// Visibilidad de ventanas del Editor
	bool showScene = true;
	bool showGame = true;
	bool showHierarchy = true;
	bool showInspector = true;
	bool showConsole = true;
	bool showConfiguration = true;
	bool showAbout = false;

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
