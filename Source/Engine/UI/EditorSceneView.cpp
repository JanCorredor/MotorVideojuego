// Ventanas Scene y Game del editor
#include "ModuleUI.h"
#include "EditorIcons.h"
#include "../Engine.h"
#include "../Input/Input.h"
#include "../Render/Render.h"
#include "../Scene/Scene.h"
#include "../Scene/GameObjects/GameObject.h"
#include "../Scene/GameObjects/Components/CameraComponent.h"
#include "../../Utils/Log.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>

#ifdef _DEBUG
	#include <tracy/Tracy.hpp>
#endif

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

		Input* input = Engine::GetInstance().input.get();
		const bool altHeld = input && input->IsAlt();

		// Selección por Raycast al hacer clic izquierdo sobre el viewport (sin Alt para no interferir con la órbita).
		// Ctrl alterna, Shift añade; con modificador, un clic en el vacío no borra la selección
		if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !altHeld && camComp && scene && input)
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
