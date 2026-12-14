#include "ModuleUI.h"
#include "EditorTheme.h"
#include "EditorIcons.h"
#include "EditorWidgets.h"
#include "BrandLogo.h"
#include "Version.h"
#include "../Engine.h"
#include "../Window/Window.h"
#include "../Input/Input.h"

#include "../Render/Render.h"
#include "../Render/Primitives/GeometryGenerator.h"

#include "../Scene/Scene.h"
#include "../Scene/GameObjects/GameObject.h"
#include "../Scene/GameObjects/Components/TransformComponent.h"
#include "../Scene/GameObjects/Components/CameraComponent.h"
#include "../ResourceManagement/ResourceManager.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_opengl3.h>
#include <ImGuizmo.h>
#include <imnodes.h>

#include <SDL3/SDL.h>

#include "../../Utils/Log.h"
#include "../FileSystem/FileSystem.h"
#include <string>

#include <cmath>
#include <algorithm>

#include <glm/gtc/matrix_transform.hpp>
#include <filesystem>

#ifdef _DEBUG
	#include <tracy/Tracy.hpp>
#endif

using EditorWidgets::IconTooltip;
using EditorWidgets::ToggleButton;

namespace
{
	constexpr const char* REPO_URL_DOCS     = "https://github.com/JanCorredor/MotorVideojuego";
	constexpr const char* REPO_URL_ISSUES   = "https://github.com/JanCorredor/MotorVideojuego/issues";
	constexpr const char* REPO_URL_RELEASES = "https://github.com/JanCorredor/MotorVideojuego/releases";

	void OpenWebURL(const char* url)
	{
		if (!SDL_OpenURL(url))
		{
			LOG_ERROR("[UI] No se pudo abrir la URL '%s': %s", url, SDL_GetError());
		}
		else
		{
			LOG("[UI] Abriendo navegador en: %s", url);
		}
	}

	std::string ResolveProjectRootDirectory()
	{
		std::error_code ec;
		std::filesystem::path assetsPath(FileSystem::ToDiskPath(FileSystem::ASSETS_DIR));
		std::filesystem::path absAssets = std::filesystem::weakly_canonical(assetsPath, ec);
		if (!ec && absAssets.has_parent_path())
		{
			return absAssets.parent_path().string();
		}
		std::filesystem::path cwd = std::filesystem::current_path(ec);
		return cwd.string();
	}

	void OpenFolderInFileExplorer(const std::string& folderPath)
	{
		std::error_code ec;
		std::filesystem::path absPath = std::filesystem::weakly_canonical(folderPath, ec);
		std::string target = (!ec && !absPath.empty()) ? absPath.string() : folderPath;

		if (!SDL_OpenURL(target.c_str()))
		{
			LOG_ERROR("[UI] No se pudo abrir el explorador de archivos en '%s': %s", target.c_str(), SDL_GetError());
		}
		else
		{
			LOG("[UI] Abriendo explorador de archivos en: %s", target.c_str());
		}
	}
}

ModuleUI::ModuleUI() : Module()
{
	name = "UI";
}

ModuleUI::~ModuleUI()
{
}

bool ModuleUI::Awake()
{
	return true;
}

bool ModuleUI::Start()
{
	// Setup Dear ImGui context
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImNodes::CreateContext();
	ImGuiIO& io = ImGui::GetIO(); (void)io;
	// Sin navegación por teclado de ImGui: las flechas son de la Hierarchy (Tab entre campos sigue funcionando)
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;      // Enable Gamepad Controls
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;         // Enable Docking
	io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;       // Enable Multi-Viewport / Platform Windows
	// Las ventanas solo se mueven por su barra: arrastrar dentro de Scene es del gizmo y de la cámara
	io.ConfigWindowsMoveFromTitleBarOnly = true;

	// Layout de las ventanas por usuario y fuera del repo (io.IniFilename apunta a este string)
	FileSystem::CreateDirectories(FileSystem::EDITOR_STATE_DIR);
	layoutIniPath = FileSystem::ToDiskPath(FileSystem::Join(FileSystem::EDITOR_STATE_DIR, "layout.ini"));
	io.IniFilename = layoutIniPath.c_str();

	EditorTheme::LoadFonts();
	EditorTheme::ApplyUnityDark();

	// Setup Platform/Renderer backends
	ImGui_ImplSDL3_InitForOpenGL(Engine::GetInstance().window->GetWindow(), Engine::GetInstance().window->GetGLContext());
	ImGui_ImplOpenGL3_Init("#version 130");

	LOG("[ImGui] Inicializando Dear ImGui versión: %s", IMGUI_VERSION);
	LOG("[ImGui] Backends inicializados: SDL3 + OpenGL3 (#version 130), Docking habilitado");

	const std::string& initTitle = Engine::GetInstance().window->GetTitle();
	strncpy_s(windowTitleBuffer, sizeof(windowTitleBuffer), initTitle.c_str(), _TRUNCATE);

	return true;
}

bool ModuleUI::PreUpdate()
{
#ifdef _DEBUG
	ZoneScoped;
#endif
	SDL_Window* sdlWindow = Engine::GetInstance().window->GetWindow();
	bool relativeMouse = (sdlWindow != nullptr) && SDL_GetWindowRelativeMouseMode(sdlWindow);

	ImGuiIO& io = ImGui::GetIO();

	if (relativeMouse)
	{
		io.ConfigFlags |= ImGuiConfigFlags_NoMouse;

	}
	else
	{
		io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
	}

	// Tinte del modo Play (también en pausa), antes de empezar el frame
	EditorTheme::SetPlayModeTint(!Engine::GetInstance().IsStopped());

	ImGui_ImplOpenGL3_NewFrame();
	ImGui_ImplSDL3_NewFrame();
	ImGui::NewFrame();
	ImGuizmo::BeginFrame();

	return true;
}

