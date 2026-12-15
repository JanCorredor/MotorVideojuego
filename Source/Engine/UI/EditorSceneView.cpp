// Ventanas Scene y Game del editor
#include "ModuleUI.h"
#include "EditorDragDrop.h"
#include "EditorIcons.h"
#include "EditorWidgets.h"
#include "../Engine.h"
#include "../Input/Input.h"
#include "../Render/Render.h"
#include "../Scene/Scene.h"
#include "../Scene/GameObjects/GameObject.h"
#include "../Scene/GameObjects/Components/CameraComponent.h"
#include "../Scene/GameObjects/Components/TransformComponent.h"
#include "../Scene/GameObjects/Components/MeshComponent.h"
#include "../Scene/GameObjects/Components/MaterialComponent.h"
#include "../ResourceManagement/ResourceManager.h"
#include "../ResourceManagement/Importers/ImporterManager.h"
#include "../../Utils/Log.h"

#include <imgui.h>
#include <ImGuizmo.h>

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <cstdio>

#ifdef _DEBUG
	#include <tracy/Tracy.hpp>
#endif

using EditorWidgets::FlatButton;
using EditorWidgets::IconTooltip;

namespace
{
	// Cámara cuyo icono está bajo el ratón (se calcula al dibujar los iconos)
	GameObject* hoveredSceneIcon = nullptr;

	// Todos los GameObjects bajo 'node'
	void ForEachObject(GameObject* node, const std::function<void(GameObject*)>& callback)
	{
		if (node == nullptr) return;
		for (GameObject* child : node->GetChildren())
		{
			callback(child);
			ForEachObject(child, callback);
		}
	}

	// Ventana hija dibujada encima de la imagen de la escena
	bool BeginOverlay(const char* id, const ImVec2& screenPos, const ImVec2& size, float alpha = 0.92f)
	{
		ImGui::SetCursorScreenPos(screenPos);
		ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.16f, 0.16f, 0.16f, alpha));
		ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.10f, 0.10f, 0.10f, 1.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 4.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(3.0f, 3.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, 2.0f));
		return ImGui::BeginChild(id, size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
			ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings);
	}

	void EndOverlay()
	{
		ImGui::EndChild();
		ImGui::PopStyleVar(3);
		ImGui::PopStyleColor(2);
	}
}

void ModuleUI::DrawScenePanel()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	Render* render = Engine::GetInstance().render.get();
	Scene* scene = Engine::GetInstance().scene.get();
	GameObject* editorCamera = scene ? scene->GetEditorCameraObject() : nullptr;
	CameraComponent* camComp = editorCamera ? editorCamera->GetComponent<CameraComponent>() : nullptr;

	// El estado del gizmo y de los iconos se recalcula cada frame: si no se dibujan, no pueden quedarse enganchados
	gizmoHovered = gizmoInUse = false;
	hoveredSceneIcon = nullptr;

	const auto hideView = [&]()
	{
		if (render) render->SetViewportVisible(false);
		if (camComp)
		{
			camComp->SetViewportHovered(false);
			camComp->SetGizmoState(false, false);
		}
		if (gizmoWasInUse)
		{
			undo.EndTransform();
			gizmoWasInUse = false;
			gizmoStartWorld.clear();
		}
		marqueePending = marqueeActive = false;
	};

	if (!showScene)
	{
		hideView();
		return;
	}

	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	const bool visible = ImGui::Begin(EditorWindows::SCENE, &showScene, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
	ImGui::PopStyleVar();
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
	{
		sceneOrHierarchyFocused = true;
	}

	if (!visible || render == nullptr || scene == nullptr || camComp == nullptr)
	{
		hideView();
		ImGui::End();
		return;
	}
	render->SetViewportVisible(true);

	DrawSceneToolbar(camComp);

	const ImVec2 imagePos = ImGui::GetCursorScreenPos();
	ImVec2 imageSize = ImGui::GetContentRegionAvail();
	imageSize.x = std::max(imageSize.x, 1.0f);
	imageSize.y = std::max(imageSize.y, 1.0f);
	render->SetViewportSize((int)imageSize.x, (int)imageSize.y);
	camComp->SetHandToolActive(currentTool == Tool::View);

	bool imageHovered = false;
	const unsigned int sceneTexture = render->GetSceneTexture();
	if (sceneTexture != 0)
	{
		ImGui::Image((ImTextureID)(intptr_t)sceneTexture, imageSize, ImVec2(0, 1), ImVec2(1, 0));
		// Solo la imagen: encima de un overlay (ventana hija) no cuenta como escena
		imageHovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(imagePos, ImVec2(imagePos.x + imageSize.x, imagePos.y + imageSize.y));
		HandleSceneAssetDrop(imagePos, imageSize, camComp); // la imagen tiene que ser el último elemento

		DrawSceneIcons(imagePos, imageSize, camComp);
		DrawTransformGizmo(imagePos, imageSize, camComp);
		HandleSceneSelection(imagePos, imageSize, camComp, imageHovered);
		DrawSceneOverlays(imagePos, imageSize, camComp);
		DrawToolsOverlay(imagePos);
		DrawOrientationGizmo(imagePos, imageSize, camComp);
	}

	// La cámara lee este estado en su próximo Update
	camComp->SetGizmoState(gizmoHovered, gizmoInUse);
	const bool mouseDisabledForCamera = (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NoMouse) != 0;
	if (camComp->IsControllingCamera())
	{
		ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
		camComp->SetViewportHovered(true);
	}
	else if (mouseDisabledForCamera)
	{
		camComp->SetViewportHovered(true);
	}
	else
	{
		camComp->SetViewportHovered(imageHovered && !marqueeActive);
	}

	// Herramienta Vista: cursor de mano sobre la imagen
	if (imageHovered && currentTool == Tool::View && !camComp->IsControllingCamera())
	{
		ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
	}

	ImGui::End();
}

bool ModuleUI::WorldToScreen(const glm::vec3& world, const glm::mat4& viewProjection, const ImVec2& imagePos, const ImVec2& imageSize, ImVec2& out) const
{
	const glm::vec4 clip = viewProjection * glm::vec4(world, 1.0f);
	if (clip.w <= 1e-5f) return false;
	const glm::vec3 ndc = glm::vec3(clip) / clip.w;
	out.x = imagePos.x + (ndc.x * 0.5f + 0.5f) * imageSize.x;
	out.y = imagePos.y + (1.0f - (ndc.y * 0.5f + 0.5f)) * imageSize.y;
	return ndc.z >= -1.0f && ndc.z <= 1.0f;
}

