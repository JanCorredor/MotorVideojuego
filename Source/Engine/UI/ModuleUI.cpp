#include "ModuleUI.h"
#include "../Engine.h"
#include "../Window/Window.h"
#include "../Input/Input.h"

#include "../Render/Render.h"
#include "../Render/Primitives/GeometryGenerator.h"

#include "../Scene/Scene.h"
#include "../Scene/GameObjects/GameObject.h"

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

#include <filesystem>

#ifdef _DEBUG
	#include <tracy/Tracy.hpp>
#endif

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
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;     // Enable Keyboard Controls
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;      // Enable Gamepad Controls
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;         // Enable Docking
	io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;       // Enable Multi-Viewport / Platform Windows

	ImGui::StyleColorsDark();

	// Con viewports, las ventanas de plataforma se ven igual que las normales
	ImGuiStyle& style = ImGui::GetStyle();
	if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
	{
		style.WindowRounding = 0.0f;
		style.Colors[ImGuiCol_WindowBg].w = 1.0f;
	}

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
	bool ret = DrawMainMenuBar();

	// DockSpace sobre todo el viewport principal
	ImGuiViewport* mainViewport = ImGui::GetMainViewport();
	ImGuiID dockspace_id = ImGui::DockSpaceOverViewport(0, mainViewport);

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

			ImGuiID dock_main_id = dockspace_id;
			ImGuiID dock_left = ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Left, 0.20f, nullptr, &dock_main_id);
			ImGuiID dock_right = ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Right, 0.30f, nullptr, &dock_main_id);
			//ImGuiID dock_right_down = ImGui::DockBuilderSplitNode(dock_right, ImGuiDir_Down, 0.45f, nullptr, &dock_right);
			ImGuiID dock_down = ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Down, 0.30f, nullptr, &dock_main_id);
			ImGuiID dock_game = ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Right, 0.50f, nullptr, &dock_main_id);

			ImGui::DockBuilderDockWindow("Hierarchy", dock_left);
			ImGui::DockBuilderDockWindow("Scene", dock_main_id);
			ImGui::DockBuilderDockWindow("Game", dock_game);
			ImGui::DockBuilderDockWindow("Console", dock_down);
			ImGui::DockBuilderDockWindow("Inspector", dock_right);
			ImGui::DockBuilderDockWindow("Configuration", dock_right);

			ImGui::DockBuilderFinish(dockspace_id);
		}
		layoutInitialized = true;
		resetLayout = false;
	}

	sceneOrHierarchyFocused = false;

	DrawScenePanel();
	DrawGamePanel();
	DrawHierarchyPanel();
	DrawInspectorPanel();
	DrawConfigurationPanel();
	DrawConsolePanel();
	DrawDepthBufferPanel();
	DrawAboutPanel();
	DrawSceneFileModals();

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
		else if (ImGui::IsKeyPressed(ImGuiKey_O, false))
		{
			openLoadScenePopup = true;
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_N, false))
		{
			if (scene)
			{
				scene->RequestNewScene();
				saveSceneFileNameBuffer[0] = '\0';
			}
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

	// Atajo de teclado: Ctrl+D para duplicar la selección si Scene o Hierarchy tienen el foco
	if (sceneOrHierarchyFocused && !ImGui::GetIO().WantTextInput && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false))
	{
		Scene* scene = Engine::GetInstance().scene.get();
		if (scene && scene->HasSelection())
		{
			scene->DuplicateSelection();
		}
	}

	// Atajo de teclado: Supr (Delete) para eliminar la selección si Scene o Hierarchy tienen el foco
	if (sceneOrHierarchyFocused && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete))
	{
		Scene* scene = Engine::GetInstance().scene.get();
		if (scene && scene->HasSelection())
		{
			scene->DestroySelection();
		}
	}

	return ret;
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
				if (scene)
				{
					scene->RequestNewScene();
					saveSceneFileNameBuffer[0] = '\0';
				}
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
				if (scene && !scene->GetCurrentScenePath().empty())
				{
					strncpy_s(loadSceneFilePathBuffer, sizeof(loadSceneFilePathBuffer), scene->GetCurrentScenePath().c_str(), _TRUNCATE);
				}
				openLoadScenePopup = true;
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
							if (scene)
							{
								scene->RequestLoadScene(savedScenes[i]);
							}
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
				continueRunning = false;
			}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("View"))
		{
			ImGui::MenuItem("Scene", nullptr, &showScene);
			ImGui::MenuItem("Game", nullptr, &showGame);
			ImGui::MenuItem("Hierarchy", nullptr, &showHierarchy);
			ImGui::MenuItem("Inspector", nullptr, &showInspector);
			ImGui::MenuItem("Console", nullptr, &showConsole);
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

		if (ImGui::BeginMenu("GameObject"))
		{
			Scene* scene = Engine::GetInstance().scene.get();
			const bool hasSelection = scene && scene->HasSelection();
			if (ImGui::MenuItem("Duplicate Selected", "Ctrl+D", false, hasSelection))
			{
				if (hasSelection)
				{
					scene->DuplicateSelection();
				}
			}
			ImGui::Separator();
			if (ImGui::MenuItem("Create Empty"))
			{
				if (scene)
				{
					GameObject* created = scene->CreateEmptyGameObject();
					scene->SetSelected(created);
				}
			}
			if (ImGui::MenuItem("Camera"))
			{
				if (scene)
				{
					GameObject* created = scene->CreateCamera();
					scene->SetSelected(created);
				}
			}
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

		// =====================================================================
		// BARRA DE TIME MANAGEMENT (PLAY / PAUSE / STEP / STOP + 2 CRONÓMETROS)
		// =====================================================================
		ImGui::Separator();
		Engine& eng = Engine::GetInstance();
		const SimulationState simState = eng.GetSimulationState();

		if (simState == SimulationState::Playing)
		{
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.65f, 0.25f, 1.0f));
		}
		if (ImGui::SmallButton(simState == SimulationState::Paused ? "> Resume" : "> Play"))
		{
			eng.Play();
		}
		if (simState == SimulationState::Playing)
		{
			ImGui::PopStyleColor();
		}
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Play (Ctrl+P alterna Play y Stop)");

		// Pause con la escena parada empieza el Play en pausa
		ImGui::SameLine();
		if (simState == SimulationState::Paused)
		{
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.55f, 0.15f, 1.0f));
		}
		if (ImGui::SmallButton("|| Pause"))
		{
			if (simState == SimulationState::Paused) eng.Play();
			else eng.Pause();
		}
		if (simState == SimulationState::Paused)
		{
			ImGui::PopStyleColor();
		}
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pause / Resume (Ctrl+Shift+P)");

		ImGui::SameLine();
		ImGui::BeginDisabled(simState != SimulationState::Paused);
		if (ImGui::SmallButton(">| Step"))
		{
			eng.Step();
		}
		ImGui::EndDisabled();
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Step: avanza un frame en pausa (Ctrl+Alt+P)");

		ImGui::SameLine();
		ImGui::BeginDisabled(simState == SimulationState::Stopped);
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.65f, 0.18f, 0.18f, 1.0f));
		if (ImGui::SmallButton("[] Stop"))
		{
			eng.Stop();
		}
		ImGui::PopStyleColor();
		ImGui::EndDisabled();
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Stop (Ctrl+P)");

		ImGui::SameLine();
		ImGui::SetNextItemWidth(75.0f);
		float timeScale = eng.GetTimeScale();
		if (ImGui::SliderFloat("##TimeScaleBar", &timeScale, 0.0f, 4.0f, "%.1fx"))
		{
			eng.SetTimeScale(timeScale);
		}
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Time Scale del reloj de juego");

		ImGui::SameLine();
		ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "Editor: %.2f s", eng.GetEditorTimeSec());
		ImGui::SameLine();
		ImVec4 gameTimerColor = (simState == SimulationState::Playing)
			? ImVec4(0.30f, 1.0f, 0.45f, 1.0f)
			: ((simState == SimulationState::Paused) ? ImVec4(1.0f, 0.85f, 0.25f, 1.0f) : ImVec4(0.65f, 0.65f, 0.65f, 1.0f));
		ImGui::TextColored(gameTimerColor, "| Game: %.2f s", eng.GetGameTimeSec());

		if (Scene* activeScene = eng.scene.get())
		{
			ImGui::SameLine();
			std::string sceneBadge = "| Scene: " + activeScene->GetSceneDisplayName();
			if (activeScene->IsSceneDirty())
			{
				sceneBadge += "*";
				ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.28f, 1.0f), "%s", sceneBadge.c_str());
			}
			else
			{
				ImGui::TextColored(ImVec4(0.65f, 0.90f, 0.65f, 1.0f), "%s", sceneBadge.c_str());
			}
		}

		ImGui::EndMainMenuBar();
	}

	return continueRunning;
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

	ImGui::SetNextWindowSize(ImVec2(520, 440), ImGuiCond_FirstUseEver);
	if (ImGui::Begin("About MotorVideojuego", &showAbout))
	{
		const auto& hw = Engine::GetInstance().GetHardwareMetrics();

		ImGui::TextColored(ImVec4(0.35f, 0.8f, 1.0f, 1.0f), "MotorVideojuego 3D Engine");
		ImGui::SameLine();
		ImGui::TextDisabled("v0.0.1");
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

void ModuleUI::DrawSceneFileModals()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	Scene* scene = Engine::GetInstance().scene.get();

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
	// MODAL: GUARDAR ESCENA COMO
	// =========================================================================
	ImGui::SetNextWindowSize(ImVec2(480, 350), ImGuiCond_FirstUseEver);
	if (ImGui::BeginPopupModal("Save Scene As", nullptr, ImGuiWindowFlags_None))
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

			std::filesystem::path p(rawName);
			const std::string ext = FileSystem::ToLower(p.extension().string());

			if (ext != ".scene" && ext != ".json")
			{
				rawName += ".scene";
			}

			std::string fullPath = scenesDir + "/" + std::filesystem::path(rawName).filename().string();

			std::error_code ec;
			if (std::filesystem::exists(fullPath, ec))
			{
				pendingOverwriteScenePath = fullPath;
				ImGui::OpenPopup("Confirm Overwrite");
			}
			else
			{
				if (scene)
				{
					scene->Save(fullPath);
				}
				ImGui::CloseCurrentPopup();
			}
		}

		ImGui::SameLine();
		if (ImGui::Button("Cancelar", ImVec2(120, 0)))
		{
			ImGui::CloseCurrentPopup();
		}

		// Sub-modal de confirmación al intentar sobrescribir una escena existente
		bool closeSaveAsModal = false;
		if (ImGui::BeginPopupModal("Confirm Overwrite", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			std::filesystem::path overwriteFile(pendingOverwriteScenePath);
			ImGui::TextWrapped("Ya existe una escena con el nombre '%s'.\n¿Estás seguro de que quieres sobrescribirla?",
				overwriteFile.filename().string().c_str());
			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();

			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.22f, 0.22f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.90f, 0.30f, 0.30f, 1.0f));
			if (ImGui::Button("Sobrescribir (Overwrite)", ImVec2(175, 0)))
			{
				if (scene && !pendingOverwriteScenePath.empty())
				{
					scene->Save(pendingOverwriteScenePath);
				}
				pendingOverwriteScenePath.clear();
				ImGui::CloseCurrentPopup();
				closeSaveAsModal = true;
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
	ImGui::SetNextWindowSize(ImVec2(500, 360), ImGuiCond_FirstUseEver);
	if (ImGui::BeginPopupModal("Load Scene", nullptr, ImGuiWindowFlags_None))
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
			if (scene)
			{
				std::string projectScene = FileSystem::EnsureAssetInProject(loadSceneFilePathBuffer, "Scenes");
				std::string resolved = FileSystem::ResolveExistingPath(projectScene);
				scene->RequestLoadScene(resolved);
			}
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();
		if (ImGui::Button("Cancelar", ImVec2(120, 0)))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}
}