bool ModuleUI::Update(float dt)
{
#ifdef _DEBUG
	ZoneScoped;
#endif
	(void)dt;
	// Operaciones sobre assets pedidas el frame anterior (borrar, renombrar, reimportar...)
	ProcessPendingAssetOperations();
	TrackSceneChanges();
	bool ret = DrawMainMenuBar();
	DrawToolbar(); // antes del DockSpace: le quita su alto al área de trabajo

	// DockSpace sobre todo el viewport principal (sin la X de cada grupo: las ventanas se cierran desde View)
	ImGuiViewport* mainViewport = ImGui::GetMainViewport();
	ImGuiID dockspace_id = ImGui::DockSpaceOverViewport(ImGui::GetID("EditorDockSpace"), mainViewport, ImGuiDockNodeFlags_NoCloseButton);

	// Disposición inicial fija mediante DockBuilder (se ejecuta la primera vez o al resetear)
	static bool layoutInitialized = false;
	if (!layoutInitialized || resetLayout)
	{
		ImGuiDockNode* node = ImGui::DockBuilderGetNode(dockspace_id);
		if (resetLayout || node == nullptr || node->ChildNodes[0] == nullptr)
		{
			ImGui::DockBuilderRemoveNode(dockspace_id);
			ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
			ImGui::DockBuilderSetNodeSize(dockspace_id, mainViewport->WorkSize);

			// Inspector a la derecha a toda altura; abajo Resources, Console y Assets; Hierarchy a la izquierda; Scene y Game en pestañas
			ImGuiID dock_main_id = dockspace_id;
			ImGuiID dock_right = ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Right, 0.24f, nullptr, &dock_main_id);
			ImGuiID dock_down = ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Down, 0.34f, nullptr, &dock_main_id);
			ImGuiID dock_left = ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Left, 0.24f, nullptr, &dock_main_id);

			// En cada grupo queda activa la última ventana acoplada (Scene, Assets e Inspector)
			ImGui::DockBuilderDockWindow(EditorWindows::HIERARCHY, dock_left);
			ImGui::DockBuilderDockWindow(EditorWindows::GAME, dock_main_id);
			ImGui::DockBuilderDockWindow(EditorWindows::SCENE, dock_main_id);
			ImGui::DockBuilderDockWindow(EditorWindows::RESOURCES, dock_down);
			ImGui::DockBuilderDockWindow(EditorWindows::CONSOLE, dock_down);
			ImGui::DockBuilderDockWindow(EditorWindows::ASSETS, dock_down);
			ImGui::DockBuilderDockWindow(EditorWindows::CONFIGURATION, dock_right);
			ImGui::DockBuilderDockWindow(EditorWindows::INSPECTOR, dock_right);

			ImGui::DockBuilderFinish(dockspace_id);
			showScene = showGame = showHierarchy = showInspector = showConsole = showConfiguration = showAssets = showResources = true;
		}
		layoutInitialized = true;
		resetLayout = false;
	}

	sceneOrHierarchyFocused = false;
	hierarchyFocused = false;

	DrawScenePanel();
	DrawGamePanel();
	DrawHierarchyPanel();
	DrawInspectorPanel();
	DrawConfigurationPanel();
	DrawConsolePanel();
	DrawAssetsPanel();
	DrawResourcesPanel();
	DrawDepthBufferPanel();
	DrawAboutPanel();
	DrawSceneFileModals();
	DrawAssetsPopups();

	// Atajos de teclado globales para Escena (Ctrl+N, Ctrl+S, Ctrl+Shift+S, Ctrl+O) y Play (Ctrl+P, Ctrl+Shift+P, Ctrl+Alt+P)
	if (!ImGui::GetIO().WantTextInput && ImGui::GetIO().KeyCtrl)
	{
		Scene* scene = Engine::GetInstance().scene.get();
		if (ImGui::IsKeyPressed(ImGuiKey_S, false))
		{
			if (ImGui::GetIO().KeyShift)
			{
				TriggerSaveSceneAs();
			}
			else
			{
				TriggerSaveScene();
			}
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_Z, false))
		{
			if (ImGui::GetIO().KeyShift) undo.Redo();
			else undo.Undo();
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_F, false) && ImGui::GetIO().KeyShift)
		{
			AlignWithView();
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_F, false) && ImGui::GetIO().KeyAlt)
		{
			MoveToView();
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_Y, false))
		{
			undo.Redo();
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_O, false))
		{
			RequestOpenLoadSceneModal();
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_R, false))
		{
			QueueAssetOperation(AssetOperation::Refresh, std::string());
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_N, false))
		{
			RequestNewSceneWithGuard();
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_P, false))
		{
			Engine& eng = Engine::GetInstance();
			if (ImGui::GetIO().KeyAlt)
			{
				eng.Step();
			}
			else if (ImGui::GetIO().KeyShift)
			{
				if (eng.IsPaused()) eng.Play();
				else eng.Pause();
			}
			else if (eng.IsStopped())
			{
				eng.Play();
			}
			else
			{
				eng.Stop();
			}
		}
	}

	HandleToolShortcuts();

	// Atajo de teclado: Ctrl+D para duplicar la selección si Scene o Hierarchy tienen el foco
	if (sceneOrHierarchyFocused && !ImGui::GetIO().WantTextInput && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false))
	{
		Scene* scene = Engine::GetInstance().scene.get();
		if (scene && scene->HasSelection())
		{
			undo.RecordSnapshot("Duplicar");
			scene->DuplicateSelection();
		}
	}

	// Atajo de teclado: Supr (Delete) para eliminar la selección si Scene o Hierarchy tienen el foco
	if (sceneOrHierarchyFocused && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete))
	{
		Scene* scene = Engine::GetInstance().scene.get();
		if (scene && scene->HasSelection())
		{
			undo.RecordSnapshot("Borrar");
			scene->DestroySelection();
		}
	}

	return ret && !exitConfirmed;
}

