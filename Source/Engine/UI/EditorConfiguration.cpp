// Ventanas Configuration y Z-Buffer del editor
#include "ModuleUI.h"
#include "EditorIcons.h"
#include "EditorWidgets.h"
#include "../Engine.h"
#include "../Window/Window.h"
#include "../Input/Input.h"
#include "../Audio/Audio.h"
#include "../Render/Render.h"
#include "../Render/Texture/TextureManager.h"
#include "../Scene/Scene.h"
#include "../Scene/GameObjects/GameObject.h"
#include "../Scene/GameObjects/Components/CameraComponent.h"
#include "../ResourceManagement/ResourceManager.h"
#include "../../Utils/Log.h"

#include <glm/gtc/type_ptr.hpp>

#include <imgui.h>

#include <SDL3/SDL.h>

#include <algorithm>

#ifdef _DEBUG
	#include <tracy/Tracy.hpp>
#endif

void ModuleUI::DrawConfigurationPanel()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	if (!showConfiguration) return;

	if (ImGui::Begin(EditorWindows::CONFIGURATION, &showConfiguration))
	{
		// Scroll: las pestañas no se encogen al desplazarse y las flechas no cambian de sitio
		if (ImGui::BeginTabBar("ConfigurationTabBar", ImGuiTabBarFlags_FittingPolicyScroll))
		{
			// =========================================================================
			// MONITORIZACIÓN DEL RENDIMIENTO (APPLICATION)
			// =========================================================================
			if (ImGui::BeginTabItem("Application"))
			{
				Engine& eng = Engine::GetInstance();
				const auto& perf = eng.GetPerformanceData();

				ImGui::Text("Motor: Motor Videojuego 3D");
				ImGui::BulletText("Tiempo Activo (Uptime): %.1f s", perf.uptimeSeconds);
				ImGui::BulletText("Frames Totales: %zu", perf.totalFrames);
				ImGui::BulletText("Consumo RAM del Proceso: %zu MB (Pico: %zu MB | Privada: %zu MB)", perf.processMemoryMB, perf.processPeakMemoryMB, perf.processPrivateMemoryMB);

				ImGui::Spacing();
				ImGui::SeparatorText("Time Management (Reloj del Editor y del Juego)");

				const SimulationState simState = eng.GetSimulationState();
				const char* stateLabel = (simState == SimulationState::Playing) ? "PLAYING" : ((simState == SimulationState::Paused) ? "PAUSED" : "STOPPED (Editor)");
				ImGui::BulletText("Estado de Simulación: %s", stateLabel);
				ImGui::BulletText("Cronómetro 1 (Tiempo del Editor / Real Time): %.2f s (dt real: %.2f ms | Frames: %zu)",
					eng.GetEditorTimeSec(), eng.GetDt(), perf.totalFrames);
				ImGui::BulletText("Cronómetro 2 (Tiempo del Juego / Game Clock): %.2f s (Real en Play: %.2f s | dt juego: %.2f ms | Frames juego: %d)",
					eng.GetGameTimeSec(), eng.GetGameTimerRawSec(), eng.GetGameDt(), eng.GetGameFrameCount());

				float timeScale = eng.GetTimeScale();
				if (ImGui::SliderFloat("Escala de Tiempo (Time Scale)", &timeScale, 0.0f, 4.0f, "%.2fx"))
				{
					eng.SetTimeScale(timeScale);
				}

				const size_t snapshotBytes = eng.scene ? eng.scene->GetPlaySnapshotSize() : 0;
				if (snapshotBytes > 0)
				{
					ImGui::BulletText("Copia de la escena para Stop: %.1f KB en memoria", snapshotBytes / 1024.0f);
				}
				else
				{
					ImGui::BulletText("Copia de la escena para Stop: inactiva");
				}

				ImGui::Spacing();
				ImGui::SeparatorText("Control de Framerate");

				int targetFps = Engine::GetInstance().GetTargetFrameRate();
				if (ImGui::SliderInt("Límite FPS (0=Ilimitado)", &targetFps, 0, 240))
				{
					Engine::GetInstance().SetTargetFrameRate(targetFps);
				}

				bool vsync = Engine::GetInstance().render->GetVSync();
				if (ImGui::Checkbox("V-Sync (Sincronización Vertical)", &vsync))
				{
					Engine::GetInstance().render->SetVSync(vsync);
				}

				ImGui::Spacing();
				ImGui::SeparatorText("Gráficos de Rendimiento en Tiempo Real");

				char fpsOverlay[128];
				sprintf_s(fpsOverlay, sizeof(fpsOverlay), "FPS: %.1f (Min: %.1f, Max: %.1f, Med: %.1f)",
					perf.currentFps, perf.minFps, perf.maxFps, perf.avgFps);
				ImGui::PlotLines("##FPSGraph", perf.fpsHistory, (int)PerformanceData::HISTORY_CAPACITY,
					(int)perf.historyIndex, fpsOverlay, 0.0f, 140.0f, ImVec2(0, 80));

				char msOverlay[128];
				sprintf_s(msOverlay, sizeof(msOverlay), "Frame Time: %.2f ms (Min: %.2f, Max: %.2f, Med: %.2f)",
					perf.currentMs, perf.minMs, perf.maxMs, perf.avgMs);
				ImGui::PlotLines("##MSGraph", perf.msHistory, (int)PerformanceData::HISTORY_CAPACITY,
					(int)perf.historyIndex, msOverlay, 0.0f, 35.0f, ImVec2(0, 80));

				ImGui::Spacing();
				ImGui::SeparatorText("Resumen Estadístico");

				if (ImGui::BeginTable("PerfMetricsSummary", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
				{
					ImGui::TableSetupColumn("Métrica");
					ImGui::TableSetupColumn("Mínimo");
					ImGui::TableSetupColumn("Actual");
					ImGui::TableSetupColumn("Máximo");
					ImGui::TableHeadersRow();

					ImGui::TableNextRow();
					ImGui::TableSetColumnIndex(0); ImGui::Text("FPS");
					ImGui::TableSetColumnIndex(1); ImGui::Text("%.1f", perf.minFps);
					ImGui::TableSetColumnIndex(2); ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.4f, 1.0f), "%.1f", perf.currentFps);
					ImGui::TableSetColumnIndex(3); ImGui::Text("%.1f", perf.maxFps);

					ImGui::TableNextRow();
					ImGui::TableSetColumnIndex(0); ImGui::Text("Tiempo Frame (ms)");
					ImGui::TableSetColumnIndex(1); ImGui::Text("%.2f ms", perf.minMs);
					ImGui::TableSetColumnIndex(2); ImGui::TextColored(ImVec4(0.2f, 0.8f, 1.0f, 1.0f), "%.2f ms", perf.currentMs);
					ImGui::TableSetColumnIndex(3); ImGui::Text("%.2f ms", perf.maxMs);

					ImGui::EndTable();
				}

				ImGui::EndTabItem();
			}

			// =========================================================================
			// CONFIGURACIÓN DEL MÓDULO WINDOW
			// =========================================================================
			if (ImGui::BeginTabItem("Window"))
			{
				auto win = Engine::GetInstance().window;
				const int curW = win->GetWidth();
				const int curH = win->GetHeight();

				ImGui::SeparatorText("Propiedades en Tiempo Real");

				bool applyTitle = false;
				if (ImGui::InputText("Título", windowTitleBuffer, sizeof(windowTitleBuffer), ImGuiInputTextFlags_EnterReturnsTrue))
				{
					applyTitle = true;
				}
				ImGui::SameLine();
				if (ImGui::Button("Aplicar Título"))
				{
					applyTitle = true;
				}
				if (applyTitle && windowTitleBuffer[0] != '\0')
				{
					win->SetTitle(windowTitleBuffer);
				}

				// Modificación 100% reactiva del tamaño de ventana (sin botones intermedios)
				int w = curW;
				int h = curH;
				bool sizeChanged = false;
				sizeChanged |= ImGui::DragInt("Ancho (px)", &w, 2.0f, Window::MIN_WIDTH, 3840);
				EditorWidgets::WrapMouseWhileDragging();
				sizeChanged |= ImGui::DragInt("Alto (px)", &h, 2.0f, Window::MIN_HEIGHT, 2160);
				EditorWidgets::WrapMouseWhileDragging();
				if (sizeChanged)
				{
					win->SetSize(w, h);
				}

				ImGui::Spacing();
				bool isFull = win->IsFullscreen();
				if (ImGui::Checkbox("Pantalla Completa (Fullscreen)", &isFull))
				{
					win->SetFullscreen(isFull);
				}

				bool isRes = win->IsResizable();
				if (ImGui::Checkbox("Ventana Redimensionable (Resizable)", &isRes))
				{
					win->SetResizable(isRes);
				}

				bool isBrd = win->IsBorderless();
				if (ImGui::Checkbox("Sin Bordes (Borderless)", &isBrd))
				{
					win->SetBorderless(isBrd);
				}

				ImGui::Spacing();
				ImGui::SeparatorText("Parámetros de Contexto [Requiere Reinicio]");
				ImGui::TextDisabled("• API Gráfica: OpenGL 4.6 Core Profile");
				ImGui::TextDisabled("• Doble Búfer (Double Buffer): Habilitado");
				ImGui::TextDisabled("• Profundidad Z-Buffer: 24 bits | Stencil: 8 bits");

				ImGui::EndTabItem();
			}

			// =========================================================================
			// CONFIGURACIÓN DEL MÓDULO RENDERER (Única fuente de verdad)
			// =========================================================================
			if (ImGui::BeginTabItem("Renderer"))
			{
				auto rnd = Engine::GetInstance().render;
				RenderSettings rs = rnd->GetSettings();
				bool settingsChanged = false;

				ImGui::SeparatorText("Pipeline OpenGL en Tiempo Real");
				settingsChanged |= ImGui::Checkbox("Depth Test (GL_DEPTH_TEST)", &rs.depthTest);
				settingsChanged |= ImGui::Checkbox("Face Culling (GL_CULL_FACE)", &rs.cullFace);
				settingsChanged |= ImGui::Checkbox("Iluminación Direccional (Shader Lighting)", &rs.lighting);
				static const char* shadingModes[] = { "Shaded", "Wireframe (GL_LINE)", "Shaded Wireframe" };
				int shadingIndex = (int)rs.shading;
				if (ImGui::Combo("Modo de Sombreado (Scene)", &shadingIndex, shadingModes, IM_ARRAYSIZE(shadingModes)))
				{
					rs.shading = (ShadingMode)shadingIndex;
					settingsChanged = true;
				}
				settingsChanged |= ImGui::Checkbox("Resaltar Selección", &rs.highlightSelection);

				// ColorEdit para seleccionar el color del outline en tiempo real
				if (rs.highlightSelection)
				{
					ImGui::Indent();
					settingsChanged |= ImGui::ColorEdit3("Color del Outline", glm::value_ptr(rs.outlineColor), ImGuiColorEditFlags_PickerHueWheel);
					ImGui::Unindent();
				}

				bool showDepth = rs.showDepthBuffer;
				if (ImGui::Checkbox("Show Z-Buffer Window", &showDepth))
				{
					rs.showDepthBuffer = showDepth;
					rnd->SetSettings(rs);
				}

				// Subapartado para la rejilla
				ImGui::Spacing();
				ImGui::SeparatorText("Grid");
				settingsChanged |= ImGui::Checkbox("Mostrar Rejilla (Plano XZ)", &rs.showGrid);
				settingsChanged |= ImGui::SliderFloat("Tamaño de celda", &rs.gridCellSize, 0.1f, 10.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
				settingsChanged |= ImGui::SliderFloat("Distancia de fundido", &rs.gridFadeScale, 0.25f, 4.0f, "x%.2f");

				ImGui::Spacing();
				ImGui::SeparatorText("Space Partitioning & Frustum Culling");
				settingsChanged |= ImGui::Checkbox("Frustum Culling en la vista Scene", &rs.editorFrustumCulling);
				settingsChanged |= ImGui::Checkbox("Evaluar Culling desde Main Camera en Scene", &rs.cullingPreview);
				ImGui::TextDisabled("El culling de la vista Game lo activa cada cámara en su Inspector.");

				Scene* scenePtr = Engine::GetInstance().scene.get();
				if (scenePtr)
				{
					static const char* partitionModes[] = {
						"Desactivado (Solo AABB directo)",
						"Octree (3D XYZ)"
					};
					int currentPartitionMode = scenePtr->IsUsingOctree() ? 1 : 0;
					if (ImGui::Combo("Estructura Activa", &currentPartitionMode, partitionModes, IM_ARRAYSIZE(partitionModes)))
					{
						scenePtr->SetUseOctree(currentPartitionMode == 1);
					}

					int maxObjs = scenePtr->GetTreeMaxObjects();
					int maxDepth = scenePtr->GetTreeMaxDepth();
					bool treeParamsChanged = false;
					treeParamsChanged |= ImGui::SliderInt("Máx. Objetos por Nodo", &maxObjs, 1, 10);
					ImGui::SetItemTooltip("Una hoja se divide al superar este número.\nLos objetos que cruzan la división de un nodo se quedan en él,\nasí que un nodo interno puede tener más.");
					treeParamsChanged |= ImGui::SliderInt("Profundidad Máxima", &maxDepth, 1, 8);
					if (treeParamsChanged)
					{
						scenePtr->SetTreeParameters(maxObjs, maxDepth);
					}
				}

				settingsChanged |= ImGui::Checkbox("Dibujar AABB (Verde: la ve la Main Camera | Rojo: no)", &rs.drawAABB);
				settingsChanged |= ImGui::Checkbox("Dibujar Caja de la Selección (Amarillo)", &rs.drawSelectedAABB);
				settingsChanged |= ImGui::Checkbox("Dibujar Octree (Cian)", &rs.drawOctree);
				settingsChanged |= ImGui::Checkbox("Dibujar Frustum Main Camera (Ámbar) y cámaras seleccionadas", &rs.drawFrustum);
				settingsChanged |= ImGui::Checkbox("Dibujar Rayo del Picking (Magenta)", &rs.drawPickRay);

				const CullingStats& cStats = rnd->GetStats().scene;
				const CullingStats& gStats = rnd->GetStats().game;
				ImGui::BulletText("Scene: %d mallas activas (Visibles: %d | Descartadas por Culling: %d)",
					cStats.totalMeshObjects, cStats.visibleObjects, cStats.culledObjects);
				ImGui::BulletText("Game: %d mallas activas (Visibles: %d | Descartadas por Culling: %d)",
					gStats.totalMeshObjects, gStats.visibleObjects, gStats.culledObjects);
				if (scenePtr)
				{
					const Octree& octree = scenePtr->GetOctree();
					ImGui::BulletText("Objetos Static en Árbol: %zu | Nodos Octree: %zu | Profundidad: %d",
						octree.GetObjectCount(), octree.GetNodeCount(), octree.GetDepthReached());
					ImGui::BulletText("Consulta del frustum: %d nodos visitados, %d objetos probados uno a uno",
						cStats.treeNodesVisited, cStats.treeObjectsTested);
					const PickStats& pick = scenePtr->GetLastPickStats();
					ImGui::BulletText("Último picking: %d candidatos, %d mallas, %d triángulos, %d nodos (%.3f ms)",
						pick.candidates, pick.meshesTested, pick.trianglesTested, pick.nodesVisited, pick.milliseconds);
				}

				ImGui::Spacing();
				ImGui::SeparatorText("Depuración de Normales");
				static const char* normalModes[] = {
					"Desactivado",
					"Por Vértice (Amarillo)",
					"Por Cara / Triángulo (Cian)",
					"Ambos (Vértice + Cara)"
				};
				int currentNormalsMode = (int)rs.normals;
				if (ImGui::Combo("Modo Normales", &currentNormalsMode, normalModes, IM_ARRAYSIZE(normalModes)))
				{
					rs.normals = (NormalsMode)currentNormalsMode;
					settingsChanged = true;
				}
				settingsChanged |= ImGui::Checkbox("Mostrar normales en toda la escena", &rs.normalsAllObjects);

				if (settingsChanged)
				{
					rnd->SetSettings(rs);
				}

				ImGui::Spacing();
				SDL_Color bg = rnd->GetBackgroundColor();
				float bgFloat[3] = { bg.r / 255.0f, bg.g / 255.0f, bg.b / 255.0f };
				if (ImGui::ColorEdit3("Color de Fondo (Clear Color)", bgFloat, ImGuiColorEditFlags_PickerHueWheel))
				{
					SDL_Color newBg = {
						(Uint8)(bgFloat[0] * 255.0f),
						(Uint8)(bgFloat[1] * 255.0f),
						(Uint8)(bgFloat[2] * 255.0f),
						255
					};
					rnd->SetBackgroundColor(newBg);
				}

				ImGui::Spacing();
				ImGui::SeparatorText("Estado del Framebuffer (FBO)");
				ImGui::BulletText("Resolución Viewport: %d x %d px", rnd->GetViewportWidth(), rnd->GetViewportHeight());
				ImGui::BulletText("ID Framebuffer (FBO): %u", rnd->GetFramebufferID());
				ImGui::BulletText("ID Textura Color: %u", rnd->GetSceneTexture());
				ImGui::BulletText("ID Renderbuffer (RBO): %u", rnd->GetRboID());
				ImGui::BulletText("Estado OpenGL: %s", rnd->IsFramebufferComplete() ? "GL_FRAMEBUFFER_COMPLETE" : "INCOMPLETO");

				ImGui::EndTabItem();
			}

			// =========================================================================
			// CONFIGURACIÓN DE CÁMARA DE EDITOR (CAMERA)
			// =========================================================================
			if (ImGui::BeginTabItem("Camera"))
			{
				Scene* scene = Engine::GetInstance().scene.get();
				GameObject* camObj = scene ? scene->GetEditorCameraObject() : nullptr;
				CameraComponent* cam = camObj ? camObj->GetComponent<CameraComponent>() : nullptr;

				if (cam)
				{
					ImGui::SeparatorText("Parámetros de Proyección");
					ImGui::SliderFloat("Campo de Visión (FOV)", &cam->fov, 10.0f, 120.0f, "%.1f deg");
					ImGui::DragFloat("Plano Cercano (Near)", &cam->nearPlane, 0.01f, 0.01f, 10.0f, "%.2f");
					EditorWidgets::WrapMouseWhileDragging();
					ImGui::DragFloat("Plano Lejano (Far)", &cam->farPlane, 1.0f, 10.0f, 2000.0f, "%.1f");
					EditorWidgets::WrapMouseWhileDragging();
					bool ortho = cam->IsOrthographic();
					if (ImGui::Checkbox("Ortográfica (Iso)", &ortho))
					{
						cam->SetOrthographic(ortho);
					}

					ImGui::Spacing();
					ImGui::SeparatorText("Navegación y Control");
					// La posición sale del pivote y de la distancia a él
					glm::vec3 pivot = cam->GetPivot();
					const bool pivotChanged = ImGui::DragFloat3("Pivote", glm::value_ptr(pivot), 0.1f);
					EditorWidgets::WrapMouseWhileDragging();
					if (pivotChanged)
					{
						cam->SetPivot(pivot);
					}
					const glm::vec3 position = cam->GetWorldPosition();
					ImGui::TextDisabled("Posición: (%.2f, %.2f, %.2f)", position.x, position.y, position.z);

					float speed = cam->GetMovementSpeed();
					if (ImGui::SliderFloat("Velocidad Movimiento", &speed, 0.05f, 500.0f, "%.2f u/s", ImGuiSliderFlags_Logarithmic))
					{
						cam->SetMovementSpeed(speed);
					}

					float sens = cam->GetMouseSensitivity();
					if (ImGui::SliderFloat("Sensibilidad Ratón", &sens, 0.01f, 1.0f, "%.2f"))
					{
						cam->SetMouseSensitivity(sens);
					}

					float orbitDist = cam->GetOrbitDistance();
					if (ImGui::SliderFloat("Distancia al Pivote", &orbitDist, 0.1f, 1000.0f, "%.1f", ImGuiSliderFlags_Logarithmic))
					{
						cam->SetOrbitDistance(orbitDist);
					}

					if (ImGui::Button("Restablecer Cámara"))
					{
						cam->ResetCamera();
					}
					if (scene && scene->GetSelected())
					{
						ImGui::SameLine();
						if (ImGui::Button("Enfocar Seleccionado (F)"))
						{
							cam->FocusOnObject(scene->GetSelected());
						}
					}
				}
				else
				{
					ImGui::TextDisabled("No hay cámara activa en la escena.");
				}

				ImGui::EndTabItem();
			}

			// =========================================================================
			// CONFIGURACIÓN DEL MÓDULO INPUT
			// =========================================================================
			if (ImGui::BeginTabItem("Input"))
			{
				auto inp = Engine::GetInstance().input;

				ImGui::SeparatorText("Ratón (Mouse)");
				ImGui::BulletText("Posición Pantalla: (%d, %d)", inp->GetMouseX(), inp->GetMouseY());
				ImGui::BulletText("Movimiento Delta: (%d, %d)", inp->GetMouseMotionX(), inp->GetMouseMotionY());
				ImGui::BulletText("Rueda / Scroll Delta: %.2f", inp->GetMouseScrollDelta());

				ImGui::Spacing();
				ImGui::Text("Botones del Ratón:");
				ImGui::SameLine();
				auto drawButtonBadge = [](const char* name, bool pressed) {
					if (pressed) {
						ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.7f, 0.3f, 1.0f));
						ImGui::SmallButton(name);
						ImGui::PopStyleColor();
					} else {
						ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.2f, 0.2f, 1.0f));
						ImGui::SmallButton(name);
						ImGui::PopStyleColor();
					}
					ImGui::SameLine();
				};

				drawButtonBadge("Izquierdo", inp->GetMouseButton(1) == KEY_REPEAT || inp->GetMouseButton(1) == KEY_DOWN);
				drawButtonBadge("Central", inp->GetMouseButton(2) == KEY_REPEAT || inp->GetMouseButton(2) == KEY_DOWN);
				drawButtonBadge("Derecho", inp->GetMouseButton(3) == KEY_REPEAT || inp->GetMouseButton(3) == KEY_DOWN);
				ImGui::NewLine();

				ImGui::Spacing();
				ImGui::SeparatorText("Mando / Gamepad");
				bool gpConnected = inp->IsGamepadConnected();
				ImGui::BulletText("Estado: %s", gpConnected ? "Conectado" : "No detectado");
				if (gpConnected)
				{
					ImGui::BulletText("Stick Izquierdo: (%.2f, %.2f)",
						inp->GetGamepadAxis(GAMEPAD_AXIS_LSTICK_X), inp->GetGamepadAxis(GAMEPAD_AXIS_LSTICK_Y));
					ImGui::BulletText("Stick Derecho: (%.2f, %.2f)",
						inp->GetGamepadAxis(GAMEPAD_AXIS_RSTICK_X), inp->GetGamepadAxis(GAMEPAD_AXIS_RSTICK_Y));
					ImGui::BulletText("Gatillos (LT / RT): (%.2f / %.2f)",
						inp->GetGamepadAxis(GAMEPAD_AXIS_LT), inp->GetGamepadAxis(GAMEPAD_AXIS_RT));
				}

				ImGui::EndTabItem();
			}

			// =========================================================================
			// CONFIGURACIÓN DEL MÓDULO TEXTURES (DEVIL / OPENGL)
			// =========================================================================
			if (ImGui::BeginTabItem("Textures"))
			{
				const auto& hw = Engine::GetInstance().GetHardwareMetrics();
				TextureManager* texMgr = Engine::GetInstance().textures.get();

				ImGui::SeparatorText("Subsistema DevIL & Caché GPU");
				ImGui::BulletText("Librería de Carga: Developer's Image Library (DevIL v%s)", hw.devilVersion.c_str());
				ImGui::BulletText("Formatos Compatibles: PNG, JPG, JPEG, DDS, TGA, BMP");
				// Las opciones de muestreo son de cada textura (su .meta) y se editan en el Inspector
				if (ResourceManager* resources = Engine::GetInstance().resources.get())
				{
					ImGui::BulletText("Texturas en VRAM: %zu (+ checkerboard y missing)", resources->GetLoadedCount(ResourceType::Texture));
					ImGui::BulletText("Mallas en memoria: %zu", resources->GetLoadedCount(ResourceType::Mesh));
					ImGui::BulletText("Memoria de recursos: %.2f MB", resources->GetTotalMemoryUsage() / (1024.0 * 1024.0));
				}
				(void)texMgr;

				ImGui::EndTabItem();
			}

			// =========================================================================
			// CONFIGURACIÓN DEL MÓDULO AUDIO
			// =========================================================================
			if (ImGui::BeginTabItem("Audio"))
			{
				auto aud = Engine::GetInstance().audio;

				ImGui::SeparatorText("Volúmenes Maestros en Tiempo Real");

				float musicVol = aud->GetMusicVolume();
				if (ImGui::SliderFloat("Volumen Música", &musicVol, 0.0f, 1.0f, "%.2f (%.0f%%)"))
				{
					aud->SetMusicVolume(musicVol);
				}

				float sfxVol = aud->GetSFXVolume();
				if (ImGui::SliderFloat("Volumen Efectos (SFX)", &sfxVol, 0.0f, 1.0f, "%.2f (%.0f%%)"))
				{
					aud->SetSFXVolume(sfxVol);
				}

				ImGui::Spacing();
				ImGui::SeparatorText("Dispositivo de Salida de Audio");
				ImGui::BulletText("Driver de Audio: SDL3 Audio Subsystem");
				ImGui::BulletText("Estado: Inicializado correctamente");

				ImGui::EndTabItem();
			}

			// =========================================================================
			// 8. INFORMACIÓN DEL SISTEMA, HARDWARE Y VERSIONES (Cacheadas)
			// =========================================================================
			if (ImGui::BeginTabItem("Hardware"))
			{
				const auto& hw = Engine::GetInstance().GetHardwareMetrics();
				const auto& perf = Engine::GetInstance().GetPerformanceData();

				// CPU
				ImGui::SeparatorText("Procesador (CPU)");
				ImGui::BulletText("Núcleos Lógicos: %d", hw.cpuCores);
				ImGui::BulletText("Memoria RAM del Sistema: %d MB (%.1f GB)", hw.systemRamMB, hw.systemRamMB / 1024.0f);
				ImGui::BulletText("Tamaño Línea Caché L1/L2: %d bytes", hw.cpuCacheLineSize);

				ImGui::Text("Conjuntos de Instrucciones:");
				ImGui::SameLine();
				auto drawInstructionBadge = [](const char* name, bool supported) {
					if (supported) {
						ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.4f, 1.0f), "[%s]", name);
						ImGui::SameLine();
					}
				};
				drawInstructionBadge("AVX", hw.hasAVX);
				drawInstructionBadge("AVX2", hw.hasAVX2);
				drawInstructionBadge("AVX512", hw.hasAVX512);
				drawInstructionBadge("SSE", hw.hasSSE);
				drawInstructionBadge("SSE2", hw.hasSSE2);
				drawInstructionBadge("SSE3", hw.hasSSE3);
				drawInstructionBadge("SSE4.1", hw.hasSSE41);
				drawInstructionBadge("SSE4.2", hw.hasSSE42);
				ImGui::NewLine();

				// GPU
				ImGui::Spacing();
				ImGui::SeparatorText("Tarjeta Gráfica (GPU)");
				ImGui::BulletText("Fabricante (Vendor): %s", hw.gpuVendor.c_str());
				ImGui::BulletText("Modelo / Renderizador: %s", hw.gpuRenderer.c_str());
				ImGui::BulletText("Versión Driver OpenGL: %s", hw.gpuVersion.c_str());
				ImGui::BulletText("Versión de Shading (GLSL): %s", hw.glslVersion.c_str());
				ImGui::BulletText("Tamaño Máx. de Textura: %d x %d px", hw.maxTextureSize, hw.maxTextureSize);
				ImGui::BulletText("Tamaño Máx. de Viewport: %d x %d px", hw.maxViewportDims[0], hw.maxViewportDims[1]);

				// Memoria (RAM y VRAM)
				ImGui::Spacing();
				ImGui::SeparatorText("Consumo de Memoria (RAM y VRAM)");
				ImGui::BulletText("RAM del Proceso (Working Set): %zu MB (Pico: %zu MB)", perf.processMemoryMB, perf.processPeakMemoryMB);
				ImGui::BulletText("RAM Privada del Proceso: %zu MB", perf.processPrivateMemoryMB);
				ImGui::BulletText("Historial de Deshacer: %.1f MB (Tope: %.0f MB)",
					(double)undo.GetSnapshotBytes() / (1024.0 * 1024.0), (double)UndoSystem::MAX_SNAPSHOT_BYTES / (1024.0 * 1024.0));
				ImGui::BulletText("Última Copia de la Escena (Deshacer): %.2f ms", undo.GetLastCaptureMs());
				if (hw.vramTotalMB > 0)
				{
					int vramUsed = std::max(0, hw.vramTotalMB - hw.vramAvailableMB);
					ImGui::BulletText("VRAM Dedicada Total: %d MB", hw.vramTotalMB);
					ImGui::BulletText("VRAM Disponible: %d MB (En uso aprox.: %d MB)", hw.vramAvailableMB, vramUsed);
				}
				else
				{
					ImGui::BulletText("VRAM: No reportada por el driver actual (sin extensión NVX/ATI)");
				}

				// Software y Bibliotecas
				ImGui::Spacing();
				ImGui::SeparatorText("Versiones Activas de Software");
				ImGui::BulletText("Sistema Operativo: %s", hw.osPlatform.c_str());
				ImGui::BulletText("SDL3: v%s", hw.sdlVersion.c_str());
				ImGui::BulletText("OpenGL: %s", hw.openglVersion.c_str());
				ImGui::BulletText("DevIL: v%s", hw.devilVersion.c_str());
				ImGui::BulletText("Assimp: v%s", hw.assimpVersion.c_str());
				ImGui::BulletText("Dear ImGui: v%s", hw.imguiVersion.c_str());

				ImGui::EndTabItem();
			}

			ImGui::EndTabBar();
		}
	}
	ImGui::End();
}