// Barra superior de Scene: pivote, ejes y pasos del gizmo a la izquierda; dibujo, cámara, gizmos y estadísticas a la derecha
void ModuleUI::DrawSceneToolbar(CameraComponent* camera)
{
	Render* render = Engine::GetInstance().render.get();
	Scene* scene = Engine::GetInstance().scene.get();
	if (render == nullptr || scene == nullptr || camera == nullptr) return;

	ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorPalette::PANEL_TOOLBAR);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f, 2.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 2.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, 2.0f));
	ImGui::BeginChild("SceneToolbar", ImVec2(0.0f, ImGui::GetFrameHeight() + 4.0f), ImGuiChildFlags_AlwaysUseWindowPadding,
		ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

	const char* pivotLabel = (pivotMode == PivotMode::Pivot) ? ICON_FA_LOCATION_CROSSHAIRS " Pivot " ICON_FA_CARET_DOWN "###PivotMode" : ICON_FA_CIRCLE_DOT " Center " ICON_FA_CARET_DOWN "###PivotMode";
	if (FlatButton(pivotLabel)) ImGui::OpenPopup("PivotModePopup");
	IconTooltip("Origen del gizmo (Z)\n  Pivot: el del objeto activo\n  Center: el centro de la selección");
	if (ImGui::BeginPopup("PivotModePopup"))
	{
		if (ImGui::MenuItem("Pivot", nullptr, pivotMode == PivotMode::Pivot)) pivotMode = PivotMode::Pivot;
		if (ImGui::MenuItem("Center", nullptr, pivotMode == PivotMode::Center)) pivotMode = PivotMode::Center;
		ImGui::EndPopup();
	}

	ImGui::SameLine();
	const char* spaceLabel = (gizmoSpace == GizmoSpace::Local) ? ICON_FA_CUBE " Local " ICON_FA_CARET_DOWN "###GizmoSpace" : ICON_FA_GLOBE " Global " ICON_FA_CARET_DOWN "###GizmoSpace";
	if (FlatButton(spaceLabel)) ImGui::OpenPopup("GizmoSpacePopup");
	IconTooltip("Ejes del gizmo (X)\n  Local: los del objeto\n  Global: los del mundo\nEscalar usa siempre los del objeto");
	if (ImGui::BeginPopup("GizmoSpacePopup"))
	{
		if (ImGui::MenuItem("Global", nullptr, gizmoSpace == GizmoSpace::World)) gizmoSpace = GizmoSpace::World;
		if (ImGui::MenuItem("Local", nullptr, gizmoSpace == GizmoSpace::Local)) gizmoSpace = GizmoSpace::Local;
		ImGui::EndPopup();
	}

	ImGui::SameLine();
	if (FlatButton(ICON_FA_MAGNET " " ICON_FA_CARET_DOWN "###SnapSettings")) ImGui::OpenPopup("SnapPopup");
	IconTooltip("Pasos del gizmo: mantener Ctrl mientras se arrastra");
	if (ImGui::BeginPopup("SnapPopup"))
	{
		ImGui::TextDisabled("Pasos con Ctrl pulsado");
		ImGui::SetNextItemWidth(120.0f);
		ImGui::DragFloat("Mover", &snapMove, 0.01f, 0.001f, 100.0f, "%.3g");
		EditorWidgets::WrapMouseWhileDragging();
		ImGui::SetNextItemWidth(120.0f);
		ImGui::DragFloat("Rotar", &snapRotate, 0.5f, 0.1f, 180.0f, "%.3g");
		EditorWidgets::WrapMouseWhileDragging();
		ImGui::SetNextItemWidth(120.0f);
		ImGui::DragFloat("Escalar", &snapScale, 0.01f, 0.001f, 10.0f, "%.3g");
		EditorWidgets::WrapMouseWhileDragging();
		if (ImGui::Button("Restablecer")) { snapMove = 0.25f; snapRotate = 15.0f; snapScale = 0.1f; }
		ImGui::EndPopup();
	}

	// Derecha
	RenderSettings rs = render->GetSettings();
	const char* shadingNames[] = { "Shaded", "Wireframe", "Shaded Wireframe" };
	const int shadingIndex = static_cast<int>(rs.shading);
	const std::string shadingLabel = std::string(ICON_FA_CIRCLE_HALF_STROKE " ") + shadingNames[shadingIndex] + " " ICON_FA_CARET_DOWN "###ShadingMode";
	const float rightWidth = ImGui::CalcTextSize(shadingLabel.c_str(), nullptr, true).x + 200.0f;
	ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 8.0f, ImGui::GetWindowWidth() - rightWidth));

	if (FlatButton(shadingLabel.c_str())) ImGui::OpenPopup("ShadingPopup");
	IconTooltip("Modo de dibujo");
	if (ImGui::BeginPopup("ShadingPopup"))
	{
		for (int i = 0; i < 3; ++i)
		{
			if (ImGui::MenuItem(shadingNames[i], nullptr, shadingIndex == i))
			{
				rs.shading = static_cast<ShadingMode>(i);
				render->SetSettings(rs);
			}
		}
		ImGui::Separator();
		bool lighting = rs.lighting;
		if (ImGui::MenuItem("Iluminación", nullptr, &lighting))
		{
			rs.lighting = lighting;
			render->SetSettings(rs);
		}
		ImGui::EndPopup();
	}

	ImGui::SameLine();
	if (FlatButton(ICON_FA_VIDEO " " ICON_FA_CARET_DOWN "###SceneCameraButton")) ImGui::OpenPopup("SceneCameraPopup");
	IconTooltip("Cámara del editor");
	if (ImGui::BeginPopup("SceneCameraPopup"))
	{
		ImGui::SeparatorText("Cámara del editor");
		ImGui::SetNextItemWidth(160.0f);
		ImGui::SliderFloat("FOV", &camera->fov, 10.0f, 120.0f, "%.0f");
		bool ortho = camera->IsOrthographic();
		if (ImGui::Checkbox("Ortográfica (Iso)", &ortho)) camera->SetOrthographic(ortho);
		ImGui::SetNextItemWidth(160.0f);
		ImGui::DragFloat("Near", &camera->nearPlane, 0.01f, 0.01f, 10.0f, "%.2f");
		EditorWidgets::WrapMouseWhileDragging();
		ImGui::SetNextItemWidth(160.0f);
		ImGui::DragFloat("Far", &camera->farPlane, 1.0f, 10.0f, 10000.0f, "%.0f");
		EditorWidgets::WrapMouseWhileDragging();
		float speed = camera->GetMovementSpeed();
		ImGui::SetNextItemWidth(160.0f);
		if (ImGui::SliderFloat("Velocidad", &speed, 0.05f, 500.0f, "%.2f", ImGuiSliderFlags_Logarithmic)) camera->SetMovementSpeed(speed);
		if (ImGui::Button("Restablecer cámara")) camera->ResetCamera();
		ImGui::EndPopup();
	}

	ImGui::SameLine();
	if (FlatButton(ICON_FA_EYE " Gizmos " ICON_FA_CARET_DOWN "###SceneGizmosButton")) ImGui::OpenPopup("SceneGizmosPopup");
	if (ImGui::BeginPopup("SceneGizmosPopup"))
	{
		bool changed = false;
		ImGui::SeparatorText("Rejilla");
		changed |= ImGui::Checkbox("Rejilla", &rs.showGrid);
		ImGui::SetNextItemWidth(140.0f);
		changed |= ImGui::SliderFloat("Tamaño de celda", &rs.gridCellSize, 0.1f, 10.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
		ImGui::SetNextItemWidth(140.0f);
		changed |= ImGui::SliderFloat("Distancia de fundido", &rs.gridFadeScale, 0.25f, 4.0f, "x%.2f");
		ImGui::SeparatorText("Selección");
		changed |= ImGui::Checkbox("Contorno", &rs.highlightSelection);
		changed |= ImGui::Checkbox("Caja de la selección (amarillo)", &rs.drawSelectedAABB);
		ImGui::SeparatorText("Culling");
		changed |= ImGui::Checkbox("Culling con la cámara del editor", &rs.editorFrustumCulling);
		changed |= ImGui::Checkbox("Culling de la Main Camera en Scene", &rs.cullingPreview);
		bool useOctree = scene->IsUsingOctree();
		if (ImGui::Checkbox("Octree (objetos Static)", &useOctree)) scene->SetUseOctree(useOctree);
		ImGui::SeparatorText("Depuración");
		changed |= ImGui::Checkbox("AABB (verde: la ve la Main Camera | rojo: no)", &rs.drawAABB);
		changed |= ImGui::Checkbox("Frustum de la Main Camera", &rs.drawFrustum);
		changed |= ImGui::Checkbox("Nodos del Octree", &rs.drawOctree);
		changed |= ImGui::Checkbox("Rayo del picking", &rs.drawPickRay);
		if (changed) render->SetSettings(rs);
		ImGui::EndPopup();
	}

	ImGui::SameLine();
	if (FlatButton(ICON_FA_CHART_SIMPLE "###SceneStats", ImVec2(0, 0), sceneShowStats)) sceneShowStats = !sceneShowStats;
	IconTooltip("Estadísticas");

	ImGui::EndChild();
	ImGui::PopStyleVar(3);
	ImGui::PopStyleColor();
}