bool ModuleUI::DrawMainMenuBar()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	bool continueRunning = true;

	if (ImGui::BeginMainMenuBar())
	{
		if (ImGui::BeginMenu("File"))
		{
			Scene* scene = Engine::GetInstance().scene.get();

			if (ImGui::MenuItem("New Scene", "Ctrl+N"))
			{
				RequestNewSceneWithGuard();
			}

			ImGui::Separator();

			if (ImGui::MenuItem("Save Scene", "Ctrl+S"))
			{
				TriggerSaveScene();
			}
			if (ImGui::IsItemHovered() && scene)
			{
				if (scene->HasSavedScenePath())
				{
					ImGui::SetTooltip("Guardar cambios en: %s", scene->GetCurrentScenePath().c_str());
				}
				else
				{
					ImGui::SetTooltip("Escena aún sin guardar: se pedirá un nombre de archivo");
				}
			}

			if (ImGui::MenuItem("Save Scene As...", "Ctrl+Shift+S"))
			{
				TriggerSaveSceneAs();
			}

			if (ImGui::MenuItem("Load Scene...", "Ctrl+O"))
			{
				RequestOpenLoadSceneModal();
			}

			if (ImGui::BeginMenu("Load Saved Scene"))
			{
				std::vector<std::string> savedScenes = FileSystem::ListSavedSceneFiles();
				if (savedScenes.empty())
				{
					ImGui::TextDisabled("No hay escenas guardadas en Assets/Scenes");
				}
				else
				{
					for (size_t i = 0; i < savedScenes.size(); ++i)
					{
						std::filesystem::path sp(savedScenes[i]);
						std::string label = sp.filename().string();
						bool isCurrent = (scene && scene->GetCurrentScenePath() == savedScenes[i]);
						if (ImGui::MenuItem(label.c_str(), nullptr, isCurrent))
						{
							RequestLoadSceneWithGuard(savedScenes[i]);
						}
					}
				}
				ImGui::EndMenu();
			}

			ImGui::Separator();

			if (ImGui::MenuItem("Open Project in Explorer"))
			{
				OpenFolderInFileExplorer(ResolveProjectRootDirectory());
			}
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("Abrir la carpeta raíz del proyecto en el Explorador de Archivos");
			}

			ImGui::Separator();

			if (ImGui::MenuItem("Exit", "Alt+F4"))
			{
				LOG("[UI] Solicitud de salida desde el menú File -> Exit");
				RequestExitWithGuard();
			}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Edit"))
		{
			const std::string undoLabel = undo.CanUndo() ? "Undo " + undo.GetUndoName() : std::string("Undo");
			if (ImGui::MenuItem(undoLabel.c_str(), "Ctrl+Z", false, undo.CanUndo())) undo.Undo();
			const std::string redoLabel = undo.CanRedo() ? "Redo " + undo.GetRedoName() : std::string("Redo");
			if (ImGui::MenuItem(redoLabel.c_str(), "Ctrl+Y", false, undo.CanRedo())) undo.Redo();
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("View"))
		{
			ImGui::MenuItem("Scene", nullptr, &showScene);
			ImGui::MenuItem("Game", nullptr, &showGame);
			ImGui::MenuItem("Hierarchy", nullptr, &showHierarchy);
			ImGui::MenuItem("Inspector", nullptr, &showInspector);
			ImGui::MenuItem("Console", nullptr, &showConsole);
			ImGui::MenuItem("Assets", nullptr, &showAssets);
			ImGui::MenuItem("Resources", nullptr, &showResources);
			ImGui::MenuItem("Configuration", nullptr, &showConfiguration);
			ImGui::Separator();

			Render* render = Engine::GetInstance().render.get();
			if (render)
			{
				RenderSettings rs = render->GetSettings();
				bool showDepth = rs.showDepthBuffer;
				if (ImGui::MenuItem("Z-Buffer (Depth)", nullptr, &showDepth))
				{
					rs.showDepthBuffer = showDepth;
					render->SetSettings(rs);
				}
			}

			ImGui::Separator();
			if (ImGui::MenuItem("Reset Layout"))
			{
				resetLayout = true;
			}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Assets"))
		{
			if (ImGui::BeginMenu("Create"))
			{
				if (ImGui::MenuItem(ICON_FA_FOLDER "  Folder")) openNewFolderPopup = true;
				ImGui::EndMenu();
			}
			if (ImGui::MenuItem("Show in Explorer")) RevealInExplorer(selectedAssetPath.empty() ? assetsCurrentFolder : selectedAssetPath);
			ImGui::Separator();
			if (ImGui::MenuItem("Refresh", "Ctrl+R")) QueueAssetOperation(AssetOperation::Refresh, std::string());
			if (ImGui::MenuItem("Reimport", nullptr, false, !selectedAssetPath.empty() && ResourceManager::IsImportable(selectedAssetPath)))
			{
				QueueAssetOperation(AssetOperation::Reimport, selectedAssetPath);
			}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("GameObject"))
		{
			Scene* scene = Engine::GetInstance().scene.get();
			const bool hasSelection = scene && scene->HasSelection();
			if (ImGui::MenuItem("Duplicate Selected", "Ctrl+D", false, hasSelection))
			{
				if (hasSelection)
				{
					undo.RecordSnapshot("Duplicar");
					scene->DuplicateSelection();
				}
			}
			ImGui::Separator();
			if (ImGui::MenuItem("Create Empty"))
			{
				if (scene)
				{
					undo.RecordSnapshot("Crear Empty");
					GameObject* created = scene->CreateEmptyGameObject();
					scene->SetSelected(created);
				}
			}
			if (ImGui::MenuItem("Camera"))
			{
				if (scene)
				{
					undo.RecordSnapshot("Crear Camera");
					GameObject* created = scene->CreateCamera();
					scene->SetSelected(created);
				}
			}
			ImGui::Separator();
			if (ImGui::MenuItem("Align With View", "Ctrl+Shift+F", false, hasSelection)) AlignWithView();
			if (ImGui::MenuItem("Move To View", "Ctrl+Alt+F", false, hasSelection)) MoveToView();
			if (ImGui::MenuItem("Align View to Selected", nullptr, false, hasSelection)) AlignViewToSelected();
			ImGui::SeparatorText("3D Primitives");
			const PrimitiveType types[] = {
				PrimitiveType::Cube,
				PrimitiveType::Sphere,
				PrimitiveType::Plane,
				PrimitiveType::Cylinder,
				PrimitiveType::Pyramid
			};
			for (PrimitiveType type : types)
			{
				if (ImGui::MenuItem(GeometryGenerator::GetName(type)))
				{
					if (scene)
					{
						undo.RecordSnapshot(std::string("Crear ") + GeometryGenerator::GetName(type));
						GameObject* created = scene->CreatePrimitive(type);
						scene->SetSelected(created);
					}
				}
			}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Help"))
		{
			if (ImGui::MenuItem("GitHub Documentation"))
			{
				OpenWebURL(REPO_URL_DOCS);
			}
			if (ImGui::MenuItem("Report a Bug"))
			{
				OpenWebURL(REPO_URL_ISSUES);
			}
			if (ImGui::MenuItem("Download Latest"))
			{
				OpenWebURL(REPO_URL_RELEASES);
			}
			ImGui::Separator();
			ImGui::MenuItem("About", nullptr, &showAbout);
			ImGui::EndMenu();
		}

		ImGui::EndMainMenuBar();
	}

	return continueRunning;
}

CameraComponent* ModuleUI::GetEditorCamera() const
{
	Scene* scene = Engine::GetInstance().scene.get();
	GameObject* cameraObject = scene ? scene->GetEditorCameraObject() : nullptr;
	return cameraObject ? cameraObject->GetComponent<CameraComponent>() : nullptr;
}

namespace
{
	// Selección de primer nivel (Static incluidos: moverlos solo reconstruye el Octree)
	std::vector<GameObject*> MovableSelection(Scene* scene)
	{
		return scene->GetTopLevelSelection();
	}
}

void ModuleUI::AlignWithView()
{
	Scene* scene = Engine::GetInstance().scene.get();
	const CameraComponent* camera = GetEditorCamera();
	if (scene == nullptr || camera == nullptr) return;
	const std::vector<GameObject*> objects = MovableSelection(scene);
	if (objects.empty()) return;

	// Posición y orientación de la vista: el -Z del objeto mira hacia donde mira la cámara
	glm::mat4 viewWorld(1.0f);
	viewWorld[0] = glm::vec4(camera->GetRight(), 0.0f);
	viewWorld[1] = glm::vec4(camera->GetUp(), 0.0f);
	viewWorld[2] = glm::vec4(-camera->GetFront(), 0.0f);
	viewWorld[3] = glm::vec4(camera->GetEyePosition(), 1.0f);

	undo.BeginTransform(objects, "Alinear con la vista");
	for (GameObject* object : objects)
	{
		TransformComponent* transform = object->GetComponent<TransformComponent>();
		if (transform == nullptr) continue;
		const GameObject* parent = object->GetParent();
		const glm::mat4 parentWorld = parent ? parent->GetWorldMatrix() : glm::mat4(1.0f);
		const glm::mat4 world = viewWorld * glm::scale(glm::mat4(1.0f), transform->GetScale());
		glm::vec3 position, rotation, newScale;
		if (transform->DecomposeLocalMatrix(glm::inverse(parentWorld) * world, position, rotation, newScale))
		{
			transform->SetPosition(position);
			transform->SetRotation(rotation);
		}
	}
	undo.EndTransform();
	for (GameObject* object : objects) scene->MarkSpacePartitioningDirty(object);
}

void ModuleUI::MoveToView()
{
	Scene* scene = Engine::GetInstance().scene.get();
	const CameraComponent* camera = GetEditorCamera();
	if (scene == nullptr || camera == nullptr) return;
	const std::vector<GameObject*> objects = MovableSelection(scene);
	if (objects.empty()) return;

	undo.BeginTransform(objects, "Mover a la vista");
	for (GameObject* object : objects)
	{
		TransformComponent* transform = object->GetComponent<TransformComponent>();
		if (transform == nullptr) continue;
		const GameObject* parent = object->GetParent();
		const glm::mat4 parentWorld = parent ? parent->GetWorldMatrix() : glm::mat4(1.0f);
		transform->SetPosition(glm::vec3(glm::inverse(parentWorld) * glm::vec4(camera->GetPivot(), 1.0f)));
	}
	undo.EndTransform();
	for (GameObject* object : objects) scene->MarkSpacePartitioningDirty(object);
}

void ModuleUI::AlignViewToSelected()
{
	Scene* scene = Engine::GetInstance().scene.get();
	CameraComponent* camera = GetEditorCamera();
	GameObject* active = scene ? scene->GetSelected() : nullptr;
	if (camera == nullptr || active == nullptr) return;

	// La cámara se pone donde está el objeto y mira hacia su -Z
	const glm::mat4 world = active->GetWorldMatrix();
	const glm::vec3 position = glm::vec3(world[3]);
	const glm::vec3 axisZ = glm::vec3(world[2]);
	if (glm::length(axisZ) < 1e-6f) return;
	const glm::vec3 forward = -glm::normalize(axisZ);
	camera->LookAtFrom(position, position + forward * std::max(camera->GetPivotDistance(), 1.0f));
}

void ModuleUI::TrackSceneChanges()
{
	Engine& eng = Engine::GetInstance();
	if (Scene* scene = eng.scene.get())
	{
		if (scene->GetSceneLoadVersion() != lastSceneLoadVersion)
		{
			lastSceneLoadVersion = scene->GetSceneLoadVersion();
			undo.Clear();
		}
	}
	// Play no vacía el historial: durante el Play no se registra nada y Stop devuelve la escena de antes
}

// Barra bajo el menú: escena abierta a la izquierda, Play / Pause / Step en el centro, tiempos y layout a la derecha
void ModuleUI::DrawToolbar()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	Engine& eng = Engine::GetInstance();
	Scene* scene = eng.scene.get();
	ImGuiViewport* viewport = ImGui::GetMainViewport();
	const ImGuiStyle& style = ImGui::GetStyle();
	const float buttonHeight = ImGui::GetFrameHeight() + 2.0f;
	const float height = buttonHeight + 10.0f;
	const SimulationState simState = eng.GetSimulationState();

	ImGui::PushStyleColor(ImGuiCol_WindowBg, EditorPalette::TOOLBAR_BG);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 5.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::BeginViewportSideBar("##MainToolbar", viewport, ImGuiDir_Up, height, flags))
	{
		// Izquierda: escena abierta, con * si tiene cambios sin guardar
		if (scene)
		{
			ImGui::SetCursorPosY((height - ImGui::GetFontSize()) * 0.5f);
			ImGui::TextColored(EditorPalette::ICON_SCENE, ICON_FA_CLAPPERBOARD);
			ImGui::SameLine();
			ImGui::TextUnformatted(scene->GetSceneDisplayName().c_str());
			if (scene->IsSceneDirty())
			{
				ImGui::SameLine(0.0f, 2.0f);
				ImGui::TextColored(EditorPalette::LEVEL_WARNING, "*");
				ImGui::SetItemTooltip("Cambios sin guardar");
			}
		}

		// Centro: Play / Pause / Step en posiciones absolutas (con SameLine el texto de la izquierda los descuadra)
		const ImVec2 buttonSize(std::floor(buttonHeight * 1.45f), buttonHeight);
		const float buttonGap = 1.0f;
		const float groupWidth = buttonSize.x * 3.0f + buttonGap * 2.0f;
		const float groupX = std::floor((ImGui::GetWindowWidth() - groupWidth) * 0.5f);
		const float groupY = std::floor((height - buttonHeight) * 0.5f);
		const auto placeButton = [&](int index)
		{
			ImGui::SetCursorPos(ImVec2(groupX + index * (buttonSize.x + buttonGap), groupY));
		};

		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(1.0f, 0.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.5f, 0.5f));
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f);
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.20f, 0.20f, 1.0f));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.28f, 0.28f, 0.28f, 1.0f));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.33f, 0.33f, 0.33f, 1.0f));

		// Play activo = en Play o en pausa (muestra icono de Stop cuadrado); pulsarlo entonces hace Stop
		const bool inPlay = (simState != SimulationState::Stopped);
		placeButton(0);
		if (ToggleButton(inPlay ? (ICON_FA_STOP "###Play") : (ICON_FA_PLAY "###Play"), inPlay, buttonSize))
		{
			if (inPlay) eng.Stop();
			else eng.Play();
		}
		IconTooltip(inPlay ? "Stop (Ctrl+P)" : "Play (Ctrl+P)");

		// Pause con la escena parada empieza el Play en pausa
		placeButton(1);
		if (ToggleButton(ICON_FA_PAUSE "##Pause", simState == SimulationState::Paused, buttonSize))
		{
			if (simState == SimulationState::Paused) eng.Play();
			else eng.Pause();
		}
		IconTooltip("Pause / Resume (Ctrl+Shift+P)");

		placeButton(2);
		ImGui::BeginDisabled(simState != SimulationState::Paused);
		if (ImGui::Button(ICON_FA_FORWARD_STEP "##Step", buttonSize))
		{
			eng.Step();
		}
		ImGui::EndDisabled();
		IconTooltip("Step: avanza un frame en pausa (Ctrl+Alt+P)");

		ImGui::PopStyleColor(3);
		ImGui::PopStyleVar(3);

		// Derecha: cronómetros, escala de tiempo y menú de layout. Anchos fijos para que no bailen al cambiar los números
		const char* layoutLabel = ICON_FA_TABLE_COLUMNS "  Layout  " ICON_FA_CARET_DOWN "##LayoutMenu";
		const float editorWidth = ImGui::CalcTextSize(ICON_FA_CLOCK " Editor: 00000.00 s").x;
		const float gameWidth = ImGui::CalcTextSize("Game: 00000.00 s").x;
		const float sliderWidth = 75.0f;
		const float layoutWidth = ImGui::CalcTextSize(layoutLabel, nullptr, true).x + style.FramePadding.x * 2.0f;
		const float gap = style.ItemSpacing.x * 2.0f;
		float x = ImGui::GetWindowWidth() - style.WindowPadding.x - layoutWidth - sliderWidth - gameWidth - editorWidth - gap * 3.0f;
		const float rowY = std::floor((height - ImGui::GetFrameHeight()) * 0.5f);

		ImGui::SetCursorPos(ImVec2(x, rowY));
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), ICON_FA_CLOCK " Editor: %.2f s", eng.GetEditorTimeSec());
		x += editorWidth + gap;

		const ImVec4 gameTimerColor = (simState == SimulationState::Playing) ? EditorPalette::STATE_PLAY
			: ((simState == SimulationState::Paused) ? EditorPalette::STATE_PAUSE : style.Colors[ImGuiCol_TextDisabled]);
		ImGui::SetCursorPos(ImVec2(x, rowY));
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(gameTimerColor, "Game: %.2f s", eng.GetGameTimeSec());
		x += gameWidth + gap;

		ImGui::SetCursorPos(ImVec2(x, rowY));
		ImGui::SetNextItemWidth(sliderWidth);
		float timeScale = eng.GetTimeScale();
		if (ImGui::SliderFloat("##TimeScaleBar", &timeScale, 0.0f, 4.0f, "%.1fx"))
		{
			eng.SetTimeScale(timeScale);
		}
		IconTooltip("Time Scale del reloj de juego");
		x += sliderWidth + gap;

		ImGui::SetCursorPos(ImVec2(x, rowY));
		if (ImGui::Button(layoutLabel)) ImGui::OpenPopup("LayoutPopup");
		if (ImGui::BeginPopup("LayoutPopup"))
		{
			if (ImGui::MenuItem("Default")) resetLayout = true;
			ImGui::EndPopup();
		}
	}
	ImGui::End();
	ImGui::PopStyleVar(2);
	ImGui::PopStyleColor();
}

