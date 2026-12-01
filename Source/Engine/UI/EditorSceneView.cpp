// Ventanas Scene y Game del editor
#include "ModuleUI.h"
#include "EditorIcons.h"
#include "EditorWidgets.h"
#include "../Engine.h"
#include "../Input/Input.h"
#include "../Render/Render.h"
#include "../Scene/Scene.h"
#include "../Scene/GameObjects/GameObject.h"
#include "../Scene/GameObjects/Components/CameraComponent.h"
#include "../Scene/GameObjects/Components/TransformComponent.h"
#include "../../Utils/Log.h"

#include <imgui.h>
#include <ImGuizmo.h>

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cstdio>

#ifdef _DEBUG
	#include <tracy/Tracy.hpp>
#endif

using EditorWidgets::IconTooltip;
using EditorWidgets::ToggleButton;

void ModuleUI::DrawScenePanel()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	Render* render = Engine::GetInstance().render.get();
	Scene* scene = Engine::GetInstance().scene.get();
	GameObject* editorCamera = scene ? scene->GetEditorCameraObject() : nullptr;
	CameraComponent* camComp = editorCamera ? editorCamera->GetComponent<CameraComponent>() : nullptr;

	if (!showScene)
	{
		if (render) render->SetViewportVisible(false);
		if (camComp) camComp->SetViewportHovered(false);
		return;
	}

	bool visible = ImGui::Begin(EditorWindows::SCENE, &showScene);
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
	{
		sceneOrHierarchyFocused = true;
	}

	if (!visible)
	{
		if (render) render->SetViewportVisible(false);
		if (camComp) camComp->SetViewportHovered(false);
		ImGui::End();
		return;
	}

	if (render) render->SetViewportVisible(true);

	DrawToolButtons();
	ImGui::SameLine(0.0f, 12.0f);

	if (camComp)
	{
		// Proyección de la cámara del editor y vistas alineadas con los ejes (animadas)
		if (ImGui::Button(camComp->IsOrthographic() ? "Iso" : "Persp"))
		{
			camComp->SetOrthographic(!camComp->IsOrthographic());
		}
		ImGui::SameLine();
		ImGui::SetNextItemWidth(110.0f);
		if (ImGui::BeginCombo("##VistaEje", "Vista"))
		{
			static const struct { const char* name; glm::vec3 side; } views[] = {
				{ "Arriba (Y+)", { 0.0f, 1.0f, 0.0f } }, { "Abajo (Y-)", { 0.0f, -1.0f, 0.0f } },
				{ "Derecha (X+)", { 1.0f, 0.0f, 0.0f } }, { "Izquierda (X-)", { -1.0f, 0.0f, 0.0f } },
				{ "Delante (Z+)", { 0.0f, 0.0f, 1.0f } }, { "Detrás (Z-)", { 0.0f, 0.0f, -1.0f } } };
			for (const auto& view : views)
			{
				if (ImGui::Selectable(view.name)) camComp->AlignViewToAxis(view.side);
			}
			ImGui::EndCombo();
		}
		ImGui::SameLine();
	}

	if (render)
	{
		RenderSettings rs = render->GetSettings();
		bool barChanged = false;

		static const char* shadingModes[] = { "Shaded", "Wireframe", "Shaded Wireframe" };
		int shadingIndex = (int)rs.shading;
		ImGui::SetNextItemWidth(140.0f);
		if (ImGui::Combo("##Shading", &shadingIndex, shadingModes, IM_ARRAYSIZE(shadingModes)))
		{
			rs.shading = (ShadingMode)shadingIndex;
			barChanged = true;
		}
		ImGui::SameLine();

		barChanged |= ImGui::Checkbox("Culling Main Camera", &rs.cullingPreview);
		ImGui::SameLine();
		barChanged |= ImGui::Checkbox("AABB", &rs.drawAABB);
		ImGui::SameLine();
		barChanged |= ImGui::Checkbox("Octree", &rs.drawOctree);

		if (barChanged)
		{
			render->SetSettings(rs);
		}

		const CullingStats& cStats = render->GetStats().scene;
		ImGui::SameLine();
		ImGui::TextDisabled("| Visibles: %d/%d (Culled: %d)", cStats.visibleObjects, cStats.totalMeshObjects, cStats.culledObjects);
		ImGui::Separator();
	}

	ImVec2 viewportSize = ImGui::GetContentRegionAvail();
	if (render && viewportSize.x > 0 && viewportSize.y > 0)
	{
		render->SetViewportSize((int)viewportSize.x, (int)viewportSize.y);
	}

	unsigned int sceneTexture = render ? render->GetSceneTexture() : 0;
	bool imageHovered = false;
	if (sceneTexture != 0 && viewportSize.x > 0 && viewportSize.y > 0)
	{
		ImVec2 cursorScreenPos = ImGui::GetCursorScreenPos();
		ImGui::Image((ImTextureID)(intptr_t)sceneTexture, viewportSize, ImVec2(0, 1), ImVec2(1, 0));
		imageHovered = ImGui::IsItemHovered();
		const bool imageClicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);

		// Gizmo sobre la selección: con el ratón encima o arrastrándolo, el clic no selecciona ni mueve la cámara
		gizmoHovered = gizmoInUse = false;
		if (camComp) DrawTransformGizmo(cursorScreenPos, viewportSize, camComp);

		Input* input = Engine::GetInstance().input.get();
		const bool altHeld = input && input->IsAlt();

		// Selección por Raycast al hacer clic izquierdo sobre el viewport (sin Alt para no interferir con la órbita).
		// Ctrl alterna, Shift añade; con modificador, un clic en el vacío no borra la selección
		if (imageClicked && !altHeld && !gizmoHovered && !gizmoInUse && camComp && scene && input)
		{
			const ImVec2 mousePos = ImGui::GetMousePos();
			GameObject* picked = camComp->PickAt(mousePos.x - cursorScreenPos.x, mousePos.y - cursorScreenPos.y, viewportSize.x, viewportSize.y);
			if (input->IsCtrl())
			{
				if (picked) scene->ToggleSelection(picked);
			}
			else if (input->IsShift())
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

		// Aviso al cambiar la velocidad de vuelo con la rueda (clic derecho pulsado)
		if (camComp && camComp->GetSpeedOverlayTime() > 0.0f)
		{
			char text[48];
			snprintf(text, sizeof(text), "Velocidad: %.2f", camComp->GetMovementSpeed());
			const float alpha = std::min(1.0f, camComp->GetSpeedOverlayTime() * 2.0f);
			const ImVec2 textSize = ImGui::CalcTextSize(text);
			const ImVec2 textPos(cursorScreenPos.x + (viewportSize.x - textSize.x) * 0.5f, cursorScreenPos.y + viewportSize.y - textSize.y - 24.0f);
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			drawList->AddRectFilled(ImVec2(textPos.x - 8.0f, textPos.y - 4.0f), ImVec2(textPos.x + textSize.x + 8.0f, textPos.y + textSize.y + 4.0f),
				IM_COL32(20, 20, 20, (int)(190 * alpha)), 4.0f);
			drawList->AddText(textPos, IM_COL32(255, 255, 255, (int)(255 * alpha)), text);
		}
	}

	if (camComp)
	{
		camComp->SetGizmoState(gizmoHovered, gizmoInUse);
		bool mouseDisabledForCamera = (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NoMouse) != 0;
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
			camComp->SetViewportHovered(imageHovered || ImGui::IsWindowHovered());
		}
	}

	ImGui::End();
}