// Herramientas en vertical, arriba a la izquierda de la imagen
void ModuleUI::DrawToolsOverlay(const ImVec2& imagePos)
{
	const float buttonSize = ImGui::GetFrameHeight() + 6.0f;
	const ImVec2 size(buttonSize + 8.0f, buttonSize * 5.0f + 2.0f * 4.0f + 8.0f);
	if (BeginOverlay("##ToolsOverlay", ImVec2(imagePos.x + 8.0f, imagePos.y + 8.0f), size))
	{
		static const char* icons[] = { ICON_FA_HAND, ICON_FA_ARROWS_UP_DOWN_LEFT_RIGHT, ICON_FA_ARROWS_ROTATE, ICON_FA_UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER, ICON_FA_VECTOR_SQUARE };
		static const char* tips[] = { "Vista (Q): clic izquierdo = pan", "Mover (W)", "Rotar (E)", "Escalar (R)", "Mover, rotar y escalar (Y)" };
		for (int i = 0; i < 5; ++i)
		{
			ImGui::PushID(i);
			if (FlatButton(icons[i], ImVec2(buttonSize, buttonSize), static_cast<int>(currentTool) == i)) currentTool = static_cast<Tool>(i);
			IconTooltip(tips[i]);
			ImGui::PopID();
		}
	}
	EndOverlay();
}