bool ModuleUI::PostUpdate()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	RenderUI();
	return true;
}

bool ModuleUI::CleanUp()
{
	LOG("[ImGui] Apagando Dear ImGui y liberando recursos...");
	ReleaseThumbnails();
	copiedComponent.reset();
	consoleViewCache.clear();
	consoleViewCache.shrink_to_fit();

	ImGui_ImplOpenGL3_Shutdown();
	ImGui_ImplSDL3_Shutdown();
	ImNodes::DestroyContext();
	ImGui::DestroyContext();

	return true;
}

void ModuleUI::RenderUI()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	ImGui::Render();

	ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

	ImGuiIO& io = ImGui::GetIO();
	if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
	{
		SDL_Window* backup_current_window = SDL_GL_GetCurrentWindow();
		SDL_GLContext backup_current_context = SDL_GL_GetCurrentContext();
		ImGui::UpdatePlatformWindows();
		ImGui::RenderPlatformWindowsDefault();
		SDL_GL_MakeCurrent(backup_current_window, backup_current_context);
	}
}

void ModuleUI::DrawAboutPanel()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	if (!showAbout) return;

	ImGui::SetNextWindowSize(ImVec2(520, 520), ImGuiCond_FirstUseEver);
	if (ImGui::Begin(ICON_FA_CIRCLE_INFO "  About MotorVideojuego###About", &showAbout))
	{
		const auto& hw = Engine::GetInstance().GetHardwareMetrics();

		// Logo animado y nombre del motor
		const float logoSize = 72.0f;
		const ImVec2 logoPos = ImGui::GetCursorScreenPos();
		BrandLogo::Widget(logoSize, static_cast<float>(ImGui::GetTime()));
		BrandLogo::DrawWordmark(ImGui::GetWindowDrawList(), ImVec2(logoPos.x + logoSize + 12.0f, logoPos.y + logoSize * 0.18f), 34.0f);
		ImGui::Spacing();

		// Nombre y versión salen de CMake (project VERSION y ENGINE_NAME): no se escriben a mano
		ImGui::TextColored(ImVec4(0.35f, 0.8f, 1.0f, 1.0f), "%s", ENGINE_NAME);
		ImGui::SameLine();
		ImGui::TextDisabled("v%s (%s, %s)", ENGINE_VERSION_STRING, ENGINE_GIT_HASH, ENGINE_BUILD_CONFIG);
		ImGui::TextWrapped("Motor gráfico 3D educativo desarrollado en c++ con arquitectura modular de Entidades/Componentes y editor integrado.");

		ImGui::Spacing();
		ImGui::SeparatorText("Equipo de Desarrollo");
		ImGui::BulletText("Jan Corredor");
		ImGui::BulletText("Rubén Mateo Guerrero");
		ImGui::BulletText("Marc Jiménez Marquina");

		ImGui::Spacing();
		ImGui::SeparatorText("Librerías Utilizadas");
		ImGui::BulletText("SDL3 v%s (Ventana, Contexto, Input y Audio)", hw.sdlVersion.c_str());
		ImGui::BulletText("OpenGL %s + GLAD (Renderizado 3D)", hw.openglVersion.c_str());
		ImGui::BulletText("Dear ImGui v%s (Interfaz del Editor y Docking)", hw.imguiVersion.c_str());
		ImGui::BulletText("Assimp v%s (Importación de Modelos 3D)", hw.assimpVersion.c_str());
		ImGui::BulletText("DevIL v%s (Carga de Texturas)", hw.devilVersion.c_str());
		ImGui::BulletText("GLM (Matemáticas 3D, Matrices y Transformaciones)");
		ImGui::BulletText("Tracy Profiler (Profiling y Rendimiento)");

		ImGui::Spacing();
		ImGui::SeparatorText("Licencia MIT");
		ImGui::BeginChild("MITLicenseChild", ImVec2(0, 130), true);
		ImGui::TextWrapped(
			"MIT License\n\n"
			"Copyright (c) 2026 MotorVideojuego Team\n\n"
			"Permission is hereby granted, free of charge, to any person obtaining a copy "
			"of this software and associated documentation files (the \"Software\"), to deal "
			"in the Software without restriction, including without limitation the rights "
			"to use, copy, modify, merge, publish, distribute, sublicense, and/or sell "
			"copies of the Software, and to permit persons to whom the Software is "
			"furnished to do so, subject to the following conditions:\n\n"
			"The above copyright notice and this permission notice shall be included in all "
			"copies or substantial portions of the Software.\n\n"
			"THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR "
			"IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, "
			"FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE "
			"AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER "
			"LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, "
			"OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE "
			"SOFTWARE."
		);
		ImGui::EndChild();
	}
	ImGui::End();
}