void ModuleUI::DrawDepthBufferPanel()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	Render* render = Engine::GetInstance().render.get();
	if (!render) return;

	RenderSettings rs = render->GetSettings();
	if (!rs.showDepthBuffer) return;

	bool open = rs.showDepthBuffer;
	if (ImGui::Begin(ICON_FA_LAYER_GROUP "  Z-Buffer###Z-Buffer Visualizer", &open))
	{
		unsigned int depthTexture = render->GetDepthTexture();

		if (depthTexture != 0)
		{
			ImVec2 availSize = ImGui::GetContentRegionAvail();
			if (availSize.x < 50.0f) availSize.x = 200.0f; // Fallback width
			if (availSize.y < 50.0f) availSize.y = 100.0f; // Fallback height
			
			// Draw the depth buffer texture (Invert UVs on Y axis for OpenGL)
			ImGui::Image((ImTextureID)(intptr_t)depthTexture, availSize, ImVec2(0, 1), ImVec2(1, 0));			
		}
		else
		{
			ImGui::TextDisabled("Depth texture ID is 0 (Not initialized).");
		}
	}
	ImGui::End();

	// Cerrada con la X: se guarda en los ajustes del render
	if (!open)
	{
		rs.showDepthBuffer = false;
		render->SetSettings(rs);
	}
}