// Gizmo de orientación arriba a la derecha: un eje alinea la vista (isométrica); el centro alterna Persp / Iso
void ModuleUI::DrawOrientationGizmo(const ImVec2& imagePos, const ImVec2& imageSize, CameraComponent* camera)
{
	const float gizmoSize = 96.0f;
	const float labelHeight = ImGui::GetFrameHeight();
	const ImVec2 overlayPos(imagePos.x + imageSize.x - gizmoSize - 10.0f, imagePos.y + 8.0f);

	ImGui::SetCursorScreenPos(overlayPos);
	ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
	ImGui::BeginChild("##OrientationGizmo", ImVec2(gizmoSize, gizmoSize + labelHeight), ImGuiChildFlags_None,
		ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);

	ImDrawList* drawList = ImGui::GetWindowDrawList();
	const ImVec2 center(overlayPos.x + gizmoSize * 0.5f, overlayPos.y + gizmoSize * 0.5f);
	const float radius = gizmoSize * 0.34f;
	const ImVec2 mouse = ImGui::GetMousePos();
	const bool windowHovered = ImGui::IsWindowHovered();

	// Dirección en pantalla de cada eje del mundo
	const glm::mat3 viewRotation = glm::mat3(camera->GetViewMatrix());
	struct AxisHandle
	{
		glm::vec3 axis;
		ImVec2 screen;
		float depth;
		ImU32 color;
		const char* label;
		bool positive;
	};
	const ImU32 colors[3] = { IM_COL32(219, 62, 29, 255), IM_COL32(154, 220, 46, 255), IM_COL32(58, 122, 248, 255) };
	const char* labels[3] = { "x", "y", "z" };
	AxisHandle handles[6];
	for (int i = 0; i < 3; ++i)
	{
		for (int s = 0; s < 2; ++s)
		{
			glm::vec3 axis(0.0f);
			axis[i] = (s == 0) ? 1.0f : -1.0f;
			const glm::vec3 v = viewRotation * axis;
			AxisHandle& h = handles[i * 2 + s];
			h.axis = axis;
			h.screen = ImVec2(center.x + v.x * radius, center.y - v.y * radius);
			h.depth = v.z; // > 0: hacia la cámara
			h.color = (s == 0) ? colors[i] : IM_COL32(170, 170, 170, 255);
			h.label = labels[i];
			h.positive = (s == 0);
		}
	}

	// Eje bajo el ratón (el más cercano a la cámara si se solapan)
	int hovered = -1;
	float bestDepth = -FLT_MAX;
	if (windowHovered)
	{
		for (int i = 0; i < 6; ++i)
		{
			// Un eje que apunta a la cámara cae sobre el cubo central: ahí manda el cubo
			const float ox = handles[i].screen.x - center.x;
			const float oy = handles[i].screen.y - center.y;
			if (ox * ox + oy * oy < 8.0f * 8.0f) continue;
			const float dx = mouse.x - handles[i].screen.x;
			const float dy = mouse.y - handles[i].screen.y;
			if (dx * dx + dy * dy <= 10.0f * 10.0f && handles[i].depth > bestDepth)
			{
				bestDepth = handles[i].depth;
				hovered = i;
			}
		}
	}
	const bool centerHovered = windowHovered && hovered < 0 && std::abs(mouse.x - center.x) < 9.0f && std::abs(mouse.y - center.y) < 9.0f;

	// De lejos a cerca
	int order[6] = { 0, 1, 2, 3, 4, 5 };
	std::sort(order, order + 6, [&](int a, int b) { return handles[a].depth < handles[b].depth; });

	bool centerDrawn = false;
	const auto drawCenter = [&]()
	{
		const ImU32 cubeColor = centerHovered ? IM_COL32(255, 255, 255, 255) : IM_COL32(200, 200, 200, 255);
		drawList->AddRectFilled(ImVec2(center.x - 7.0f, center.y - 7.0f), ImVec2(center.x + 7.0f, center.y + 7.0f), cubeColor, 2.0f);
		drawList->AddRect(ImVec2(center.x - 7.0f, center.y - 7.0f), ImVec2(center.x + 7.0f, center.y + 7.0f), IM_COL32(60, 60, 60, 255), 2.0f);
		centerDrawn = true;
	};

	for (int k = 0; k < 6; ++k)
	{
		const AxisHandle& h = handles[order[k]];
		if (!centerDrawn && h.depth > 0.0f) drawCenter();
		const ImU32 color = (order[k] == hovered) ? IM_COL32(255, 235, 60, 255) : h.color;
		if (h.positive)
		{
			drawList->AddLine(center, h.screen, color, 3.0f);
			drawList->AddCircleFilled(h.screen, 8.5f, color);
			const ImVec2 textSize = ImGui::CalcTextSize(h.label);
			drawList->AddText(ImVec2(h.screen.x - textSize.x * 0.5f, h.screen.y - textSize.y * 0.5f - 1.0f), IM_COL32(20, 20, 20, 255), h.label);
		}
		else
		{
			drawList->AddCircleFilled(h.screen, 6.5f, color);
		}
	}
	if (!centerDrawn) drawCenter();

	if (windowHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		if (hovered >= 0)
		{
			camera->AlignViewToAxis(handles[hovered].axis);
			camera->SetOrthographic(true);
		}
		else if (centerHovered)
		{
			camera->SetOrthographic(!camera->IsOrthographic());
		}
	}

	// Etiqueta: Persp, Iso o el nombre de la vista alineada
	const char* viewName = nullptr;
	if (camera->IsOrthographic())
	{
		const glm::vec3 f = camera->GetFront();
		if (f.x < -0.999f) viewName = "Derecha";
		else if (f.x > 0.999f) viewName = "Izquierda";
		else if (f.y < -0.999f) viewName = "Arriba";
		else if (f.y > 0.999f) viewName = "Abajo";
		else if (f.z < -0.999f) viewName = "Delante";
		else if (f.z > 0.999f) viewName = "Detrás";
	}
	const std::string label = camera->IsOrthographic() ? std::string(ICON_FA_BARS " ") + (viewName ? viewName : "Iso") : std::string(ICON_FA_ANGLE_LEFT " Persp");
	ImGui::SetCursorScreenPos(ImVec2(overlayPos.x, overlayPos.y + gizmoSize - 4.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.5f, 0.5f));
	if (FlatButton((label + "###ProjectionLabel").c_str(), ImVec2(gizmoSize, labelHeight)))
	{
		camera->SetOrthographic(!camera->IsOrthographic());
	}
	ImGui::PopStyleVar();
	IconTooltip("Clic: alterna perspectiva e isométrica");

	if (hovered >= 0 || centerHovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

	ImGui::EndChild();
	ImGui::PopStyleVar();
	ImGui::PopStyleColor();
}

// Iconos de las cámaras de la escena: se seleccionan con un clic
void ModuleUI::DrawSceneIcons(const ImVec2& imagePos, const ImVec2& imageSize, CameraComponent* camera)
{
	Scene* scene = Engine::GetInstance().scene.get();
	if (scene == nullptr) return;

	const float aspect = imageSize.x / imageSize.y;
	const glm::mat4 viewProjection = camera->GetProjectionMatrix(aspect) * camera->GetViewMatrix();
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	const ImVec2 mouse = ImGui::GetMousePos();
	const bool canHover = ImGui::IsWindowHovered() && !camera->IsControllingCamera();

	ImGui::PushClipRect(imagePos, ImVec2(imagePos.x + imageSize.x, imagePos.y + imageSize.y), true);
	ForEachObject(scene->GetRoot(), [&](GameObject* object)
	{
		if (!object->IsActiveInHierarchy() || object->GetComponent<CameraComponent>() == nullptr) return;
		ImVec2 screen;
		if (!WorldToScreen(glm::vec3(object->GetWorldMatrix()[3]), viewProjection, imagePos, imageSize, screen)) return;

		const float r = 11.0f;
		const bool hovered = canHover && std::abs(mouse.x - screen.x) < r && std::abs(mouse.y - screen.y) < r;
		if (hovered) hoveredSceneIcon = object;
		const bool selected = scene->IsSelected(object);
		const ImU32 bg = selected ? IM_COL32(44, 93, 135, 230) : (hovered ? IM_COL32(80, 80, 80, 230) : IM_COL32(40, 40, 40, 200));
		drawList->AddCircleFilled(screen, r, bg);
		drawList->AddCircle(screen, r, IM_COL32(20, 20, 20, 255));
		const ImVec2 textSize = ImGui::CalcTextSize(ICON_FA_VIDEO);
		drawList->AddText(ImVec2(screen.x - textSize.x * 0.5f, screen.y - textSize.y * 0.5f), IM_COL32(230, 230, 230, 255), ICON_FA_VIDEO);
	});
	ImGui::PopClipRect();
}

// Avisos sobre la imagen: velocidad de vuelo, navegación en curso y estadísticas
void ModuleUI::DrawSceneOverlays(const ImVec2& imagePos, const ImVec2& imageSize, CameraComponent* camera)
{
	ImDrawList* drawList = ImGui::GetWindowDrawList();

	// Velocidad de vuelo (rueda con el clic derecho pulsado)
	if (camera->GetSpeedOverlayTime() > 0.0f)
	{
		char text[48];
		snprintf(text, sizeof(text), "Velocidad: %.2f", camera->GetMovementSpeed());
		const float alpha = std::min(1.0f, camera->GetSpeedOverlayTime() * 2.0f);
		const ImVec2 textSize = ImGui::CalcTextSize(text);
		// Arriba en el centro: abajo lo tapaba el aviso de navegación en vistas pequeñas
		const ImVec2 textPos(imagePos.x + (imageSize.x - textSize.x) * 0.5f, imagePos.y + 12.0f);
		drawList->AddRectFilled(ImVec2(textPos.x - 8.0f, textPos.y - 4.0f), ImVec2(textPos.x + textSize.x + 8.0f, textPos.y + textSize.y + 4.0f),
			IM_COL32(20, 20, 20, (int)(190 * alpha)), 4.0f);
		drawList->AddText(textPos, IM_COL32(255, 255, 255, (int)(255 * alpha)), text);
	}

	// Navegación en curso (el cursor está oculto mientras dura)
	const char* navText = nullptr;
	switch (camera->GetNavMode())
	{
	case CameraComponent::NavMode::Fly:   navText = ICON_FA_PLANE " Vuelo: WASD / QE, Shift x2, rueda = velocidad"; break;
	case CameraComponent::NavMode::Orbit: navText = ICON_FA_ARROWS_ROTATE " Órbita alrededor del pivote"; break;
	case CameraComponent::NavMode::Pan:   navText = ICON_FA_HAND " Pan, Shift x2"; break;
	case CameraComponent::NavMode::Zoom:  navText = ICON_FA_MAGNIFYING_GLASS " Zoom hacia el pivote"; break;
	default: break;
	}
	if (navText != nullptr)
	{
		const ImVec2 textSize = ImGui::CalcTextSize(navText);
		const ImVec2 pos(imagePos.x + 12.0f, imagePos.y + imageSize.y - textSize.y - 12.0f);
		drawList->AddRectFilled(ImVec2(pos.x - 8.0f, pos.y - 4.0f), ImVec2(pos.x + textSize.x + 8.0f, pos.y + textSize.y + 4.0f), IM_COL32(20, 20, 20, 200), 4.0f);
		drawList->AddText(pos, IM_COL32(235, 235, 235, 255), navText);
	}

	// Estadísticas (botón de la barra)
	if (sceneShowStats)
	{
		Render* render = Engine::GetInstance().render.get();
		Scene* scene = Engine::GetInstance().scene.get();
		if (render == nullptr || scene == nullptr) return;
		const CullingStats& stats = render->GetStats().scene;
		const PerformanceData& perf = Engine::GetInstance().GetPerformanceData();

		char lines[512];
		snprintf(lines, sizeof(lines),
			"Estadísticas\n"
			"FPS: %.0f  (%.2f ms)\n"
			"Visibles: %d / %d (descartadas: %d)\n"
			"Nodos del Octree visitados: %d\n"
			"Objetos Static probados: %d\n"
			"Seleccionados: %zu\n"
			"Cámara: %s",
			perf.currentFps, perf.currentMs, stats.visibleObjects, stats.totalMeshObjects, stats.culledObjects,
			stats.treeNodesVisited, stats.treeObjectsTested, scene->GetSelection().size(),
			camera->IsOrthographic() ? "isométrica" : "perspectiva");
		const ImVec2 textSize = ImGui::CalcTextSize(lines);
		const ImVec2 boxSize(textSize.x + 16.0f, textSize.y + 12.0f);
		// Ventana hija que se arrastra; su sitio es relativo a la imagen y no sale de ella
		if (!sceneStatsPlaced) { sceneStatsX = imageSize.x - boxSize.x - 14.0f; sceneStatsY = 134.0f; }
		sceneStatsX = std::clamp(sceneStatsX, 0.0f, std::max(imageSize.x - boxSize.x, 0.0f));
		sceneStatsY = std::clamp(sceneStatsY, 0.0f, std::max(imageSize.y - boxSize.y, 0.0f));
		const ImVec2 boxPos(imagePos.x + sceneStatsX, imagePos.y + sceneStatsY);
		if (BeginOverlay("##SceneStats", boxPos, boxSize, 0.88f))
		{
			ImGui::SetCursorPos(ImVec2(0.0f, 0.0f));
			ImGui::InvisibleButton("##StatsDrag", boxSize);
			if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
			if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f))
			{
				sceneStatsX += ImGui::GetIO().MouseDelta.x;
				sceneStatsY += ImGui::GetIO().MouseDelta.y;
				sceneStatsPlaced = true;
			}
			ImGui::GetWindowDrawList()->AddText(ImVec2(boxPos.x + 8.0f, boxPos.y + 6.0f), ImGui::GetColorU32(ImGuiCol_Text), lines);
		}
		EndOverlay();
	}
}