void ModuleUI::TriggerSaveScene()
{
	if (!Engine::GetInstance().IsStopped())
	{
		LOG_WARNING("[UI] Detén el modo Play/Pause antes de guardar la escena para no sobrescribir el estado inicial.");
		return;
	}

	Scene* scene = Engine::GetInstance().scene.get();
	if (!scene) return;

	if (scene->HasSavedScenePath())
	{
		scene->Save(scene->GetCurrentScenePath());
	}
	else
	{
		// La escena no ha sido guardada previamente: pedir obligatoriamente un nombre nuevo
		saveSceneFileNameBuffer[0] = '\0';
		openSaveSceneAsPopup = true;
	}
}

void ModuleUI::TriggerSaveSceneAs()
{
	if (!Engine::GetInstance().IsStopped())
	{
		LOG_WARNING("[UI] Detén el modo Play/Pause antes de guardar la escena para no sobrescribir el estado inicial.");
		return;
	}

	Scene* scene = Engine::GetInstance().scene.get();
	if (scene && scene->HasSavedScenePath())
	{
		std::filesystem::path p(scene->GetCurrentScenePath());
		std::string fname = p.filename().string();
		strncpy_s(saveSceneFileNameBuffer, sizeof(saveSceneFileNameBuffer), fname.c_str(), _TRUNCATE);
	}
	else
	{
		saveSceneFileNameBuffer[0] = '\0';
	}
	openSaveSceneAsPopup = true;
}