void ModuleUI::DrawToolButtons()
{
	static const char* icons[] = { ICON_FA_HAND, ICON_FA_ARROWS_UP_DOWN_LEFT_RIGHT, ICON_FA_ARROWS_ROTATE, ICON_FA_UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER, ICON_FA_VECTOR_SQUARE };
	static const char* tips[] = { "Vista: sin gizmo (Q)", "Mover (W)", "Rotar (E)", "Escalar (R)", "Mover, rotar y escalar (Y)" };
	for (int i = 0; i < 5; ++i)
	{
		ImGui::PushID(i);
		if (ToggleButton(icons[i], static_cast<int>(currentTool) == i)) currentTool = static_cast<Tool>(i);
		IconTooltip(tips[i]);
		ImGui::PopID();
		ImGui::SameLine(0.0f, 2.0f);
	}

	ImGui::SameLine(0.0f, 8.0f);
	if (ImGui::Button(gizmoSpace == GizmoSpace::Local ? ICON_FA_CUBE " Local##Space" : ICON_FA_GLOBE " Global##Space"))
	{
		gizmoSpace = (gizmoSpace == GizmoSpace::Local) ? GizmoSpace::World : GizmoSpace::Local;
	}
	IconTooltip("Ejes del gizmo: los del objeto o los del mundo (X). Escalar usa siempre los del objeto");
	ImGui::SameLine(0.0f, 2.0f);
	if (ImGui::Button(pivotMode == PivotMode::Pivot ? ICON_FA_CROSSHAIRS " Pivot##Pivot" : ICON_FA_BULLSEYE " Center##Pivot"))
	{
		pivotMode = (pivotMode == PivotMode::Pivot) ? PivotMode::Center : PivotMode::Pivot;
	}
	IconTooltip("Origen del gizmo: el del objeto activo o el centro de la selección (Z). Ctrl: a pasos");
}

void ModuleUI::HandleToolShortcuts()
{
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

	// Los objetos Static tienen el Transform bloqueado (como en el Inspector)
	if (active == nullptr || currentTool == Tool::View || active->IsStatic())
	{
		finishDrag();
		return;
	}

	std::vector<GameObject*> objects;
	for (GameObject* object : scene->GetTopLevelSelection())
	{
		if (!object->IsStatic()) objects.push_back(object);
	}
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
	const bool changed = ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), operation, mode,
		glm::value_ptr(gizmoMatrix), nullptr, snapping ? snapValues : nullptr);

	gizmoInUse = ImGuizmo::IsUsing();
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
	}
	scene->MarkSpacePartitioningDirty();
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