// Selección con el ratón: clic (rayo contra la escena o icono de cámara) o rectángulo arrastrando.
// Ctrl alterna y Shift añade; con modificador, un clic en el vacío no borra la selección
void ModuleUI::HandleSceneAssetDrop(const ImVec2& imagePos, const ImVec2& imageSize, CameraComponent* camera)
{
	if (!ImGui::BeginDragDropTarget()) return;
	Scene* scene = Engine::GetInstance().scene.get();
	ResourceManager* resources = Engine::GetInstance().resources.get();
	if (scene == nullptr || resources == nullptr || camera == nullptr)
	{
		ImGui::EndDragDropTarget();
		return;
	}

	const ImVec2 mouse = ImGui::GetMousePos();
	float rayLength = 0.0f;
	const Ray ray = camera->ScreenPointToRay(mouse.x - imagePos.x, mouse.y - imagePos.y, imageSize.x, imageSize.y, &rayLength);

	// Dónde se coloca lo soltado: sobre el objeto de debajo, en el suelo (y = 0) o delante de la cámara
	const auto dropPoint = [&]() -> glm::vec3
	{
		float hitDistance = 0.0f;
		if (scene->PickObject(ray, rayLength, &hitDistance)) return ray.GetPoint(hitDistance);
		if (std::abs(ray.direction.y) > 1e-4f)
		{
			const float t = -ray.origin.y / ray.direction.y;
			if (t > 0.0f && t < 500.0f) return ray.GetPoint(t);
		}
		return ray.GetPoint(std::max(camera->GetPivotDistance(), 5.0f));
	};

	if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(EditorDragDrop::ASSET_MODEL))
	{
		const EditorDragDrop::AssetPayload asset = EditorDragDrop::ReadAssetPayload(payload->Data, payload->DataSize);
		const glm::vec3 position = dropPoint();
		undo.RecordSnapshot("Instanciar modelo");
		if (GameObject* instance = scene->InstantiateModel(asset.uid))
		{
			if (TransformComponent* transform = instance->GetComponent<TransformComponent>()) transform->SetPosition(position);
			scene->MarkSpacePartitioningDirty();
			scene->Select(instance);
		}
	}
	else if (const ImGuiPayload* meshPayload = ImGui::AcceptDragDropPayload(EditorDragDrop::ASSET_MESH))
	{
		const EditorDragDrop::AssetPayload asset = EditorDragDrop::ReadAssetPayload(meshPayload->Data, meshPayload->DataSize);
		const glm::vec3 position = dropPoint();
		undo.RecordSnapshot("Crear objeto con malla");
		GameObject* created = scene->CreateEmptyGameObject();
		if (const Resource* meshResource = resources->GetResource(asset.uid)) created->SetName(scene->MakeUniqueName(meshResource->GetName()));
		created->AddComponent(std::make_unique<MeshComponent>(created, asset.uid));
		created->AddComponent(std::make_unique<MaterialComponent>(created));
		if (TransformComponent* transform = created->GetComponent<TransformComponent>()) transform->SetPosition(position);
		scene->MarkSpacePartitioningDirty();
		scene->MarkSceneDirty();
		scene->Select(created);
	}
	else if (const ImGuiPayload* texturePayload = ImGui::AcceptDragDropPayload(EditorDragDrop::ASSET_TEXTURE))
	{
		const EditorDragDrop::AssetPayload asset = EditorDragDrop::ReadAssetPayload(texturePayload->Data, texturePayload->DataSize);
		if (GameObject* hit = scene->PickObject(ray, rayLength))
		{
			undo.RecordSnapshot("Asignar textura");
			if (ImporterManager::AssignTextureToHierarchy(asset.uid, hit)) scene->MarkSceneDirty();
			scene->Select(hit);
		}
		else
		{
			LOG_WARNING("[UI] Suelta la textura encima de un objeto con malla");
		}
	}
	else if (const ImGuiPayload* scenePayload = ImGui::AcceptDragDropPayload(EditorDragDrop::ASSET_SCENE))
	{
		const EditorDragDrop::AssetPayload asset = EditorDragDrop::ReadAssetPayload(scenePayload->Data, scenePayload->DataSize);
		RequestLoadSceneWithGuard(asset.path);
	}
	ImGui::EndDragDropTarget();
}