void ModuleUI::ClearPendingSceneAction()
{
	pendingSceneAction = PendingSceneAction::None;
	pendingActionScenePath.clear();
	executePendingAfterSaveAs = false;
}

void ModuleUI::ExecutePendingSceneAction()
{
	Scene* scene = Engine::GetInstance().scene.get();
	const PendingSceneAction action = pendingSceneAction;
	const std::string targetPath = pendingActionScenePath;
	ClearPendingSceneAction();

	switch (action)
	{
	case PendingSceneAction::NewScene:
		if (scene)
		{
			scene->RequestNewScene();
			saveSceneFileNameBuffer[0] = '\0';
		}
		break;
	case PendingSceneAction::OpenLoadModal:
		if (scene && !scene->GetCurrentScenePath().empty())
		{
			strncpy_s(loadSceneFilePathBuffer, sizeof(loadSceneFilePathBuffer), scene->GetCurrentScenePath().c_str(), _TRUNCATE);
		}
		openLoadScenePopup = true;
		break;
	case PendingSceneAction::LoadPath:
		if (scene && !targetPath.empty())
		{
			scene->RequestLoadScene(targetPath);
		}
		break;
	case PendingSceneAction::ExitApp:
		exitConfirmed = true;
		break;
	case PendingSceneAction::None:
	default:
		break;
	}
}

void ModuleUI::RequestNewSceneWithGuard()
{
	Scene* scene = Engine::GetInstance().scene.get();
	pendingSceneAction = PendingSceneAction::NewScene;
	pendingActionScenePath.clear();
	executePendingAfterSaveAs = false;
	if (Engine::GetInstance().IsStopped() && scene && scene->IsSceneDirty())
	{
		openUnsavedChangesPopup = true;
	}
	else
	{
		ExecutePendingSceneAction();
	}
}