void ModuleUI::HandleSceneSelection(const ImVec2& imagePos, const ImVec2& imageSize, CameraComponent* camera, bool imageHovered)
{
	Scene* scene = Engine::GetInstance().scene.get();
	if (scene == nullptr) return;
	const ImGuiIO& io = ImGui::GetIO();

	// Un clic de selección no es del gizmo, ni de la cámara (Alt o herramienta Vista), ni de un overlay
	if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && imageHovered && !gizmoHovered && !gizmoInUse && !io.KeyAlt &&
		currentTool != Tool::View && !camera->IsControllingCamera())
	{
		marqueePending = true;
		marqueeActive = false;
		marqueeStartX = io.MousePos.x;
		marqueeStartY = io.MousePos.y;
		marqueeAdditive = io.KeyCtrl || io.KeyShift;
		marqueeBaseSelection = scene->GetSelectionUIDs();
	}

	if (!marqueePending) return;

	if (!marqueeActive && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.0f)) marqueeActive = true;

	if (marqueeActive)
	{
		const ImVec2 a(std::min(marqueeStartX, io.MousePos.x), std::min(marqueeStartY, io.MousePos.y));
		const ImVec2 b(std::max(marqueeStartX, io.MousePos.x), std::max(marqueeStartY, io.MousePos.y));
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddRectFilled(a, b, IM_COL32(58, 121, 187, 50));
		drawList->AddRect(a, b, IM_COL32(120, 170, 230, 220));

		const float aspect = imageSize.x / imageSize.y;
		const glm::mat4 viewProjection = camera->GetProjectionMatrix(aspect) * camera->GetViewMatrix();

		// Entra todo lo que tenga su caja en pantalla dentro o cruzando el rectángulo
		std::vector<GameObject*> inside;
		const auto testBox = [&](GameObject* object, const AABB& box)
		{
			if (!box.IsValid()) return;
			ImVec2 minScreen(FLT_MAX, FLT_MAX), maxScreen(-FLT_MAX, -FLT_MAX);
			for (const glm::vec3& corner : box.GetCorners())
			{
				const glm::vec4 clip = viewProjection * glm::vec4(corner, 1.0f);
				if (clip.w <= 1e-5f) return; // en parte detrás de la cámara
				ImVec2 s;
				WorldToScreen(corner, viewProjection, imagePos, imageSize, s);
				minScreen.x = std::min(minScreen.x, s.x); minScreen.y = std::min(minScreen.y, s.y);
				maxScreen.x = std::max(maxScreen.x, s.x); maxScreen.y = std::max(maxScreen.y, s.y);
			}
			if (maxScreen.x >= a.x && minScreen.x <= b.x && maxScreen.y >= a.y && minScreen.y <= b.y) inside.push_back(object);
		};

		std::vector<GameObject*> renderables;
		scene->CollectRenderables(renderables);
		for (GameObject* object : renderables) testBox(object, object->GetWorldAABB());
		ForEachObject(scene->GetRoot(), [&](GameObject* object)
		{
			if (object->IsActiveInHierarchy() && object->GetComponent<CameraComponent>() && !object->GetComponent<MeshComponent>())
			{
				const glm::vec3 p = glm::vec3(object->GetWorldMatrix()[3]);
				testBox(object, AABB(p - glm::vec3(0.2f), p + glm::vec3(0.2f)));
			}
		});

		std::vector<GameObject*> result;
		if (marqueeAdditive)
		{
			for (uint64_t uid : marqueeBaseSelection)
			{
				if (GameObject* object = scene->FindByUID(uid)) result.push_back(object);
			}
		}
		result.insert(result.end(), inside.begin(), inside.end());
		scene->SetSelection(result, inside.empty() ? nullptr : inside.back());
	}

	if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
	{
		if (!marqueeActive)
		{
			// Clic simple: icono de cámara o lo más cercano que atraviesa el rayo
			GameObject* picked = hoveredSceneIcon;
			if (picked == nullptr)
			{
				picked = camera->PickAt(marqueeStartX - imagePos.x, marqueeStartY - imagePos.y, imageSize.x, imageSize.y);
			}
			if (io.KeyCtrl)
			{
				if (picked) scene->ToggleSelection(picked);
			}
			else if (io.KeyShift)
			{
				if (picked) scene->AddToSelection(picked);
			}
			else
			{
				scene->SetSelected(picked);
			}
			if (picked && scene->IsSelected(picked))
			{
				LOG("[Scene] GameObject seleccionado por Raycast: '%s'", picked->GetName().c_str());
			}
		}
		marqueePending = false;
		marqueeActive = false;
		marqueeBaseSelection.clear();
	}
}