void ModuleUI::RequestOpenLoadSceneModal()
{
	Scene* scene = Engine::GetInstance().scene.get();
	if (scene && !scene->GetCurrentScenePath().empty())
	{
		strncpy_s(loadSceneFilePathBuffer, sizeof(loadSceneFilePathBuffer), scene->GetCurrentScenePath().c_str(), _TRUNCATE);
	}
	openLoadScenePopup = true;
}

void ModuleUI::RequestLoadSceneWithGuard(const std::string& scenePath)
{
	if (scenePath.empty()) return;
	Scene* scene = Engine::GetInstance().scene.get();
	pendingSceneAction = PendingSceneAction::LoadPath;
	pendingActionScenePath = scenePath;
	executePendingAfterSaveAs = false;
	if (Engine::GetInstance().IsStopped() && scene && scene->IsSceneDirty())
	{
		openUnsavedChangesPopup = true;
	}
	else
	{
		ExecutePendingSceneAction();
	}
}

void ModuleUI::RequestExitWithGuard()
{
	Scene* scene = Engine::GetInstance().scene.get();
	pendingSceneAction = PendingSceneAction::ExitApp;
	pendingActionScenePath.clear();
	executePendingAfterSaveAs = false;
	if (Engine::GetInstance().IsStopped() && scene && scene->IsSceneDirty())
	{
		openUnsavedChangesPopup = true;
	}
	else
	{
		ExecutePendingSceneAction();
	}
}