void ModuleUI::HandleToolShortcuts()
{
	#ifdef _DEBUG
		ZoneScoped;
	#endif
	// Con Scene o Hierarchy enfocadas y sin modificadores. Con el clic derecho pulsado, las letras son de la cámara
	const ImGuiIO& io = ImGui::GetIO();
	if (!sceneOrHierarchyFocused || io.WantTextInput || io.KeyCtrl || io.KeyAlt) return;
	Scene* scene = Engine::GetInstance().scene.get();
	GameObject* cameraObject = scene ? scene->GetEditorCameraObject() : nullptr;
	const CameraComponent* camera = cameraObject ? cameraObject->GetComponent<CameraComponent>() : nullptr;
	if (camera && camera->IsControllingCamera()) return;

	if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) currentTool = Tool::View;
	if (ImGui::IsKeyPressed(ImGuiKey_W, false)) currentTool = Tool::Move;
	if (ImGui::IsKeyPressed(ImGuiKey_E, false)) currentTool = Tool::Rotate;
	if (ImGui::IsKeyPressed(ImGuiKey_R, false)) currentTool = Tool::Scale;
	if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) currentTool = Tool::Transform;
	if (ImGui::IsKeyPressed(ImGuiKey_X, false)) gizmoSpace = (gizmoSpace == GizmoSpace::Local) ? GizmoSpace::World : GizmoSpace::Local;
	if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) pivotMode = (pivotMode == PivotMode::Pivot) ? PivotMode::Center : PivotMode::Pivot;
}

void ModuleUI::DrawTransformGizmo(const ImVec2& imagePos, const ImVec2& imageSize, CameraComponent* camera)
{
	Scene* scene = Engine::GetInstance().scene.get();
	GameObject* active = scene ? scene->GetSelected() : nullptr;

	const auto finishDrag = [this]()
	{
		if (gizmoWasInUse)
		{
			undo.EndTransform();
			gizmoWasInUse = false;
			gizmoStartWorld.clear();
		}
	};

	// Static solo afecta al Octree: también se mueve con el gizmo
	if (active == nullptr || currentTool == Tool::View)
	{
		finishDrag();
		return;
	}

	const std::vector<GameObject*> objects = scene->GetTopLevelSelection();
	if (objects.empty())
	{
		finishDrag();
		return;
	}

	ImGuizmo::SetOrthographic(camera->IsOrthographic());
	ImGuizmo::SetDrawlist();
	ImGuizmo::SetRect(imagePos.x, imagePos.y, imageSize.x, imageSize.y);

	// Mismas matrices con las que se dibuja la vista Scene (aspect del framebuffer, en píxeles enteros)
	const float aspectRatio = static_cast<float>(static_cast<int>(imageSize.x)) / static_cast<float>(static_cast<int>(imageSize.y));
	const glm::mat4 view = camera->GetViewMatrix();
	const glm::mat4 projection = camera->GetProjectionMatrix(aspectRatio);

	ImGuizmo::OPERATION operation = ImGuizmo::TRANSLATE;
	float snapStep = snapMove;
	switch (currentTool)
	{
	case Tool::Rotate:    operation = ImGuizmo::ROTATE; snapStep = snapRotate; break;
	case Tool::Scale:     operation = ImGuizmo::SCALE; snapStep = snapScale; break;
	case Tool::Transform: operation = ImGuizmo::UNIVERSAL; snapStep = snapMove; break;
	default: break;
	}

	// Sin arrastrar, la matriz del gizmo sale de la selección; arrastrando, se conserva la de ImGuizmo
	const bool dragging = ImGuizmo::IsUsing() && gizmoWasInUse;
	if (!dragging)
	{
		const glm::mat4 activeWorld = active->GetWorldMatrix();
		glm::vec3 position = glm::vec3(activeWorld[3]);
		if (pivotMode == PivotMode::Center)
		{
			AABB bounds;
			for (GameObject* object : objects)
			{
				const AABB box = object->GetHierarchyAABB();
				if (box.IsValid()) bounds.Enclose(box);
				else bounds.Enclose(glm::vec3(object->GetWorldMatrix()[3]));
			}
			if (bounds.IsValid()) position = bounds.GetCenter();
		}
		// Orientación del objeto activo sin escala
		glm::mat4 rotationOnly(1.0f);
		for (int c = 0; c < 3; ++c)
		{
			const glm::vec3 axis = glm::vec3(activeWorld[c]);
			const float length = glm::length(axis);
			rotationOnly[c] = glm::vec4(length > 1e-6f ? axis / length : glm::vec3(0.0f), 0.0f);
		}
		rotationOnly[3] = glm::vec4(position, 1.0f);
		gizmoMatrix = rotationOnly;
	}

	// Con el objeto detrás de la cámara no hay gizmo (ImGuizmo dejaría un clip rect abierto)
	if (!camera->IsOrthographic() && !dragging)
	{
		const glm::vec4 originClip = projection * view * glm::vec4(glm::vec3(gizmoMatrix[3]), 1.0f);
		if (originClip.w < 0.001f) return;
	}

	const bool localSpace = (gizmoSpace == GizmoSpace::Local) || (currentTool == Tool::Scale);
	const ImGuizmo::MODE mode = localSpace ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
	const float snapValues[3] = { snapStep, snapStep, snapStep };
	const bool snapping = ImGui::GetIO().KeyCtrl;

	const glm::mat4 matrixBeforeManipulate = gizmoMatrix;
	// Mientras se arrastra, ImGuizmo ve el ratón "virtual": el real más lo que ha saltado al envolver la vista
	ImGuiIO& io = ImGui::GetIO();
	const ImVec2 realMouse = io.MousePos;
	if (gizmoWasInUse) // gizmoInUse se pone a false al principio de cada frame
	{
		io.MousePos.x += gizmoWrapX;
		io.MousePos.y += gizmoWrapY;
	}
	const bool changed = ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), operation, mode,
		glm::value_ptr(gizmoMatrix), nullptr, snapping ? snapValues : nullptr);
	io.MousePos = realMouse;

	gizmoInUse = ImGuizmo::IsUsing();
	if (gizmoInUse)
	{
		// Cursor oculto; al llegar a un borde de la imagen salta al opuesto y el arrastre sigue sin tope
		ImGui::SetMouseCursor(ImGuiMouseCursor_None);
		const float margin = 2.0f;
		float jumpX = 0.0f, jumpY = 0.0f;
		if (realMouse.x <= imagePos.x + margin) jumpX = imageSize.x - 4.0f * margin;
		else if (realMouse.x >= imagePos.x + imageSize.x - margin) jumpX = -(imageSize.x - 4.0f * margin);
		if (realMouse.y <= imagePos.y + margin) jumpY = imageSize.y - 4.0f * margin;
		else if (realMouse.y >= imagePos.y + imageSize.y - margin) jumpY = -(imageSize.y - 4.0f * margin);
		if (jumpX != 0.0f || jumpY != 0.0f)
		{
			EditorWidgets::WarpMouse(ImGui::GetWindowViewport(), ImVec2(realMouse.x + jumpX, realMouse.y + jumpY));
			gizmoWrapX -= jumpX;
			gizmoWrapY -= jumpY;
		}
	}
	else
	{
		gizmoWrapX = gizmoWrapY = 0.0f;
	}
	gizmoHovered = ImGuizmo::IsOver();

	// Empieza el arrastre: entrada de Undo y matrices de partida
	if (gizmoInUse && !gizmoWasInUse)
	{
		gizmoWasInUse = true;
		gizmoStartWorld.clear();
		for (GameObject* object : objects) gizmoStartWorld.emplace_back(static_cast<uint64_t>(object->GetUUID()), object->GetWorldMatrix());
		// ImGuizmo puede haber aplicado ya el primer movimiento: se parte de la matriz de antes de Manipulate
		gizmoStartMatrix = matrixBeforeManipulate;
		const char* names[] = { "Vista", "Mover", "Rotar", "Escalar", "Transform" };
		undo.BeginTransform(objects, names[static_cast<int>(currentTool)]);
	}
	else if (!gizmoInUse && gizmoWasInUse)
	{
		finishDrag();
		return;
	}

	if (!changed || !gizmoInUse) return;

	// delta = gizmo actual * inversa(gizmo al empezar); cada objeto pasa a delta * (su mundo al empezar), en local.
	// Solo se escriben los canales de la herramienta: así los demás valores no acumulan error
	const glm::mat4 delta = gizmoMatrix * glm::inverse(gizmoStartMatrix);
	const bool movesAroundPivot = (objects.size() > 1) || (pivotMode == PivotMode::Center);
	for (const auto& [uid, startWorld] : gizmoStartWorld)
	{
		GameObject* object = scene->FindByUID(uid);
		TransformComponent* transform = object ? object->GetComponent<TransformComponent>() : nullptr;
		if (transform == nullptr) continue;

		const GameObject* parent = object->GetParent();
		const glm::mat4 parentWorld = parent ? parent->GetWorldMatrix() : glm::mat4(1.0f);
		const glm::mat4 local = glm::inverse(parentWorld) * (delta * startWorld);

		glm::vec3 position(0.0f), rotation(0.0f), scale(1.0f);
		if (!transform->DecomposeLocalMatrix(local, position, rotation, scale)) continue;

		switch (currentTool)
		{
		case Tool::Move:
			transform->SetPosition(position);
			break;
		case Tool::Rotate:
			transform->SetRotation(rotation);
			if (movesAroundPivot) transform->SetPosition(position);
			break;
		case Tool::Scale:
			transform->SetScale(scale);
			if (movesAroundPivot) transform->SetPosition(position);
			break;
		case Tool::Transform:
			transform->SetPosition(position);
			transform->SetRotation(rotation);
			transform->SetScale(scale);
			break;
		default:
			break;
		}
		scene->MarkSpacePartitioningDirty(object);
	}
}

void ModuleUI::DrawGamePanel()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	Render* render = Engine::GetInstance().render.get();

	if (!showGame)
	{
		if (render) render->SetGameViewportVisible(false);
		return;
	}

	bool visible = ImGui::Begin(EditorWindows::GAME, &showGame);
	if (!visible)
	{
		if (render) render->SetGameViewportVisible(false);
		ImGui::End();
		return;
	}

	if (render) render->SetGameViewportVisible(true);

	Scene* scene = Engine::GetInstance().scene.get();

	// Display de la vista Game: se ve la cámara que apunta a él (como en Unity)
	int display = render ? render->GetGameDisplay() : 0;
	char displayLabel[16];
	snprintf(displayLabel, sizeof(displayLabel), "Display %d", display + 1);
	ImGui::SetNextItemWidth(110.0f);
	if (ImGui::BeginCombo("##GameDisplay", displayLabel))
	{
		for (int i = 0; i < CameraComponent::MAX_DISPLAYS; ++i)
		{
			char label[16];
			snprintf(label, sizeof(label), "Display %d", i + 1);
			if (ImGui::Selectable(label, i == display) && render) render->SetGameDisplay(i);
		}
		ImGui::EndCombo();
	}
	display = render ? render->GetGameDisplay() : 0;
	GameObject* gameCam = scene ? scene->GetCameraForDisplay(display) : nullptr;

	ImVec2 viewportSize = ImGui::GetContentRegionAvail();
	if (render && viewportSize.x > 0 && viewportSize.y > 0)
	{
		render->SetGameViewportSize((int)viewportSize.x, (int)viewportSize.y);
	}

	if (!gameCam)
	{
		ImGui::TextDisabled("Display %d: No cameras rendering.", display + 1);
		ImGui::End();
		return;
	}

	unsigned int gameTexture = render ? render->GetGameTexture() : 0;
	if (gameTexture != 0 && viewportSize.x > 0 && viewportSize.y > 0)
	{
		const ImVec2 imagePos = ImGui::GetCursorScreenPos();
		ImGui::Image((ImTextureID)(intptr_t)gameTexture, viewportSize, ImVec2(0, 1), ImVec2(1, 0));

		// Culling de la vista Game, encima de la imagen
		const CullingStats& gameStats = render->GetStats().game;
		char text[64];
		snprintf(text, sizeof(text), "Visibles: %d/%d", gameStats.visibleObjects, gameStats.totalMeshObjects);
		ImGui::GetWindowDrawList()->AddText(ImVec2(imagePos.x + 6.0f, imagePos.y + 4.0f), IM_COL32(230, 230, 230, 200), text);
	}

	ImGui::End();
}