void ModuleUI::DrawSceneFileModals()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	Scene* scene = Engine::GetInstance().scene.get();
	ImGuiViewport* mainViewport = ImGui::GetMainViewport();
	const ImVec2 mainCenter = mainViewport->GetCenter();

	if (openUnsavedChangesPopup)
	{
		ImGui::OpenPopup("Unsaved Changes");
		openUnsavedChangesPopup = false;
	}

	if (openSaveSceneAsPopup)
	{
		ImGui::OpenPopup("Save Scene As");
		openSaveSceneAsPopup = false;
	}

	if (openLoadScenePopup)
	{
		ImGui::OpenPopup("Load Scene");
		openLoadScenePopup = false;
	}

	// =========================================================================
	// MODAL: CAMBIOS SIN GUARDAR
	// =========================================================================
	ImGui::SetNextWindowViewport(mainViewport->ID);
	ImGui::SetNextWindowPos(mainCenter, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	if (ImGui::BeginPopupModal("Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
	{
		const std::string sceneName = scene ? scene->GetSceneDisplayName() : std::string("Untitled");
		// Ancho explícito de salto de línea: sin él, TextWrapped + AlwaysAutoResize mide ~16 px el primer frame y empuja el modal arriba
		ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + 442.0f);
		ImGui::Text("La escena '%s' tiene cambios sin guardar.\n¿Quieres guardarlos antes de continuar?", sceneName.c_str());
		ImGui::PopTextWrapPos();
		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		if (ImGui::Button("Guardar (Save)", ImVec2(145, 0)))
		{
			if (scene && scene->HasSavedScenePath())
			{
				if (scene->Save(scene->GetCurrentScenePath()))
				{
					ImGui::CloseCurrentPopup();
					ExecutePendingSceneAction();
				}
			}
			else
			{
				executePendingAfterSaveAs = true;
				ImGui::CloseCurrentPopup();
				TriggerSaveSceneAs();
			}
		}

		ImGui::SameLine();
		if (ImGui::Button("No guardar (Don't Save)", ImVec2(175, 0)))
		{
			ImGui::CloseCurrentPopup();
			ExecutePendingSceneAction();
		}

		ImGui::SameLine();
		if (ImGui::Button("Cancelar", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
		{
			ClearPendingSceneAction();
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	// =========================================================================
	// MODAL: GUARDAR ESCENA COMO
	// =========================================================================
	ImGui::SetNextWindowViewport(mainViewport->ID);
	ImGui::SetNextWindowPos(mainCenter, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(480, 350), ImGuiCond_FirstUseEver);
	if (ImGui::BeginPopupModal("Save Scene As", nullptr, ImGuiWindowFlags_NoSavedSettings))
	{
		std::string scenesDir = FileSystem::ToDiskPath(FileSystem::SCENES_DIR);
		ImGui::TextDisabled("Carpeta de destino: %s", FileSystem::SCENES_DIR);
		ImGui::Spacing();

		ImGui::TextUnformatted("Escenas existentes (clic para seleccionar):");
		ImGui::BeginChild("ExistingScenesSaveList", ImVec2(0, 140), true);
		std::vector<std::string> existingScenes = FileSystem::ListSavedSceneFiles();
		if (existingScenes.empty())
		{
			ImGui::TextDisabled("No hay archivos .scene o .json guardados todavía.");
		}
		else
		{
			for (size_t i = 0; i < existingScenes.size(); ++i)
			{
				std::filesystem::path sp(existingScenes[i]);
				std::string fname = sp.filename().string();
				bool isSelected = (fname == saveSceneFileNameBuffer);
				if (ImGui::Selectable(fname.c_str(), isSelected))
				{
					strncpy_s(saveSceneFileNameBuffer, sizeof(saveSceneFileNameBuffer), fname.c_str(), _TRUNCATE);
				}
			}
		}
		ImGui::EndChild();

		ImGui::Spacing();
		ImGui::TextUnformatted("Nombre del archivo (.scene o .json):");
		if (ImGui::IsWindowAppearing())
		{
			ImGui::SetKeyboardFocusHere();
		}
		ImGui::SetNextItemWidth(-1.0f);
		bool enterPressed = ImGui::InputTextWithHint("##SaveSceneFileName", "Introduce un nombre para la escena...", saveSceneFileNameBuffer, sizeof(saveSceneFileNameBuffer), ImGuiInputTextFlags_EnterReturnsTrue);

		std::string trimmedName = saveSceneFileNameBuffer;
		while (!trimmedName.empty() && std::isspace(static_cast<unsigned char>(trimmedName.front())))
		{
			trimmedName.erase(trimmedName.begin());
		}
		while (!trimmedName.empty() && std::isspace(static_cast<unsigned char>(trimmedName.back())))
		{
			trimmedName.pop_back();
		}
		const bool hasValidName = !trimmedName.empty();

		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		ImGui::BeginDisabled(!hasValidName);
		bool saveClicked = ImGui::Button("Guardar (Save)", ImVec2(140, 0));
		ImGui::EndDisabled();

		if ((saveClicked || enterPressed) && hasValidName)
		{
			std::string rawName = trimmedName;
			// Sanitizar caracteres inválidos en nombres de archivo de Windows
			const char* invalidChars = "<>:\"|?*";
			for (size_t i = 0; i < rawName.size(); ++i)
			{
				if (std::strchr(invalidChars, rawName[i]) != nullptr)
				{
					rawName[i] = '_';
				}
			}

			// Normaliza extensión en minúsculas (.SCENE -> .scene) sin añadir otra si ya es válida
			std::filesystem::path p(rawName);
			const std::string ext = FileSystem::ToLower(p.extension().string());
			if (ext == ".scene" || ext == ".json")
			{
				p.replace_extension(ext);
			}
			else
			{
				p += ".scene";
			}

			std::string fullPath = scenesDir + "/" + p.filename().string();

			std::error_code ec;
			if (std::filesystem::exists(fullPath, ec))
			{
				pendingOverwriteScenePath = fullPath;
				ImGui::OpenPopup("Confirm Overwrite");
			}
			else
			{
				bool savedOk = false;
				if (scene)
				{
					savedOk = scene->Save(fullPath);
				}
				ImGui::CloseCurrentPopup();
				if (savedOk && executePendingAfterSaveAs)
				{
					ExecutePendingSceneAction();
				}
				else if (executePendingAfterSaveAs)
				{
					ClearPendingSceneAction();
				}
			}
		}

		ImGui::SameLine();
		if (ImGui::Button("Cancelar", ImVec2(120, 0)))
		{
			if (executePendingAfterSaveAs)
			{
				ClearPendingSceneAction();
			}
			ImGui::CloseCurrentPopup();
		}

		// Sub-modal de confirmación al intentar sobrescribir una escena existente
		bool closeSaveAsModal = false;
		// Centrada en el viewport principal para que con multi-viewport nunca aparezca fuera del motor
		ImGui::SetNextWindowViewport(mainViewport->ID);
		ImGui::SetNextWindowPos(mainCenter, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
		if (ImGui::BeginPopupModal("Confirm Overwrite", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
		{
			std::filesystem::path overwriteFile(pendingOverwriteScenePath);
			ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + 360.0f);
			ImGui::Text("Ya existe una escena con el nombre '%s'.\n¿Estás seguro de que quieres sobrescribirla?",
				overwriteFile.filename().string().c_str());
			ImGui::PopTextWrapPos();
			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();

			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.22f, 0.22f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.90f, 0.30f, 0.30f, 1.0f));
			if (ImGui::Button("Sobrescribir (Overwrite)", ImVec2(175, 0)))
			{
				bool savedOk = false;
				if (scene && !pendingOverwriteScenePath.empty())
				{
					savedOk = scene->Save(pendingOverwriteScenePath);
				}
				pendingOverwriteScenePath.clear();
				ImGui::CloseCurrentPopup();
				closeSaveAsModal = true;
				if (savedOk && executePendingAfterSaveAs)
				{
					ExecutePendingSceneAction();
				}
				else if (executePendingAfterSaveAs)
				{
					ClearPendingSceneAction();
				}
			}
			ImGui::PopStyleColor(2);

			ImGui::SameLine();
			if (ImGui::Button("Cancelar", ImVec2(120, 0)))
			{
				pendingOverwriteScenePath.clear();
				ImGui::CloseCurrentPopup();
			}

			ImGui::EndPopup();
		}

		if (closeSaveAsModal)
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	// =========================================================================
	// MODAL: CARGAR ESCENA
	// =========================================================================
	ImGui::SetNextWindowViewport(mainViewport->ID);
	ImGui::SetNextWindowPos(mainCenter, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(500, 360), ImGuiCond_FirstUseEver);
	if (ImGui::BeginPopupModal("Load Scene", nullptr, ImGuiWindowFlags_NoSavedSettings))
	{
		std::string scenesDir = FileSystem::SCENES_DIR;
		ImGui::TextDisabled("Carpeta de escenas: %s", scenesDir.c_str());
		ImGui::Spacing();

		ImGui::TextUnformatted("Selecciona una escena para cargar (doble clic para cargar directamente):");
		ImGui::BeginChild("ExistingScenesLoadList", ImVec2(0, 160), true);
		std::vector<std::string> savedScenes = FileSystem::ListSavedSceneFiles();
		bool doubleClickLoad = false;

		if (savedScenes.empty())
		{
			ImGui::TextDisabled("No se encontraron archivos .scene o .json en Assets/Scenes.");
		}
		else
		{
			for (size_t i = 0; i < savedScenes.size(); ++i)
			{
				std::filesystem::path sp(savedScenes[i]);
				std::string fname = sp.filename().string();
				bool isSelected = (savedScenes[i] == loadSceneFilePathBuffer || fname == loadSceneFilePathBuffer);
				if (ImGui::Selectable(fname.c_str(), isSelected, ImGuiSelectableFlags_AllowDoubleClick))
				{
					strncpy_s(loadSceneFilePathBuffer, sizeof(loadSceneFilePathBuffer), savedScenes[i].c_str(), _TRUNCATE);
					if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
					{
						doubleClickLoad = true;
					}
				}
			}
		}
		ImGui::EndChild();

		ImGui::Spacing();
		ImGui::TextUnformatted("Ruta del archivo de escena:");
		ImGui::SetNextItemWidth(-1.0f);
		bool enterPressed = ImGui::InputText("##LoadSceneFilePath", loadSceneFilePathBuffer, sizeof(loadSceneFilePathBuffer), ImGuiInputTextFlags_EnterReturnsTrue);

		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		if ((ImGui::Button("Cargar (Load)", ImVec2(140, 0)) || enterPressed || doubleClickLoad) && loadSceneFilePathBuffer[0] != '\0')
		{
			std::string projectScene = FileSystem::EnsureAssetInProject(loadSceneFilePathBuffer, "Scenes");
			std::string resolved = FileSystem::ResolveExistingPath(projectScene);
			ImGui::CloseCurrentPopup();
			RequestLoadSceneWithGuard(resolved);
		}

		ImGui::SameLine();
		if (ImGui::Button("Cancelar", ImVec2(120, 0)))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}
}
