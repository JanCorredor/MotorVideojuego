// Ventana Inspector del editor (GameObjects y sus componentes)
#include "ModuleUI.h"
#include "EditorIcons.h"
#include "EditorDragDrop.h"
#include "EditorWidgets.h"
#include "../Engine.h"
#include "../Render/Render.h"
#include "../Render/Primitives/GeometryGenerator.h"
#include "../Scene/Scene.h"
#include "../Scene/GameObjects/GameObject.h"
#include "../Scene/GameObjects/Components/TransformComponent.h"
#include "../Scene/GameObjects/Components/MeshComponent.h"
#include "../Scene/GameObjects/Components/MaterialComponent.h"
#include "../Scene/GameObjects/Components/CameraComponent.h"
#include "../ResourceManagement/ResourceManager.h"
#include "../ResourceManagement/ResourceMesh.h"
#include "../ResourceManagement/ResourceTexture.h"
#include "../../Utils/Log.h"

#include <glm/gtc/type_ptr.hpp>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <stack>
#include <string>

#ifdef _DEBUG
	#include <tracy/Tracy.hpp>
#endif

using EditorDragDrop::ComponentDragPayload;
using EditorWidgets::GetComponentTypeName;
using EditorWidgets::FlatButton;
using EditorWidgets::IconTooltip;

namespace
{
	// Icono y color de cada componente en su cabecera
	void GetComponentIcon(ComponentType type, const char*& icon, ImVec4& color)
	{
		switch (type)
		{
		case COMPONENT_TRANSFORM: icon = ICON_FA_ARROWS_UP_DOWN_LEFT_RIGHT; color = ImVec4(0.75f, 0.75f, 0.75f, 1.0f); break;
		case COMPONENT_MESH:      icon = ICON_FA_CUBE; color = EditorPalette::ICON_MESH; break;
		case COMPONENT_MATERIAL:  icon = ICON_FA_PALETTE; color = ImVec4(0.85f, 0.55f, 0.95f, 1.0f); break;
		case COMPONENT_CAMERA:    icon = ICON_FA_VIDEO; color = EditorPalette::ICON_CAMERA; break;
		default:                  icon = ICON_FA_PUZZLE_PIECE; color = EditorPalette::ICON_NEUTRAL; break;
		}
	}

	// Restringe el popup de un desplegable con buscador para que ocupe justo lo necesario:
	// al menos el ancho del combo, con un tope razonable en horizontal y scroll vertical si hay muchos elementos.
	void SetSearchableComboConstraints(float comboWidth, float maxExtraWidth = 120.0f, int maxVisibleItems = 10)
	{
		const ImGuiStyle& style = ImGui::GetStyle();
		const float minWidth = std::max(comboWidth, 160.0f);
		const float maxWidth = std::max(minWidth, std::min(minWidth + maxExtraWidth, 440.0f));
		const float maxHeight = ImGui::GetFrameHeightWithSpacing()
			+ style.ItemSpacing.y * 2.0f
			+ ImGui::GetTextLineHeightWithSpacing() * static_cast<float>(maxVisibleItems)
			+ style.WindowPadding.y * 2.0f;
		ImGui::SetNextWindowSizeConstraints(ImVec2(minWidth, 0.0f), ImVec2(maxWidth, maxHeight));
	}

	// Buscador sin etiqueta visible a la derecha: combinar una etiqueta visible con -FLT_MIN dentro de un popup
	// AlwaysAutoResize hace que ImGui ensanche el desplegable cada frame hasta ocupar toda la pantalla.
	void DrawComboSearchFilter(const char* inputId, ImGuiTextFilter& filter, float comboWidth)
	{
		if (ImGui::IsWindowAppearing())
		{
			ImGui::SetKeyboardFocusHere();
			filter.Clear();
		}
		const float initialWidth = std::max(100.0f, comboWidth - ImGui::GetStyle().WindowPadding.x * 2.0f);
		ImGui::SetNextItemWidth(ImGui::IsWindowAppearing() ? initialWidth : -FLT_MIN);
		if (ImGui::InputTextWithHint(inputId, ICON_FA_MAGNIFYING_GLASS " Buscar", filter.InputBuf, IM_ARRAYSIZE(filter.InputBuf)))
		{
			filter.Build();
		}
		ImGui::Separator();
	}
}

void ModuleUI::DrawInspectorPanel()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	if (!showInspector) return;

	if (ImGui::Begin(EditorWindows::INSPECTOR, &showInspector))
	{
		Scene* scene = Engine::GetInstance().scene.get();
		GameObject* selectedGameObject = scene ? scene->GetSelected() : nullptr;

		// Al seleccionar un GameObject, el Inspector vuelve a mostrar objetos aunque hubiera un asset
		const uint64_t selectionRevision = scene ? scene->GetSelectionRevision() : 0;
		if (selectionRevision != inspectorSelectionRevision)
		{
			inspectorSelectionRevision = selectionRevision;
			if (selectedGameObject) inspectorShowsAsset = false;
		}

		if (inspectorShowsAsset && !selectedAssetPath.empty())
		{
			DrawAssetInspector();
		}
		else if (selectedGameObject)
		{
			// Con varios seleccionados, Activo, Static y Transform se aplican a todos; el resto, al activo
			const size_t selectionCount = scene->GetSelection().size();
			if (selectionCount > 1)
			{
				ImGui::TextDisabled("%zu objetos seleccionados (activo: '%s')", selectionCount, selectedGameObject->GetName().c_str());
				ImGui::SetItemTooltip("Activo, Static y Transform cambian en todos; los demás componentes, solo en el activo.");
				ImGui::Separator();
			}

			bool isActive = selectedGameObject->IsActive();
			if (ImGui::Checkbox("##ActiveGO", &isActive))
			{
				undo.RecordSnapshot(isActive ? "Activar objeto" : "Desactivar objeto");
				for (GameObject* object : scene->GetSelection())
				{
					if (isActive) object->Enable();
					else object->Disable();
				}
				if (scene) scene->MarkSpacePartitioningDirty();
			}
			ImGui::SameLine();

			// Búfer propio mientras se edita; se aplica al salir del campo (Enter o clic en otra parte)
			if (!inspectorNameEditing) strncpy_s(inspectorNameBuffer, sizeof(inspectorNameBuffer), selectedGameObject->GetName().c_str(), _TRUNCATE);
			ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 85.0f);
			ImGui::InputText("##GOName", inspectorNameBuffer, sizeof(inspectorNameBuffer));
			inspectorNameEditing = ImGui::IsItemActive();
			if (ImGui::IsItemDeactivatedAfterEdit() && inspectorNameBuffer[0] != '\0' && selectedGameObject->GetName() != inspectorNameBuffer)
			{
				undo.RecordSnapshot("Renombrar");
				selectedGameObject->SetName(inspectorNameBuffer);
			}
			ImGui::SameLine();

			bool isStatic = selectedGameObject->IsStatic();
			if (ImGui::Checkbox("Static", &isStatic))
			{
				undo.RecordSnapshot("Static");
				for (GameObject* object : scene->GetSelection()) object->SetStatic(isStatic, true);
				if (scene)
				{
					scene->RebuildSpacePartitioning();
				}
			}

			ImGui::Separator();

			// Solo los componentes del propio objeto: quitar o pegar nunca toca a los hijos
			std::vector<MeshComponent*> meshesToInspect;
			std::vector<MaterialComponent*> materialsToInspect;
			if (MeshComponent* m = selectedGameObject->GetComponent<MeshComponent>()) meshesToInspect.push_back(m);
			if (MaterialComponent* mat = selectedGameObject->GetComponent<MaterialComponent>()) materialsToInspect.push_back(mat);

			// Un padre vacío (la raíz de un modelo) avisa de que la malla está en sus hijos
			if (meshesToInspect.empty() && !selectedGameObject->GetChildren().empty())
			{
				bool childHasMesh = false;
				std::stack<const GameObject*> stack;
				for (const GameObject* child : selectedGameObject->GetChildren()) stack.push(child);
				while (!stack.empty() && !childHasMesh)
				{
					const GameObject* node = stack.top();
					stack.pop();
					if (!node) continue;
					childHasMesh = node->GetComponent<MeshComponent>() != nullptr;
					for (const GameObject* child : node->GetChildren()) stack.push(child);
				}
				if (childHasMesh)
				{
					ImGui::TextDisabled(ICON_FA_CIRCLE_INFO " Las mallas y materiales están en los hijos.");
				}
			}

			// Construir lista ordenada de componentes visibles según el orden del GameObject
			std::vector<ComponentType> visibleComponents;
			const std::array<ComponentType, COMPONENT_COUNT>& order = selectedGameObject->GetComponentOrder();
			for (ComponentType type : order)
			{
				if (selectedGameObject->GetComponentByType(type) != nullptr)
				{
					visibleComponents.push_back(type);
				}
			}

			auto resolveTargetComponent = [&](ComponentType type) -> Component*
			{
				return selectedGameObject->GetComponentByType(type);
			};

			auto removeComponentFromSelected = [&](ComponentType type)
			{
				if (type == COMPONENT_TRANSFORM)
				{
					LOG_WARNING("[UI] No se puede eliminar TransformComponent.");
					return;
				}
				undo.RecordSnapshot("Quitar componente");
				if (selectedGameObject->RemoveComponent(type))
				{
					if (scene) scene->MarkSpacePartitioningDirty();
					LOG("[UI] Componente '%s' eliminado de '%s'", GetComponentTypeName(type), selectedGameObject->GetName().c_str());
				}
			};

			auto pasteComponentToSelected = [&](const Component* sourceComp)
			{
				if (!sourceComp) return;
				undo.RecordSnapshot("Pegar componente");
				const ComponentType cType = sourceComp->GetType();
				selectedGameObject->AddComponent(sourceComp->Clone(selectedGameObject));
				if (scene) scene->MarkSpacePartitioningDirty();
				LOG("[UI] Componente '%s' pegado en '%s'", GetComponentTypeName(cType), selectedGameObject->GetName().c_str());
			};

			bool orderChangedOrRemoved = false;

			for (size_t compIdx = 0; compIdx < visibleComponents.size(); ++compIdx)
			{
				if (orderChangedOrRemoved) break;

				ComponentType compType = visibleComponents[compIdx];
				Component* targetComp = resolveTargetComponent(compType);

				ImGui::PushID((int)compType);

				// Cabecera: barra a todo el ancho que pliega el componente. La casilla, el icono, el nombre, los botones
				// y el menú se dibujan encima después, para que arrastrar y el menú contextual sigan siendo de la barra
				const float headerStartX = ImGui::GetCursorScreenPos().x;
				ImGui::PushStyleColor(ImGuiCol_Header, EditorPalette::RAISED);
				ImGui::PushStyleColor(ImGuiCol_HeaderHovered, EditorPalette::RAISED_HOVERED);
				ImGui::PushStyleColor(ImGuiCol_HeaderActive, EditorPalette::RAISED_ACTIVE);
				ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 4.0f));
				ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
				bool headerOpen = ImGui::TreeNodeEx("##ComponentHeader",
					ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_SpanAvailWidth |
					ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_FramePadding, "%s", "");
				ImGui::PopStyleVar(2);
				ImGui::PopStyleColor(3);
				const ImVec2 headerMin = ImGui::GetItemRectMin();
				const ImVec2 headerMax = ImGui::GetItemRectMax();

				// Drag & Drop Source en la cabecera del componente (para mover de orden o arrastrar a otro GameObject)
				if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None))
				{
					ComponentDragPayload payload{ (uint64_t)selectedGameObject->GetUUID(), compType };
					ImGui::SetDragDropPayload("INSPECTOR_COMPONENT", &payload, sizeof(ComponentDragPayload));
					ImGui::Text("Mover / Copiar '%s'", GetComponentTypeName(compType));
					ImGui::EndDragDropSource();
				}

				// Drag & Drop Target en la cabecera del componente (reordenar soltando encima de otro componente)
				if (ImGui::BeginDragDropTarget())
				{
					if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("INSPECTOR_COMPONENT"))
					{
						const ComponentDragPayload* data = (payload->DataSize == sizeof(ComponentDragPayload)) ? static_cast<const ComponentDragPayload*>(payload->Data) : nullptr;
						GameObject* sourceObject = (data && scene) ? scene->FindByUID(data->sourceUID) : nullptr;
						if (data && sourceObject)
						{
							if (sourceObject == selectedGameObject && data->type != compType)
							{
								undo.RecordSnapshot("Reordenar componentes");
								selectedGameObject->SwapComponentOrder(data->type, compType);
								orderChangedOrRemoved = true;
							}
							else if (sourceObject != selectedGameObject)
							{
								if (const Component* foreignComp = sourceObject->GetComponentByType(data->type))
								{
									pasteComponentToSelected(foreignComp);
									orderChangedOrRemoved = true;
								}
							}
						}
					}
					ImGui::EndDragDropTarget();
				}

				// Menú contextual al hacer clic derecho sobre la cabecera del componente
				if (ImGui::BeginPopupContextItem("ComponentHeaderContextMenu"))
				{
					if (ImGui::MenuItem("Move Up", nullptr, false, compIdx > 0))
					{
						undo.RecordSnapshot("Reordenar componentes");
						selectedGameObject->SwapComponentOrder(compType, visibleComponents[compIdx - 1]);
						orderChangedOrRemoved = true;
					}
					if (ImGui::MenuItem("Move Down", nullptr, false, compIdx + 1 < visibleComponents.size()))
					{
						undo.RecordSnapshot("Reordenar componentes");
						selectedGameObject->SwapComponentOrder(compType, visibleComponents[compIdx + 1]);
						orderChangedOrRemoved = true;
					}
					ImGui::Separator();
					if (ImGui::MenuItem("Copy Component", nullptr, false, targetComp != nullptr))
					{
						copiedComponent = targetComp->Clone(nullptr);
						LOG("[UI] Componente '%s' copiado al portapapeles", GetComponentTypeName(compType));
					}
					if (ImGui::MenuItem("Paste Component", nullptr, false, copiedComponent != nullptr))
					{
						pasteComponentToSelected(copiedComponent.get());
						orderChangedOrRemoved = true;
					}
					ImGui::Separator();
					if (ImGui::MenuItem("Remove Component", nullptr, false, compType != COMPONENT_TRANSFORM))
					{
						removeComponentFromSelected(compType);
						orderChangedOrRemoved = true;
					}
					ImGui::EndPopup();
				}

				// Dentro de la barra: casilla de activo, icono y nombre
				const float headerHeight = headerMax.y - headerMin.y;
				float headerX = headerMin.x + ImGui::GetTreeNodeToLabelSpacing();
				if (targetComp && compType != COMPONENT_TRANSFORM)
				{
					ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(1.0f, 1.0f));
					const float box = ImGui::GetFrameHeight();
					ImGui::SetCursorScreenPos(ImVec2(headerX, headerMin.y + (headerHeight - box) * 0.5f));
					bool compActive = targetComp->IsActive();
					if (ImGui::Checkbox("##CompActive", &compActive))
					{
						undo.RecordSnapshot(compActive ? "Activar componente" : "Desactivar componente");
						if (compActive) targetComp->Enable();
						else targetComp->Disable();

						if (compType == COMPONENT_MESH)
						{
							for (MeshComponent* m : meshesToInspect)
							{
								if (compActive) m->Enable();
								else m->Disable();
							}
							if (scene) scene->MarkSpacePartitioningDirty();
						}
						else if (compType == COMPONENT_MATERIAL)
						{
							for (MaterialComponent* m : materialsToInspect)
							{
								if (compActive) m->Enable();
								else m->Disable();
							}
						}
					}
					ImGui::PopStyleVar();
					headerX += box + 6.0f;
				}
				const char* compIcon = nullptr;
				ImVec4 compIconColor;
				GetComponentIcon(compType, compIcon, compIconColor);
				ImDrawList* headerDrawList = ImGui::GetWindowDrawList();
				const float headerTextY = headerMin.y + (headerHeight - ImGui::GetFontSize()) * 0.5f;
				headerDrawList->AddText(ImVec2(headerX, headerTextY), ImGui::GetColorU32(compIconColor), compIcon);
				headerX += ImGui::CalcTextSize(compIcon).x + 6.0f;
				headerDrawList->AddText(ImVec2(headerX, headerTextY), ImGui::GetColorU32(ImGuiCol_Text), GetComponentTypeName(compType));

				// Botones rápidos a la derecha: subir, bajar, copiar, pegar (si lo copiado es de este tipo), quitar y menú
				const bool canRemove = (compType != COMPONENT_TRANSFORM);
				const bool canPasteHere = (copiedComponent != nullptr && copiedComponent->GetType() == compType);
				const float iconSize = headerHeight - 4.0f;
				const ImVec2 iconButton(iconSize, iconSize);
				const int buttonCount = 4 + (canPasteHere ? 1 : 0) + (canRemove ? 1 : 0);
				const float buttonsX = std::max(headerX + 60.0f, headerMax.x - buttonCount * (iconSize + 1.0f) - 1.0f);
				ImGui::SetCursorScreenPos(ImVec2(buttonsX, headerMin.y + 2.0f));
				ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
				ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(1.0f, 0.0f));

				ImGui::BeginDisabled(compIdx == 0);
				if (FlatButton(ICON_FA_ARROW_UP "##MoveUp", iconButton))
				{
					undo.RecordSnapshot("Reordenar componentes");
					selectedGameObject->SwapComponentOrder(compType, visibleComponents[compIdx - 1]);
					orderChangedOrRemoved = true;
				}
				IconTooltip("Mover arriba");
				ImGui::EndDisabled();

				ImGui::SameLine();
				ImGui::BeginDisabled(compIdx + 1 >= visibleComponents.size());
				if (FlatButton(ICON_FA_ARROW_DOWN "##MoveDown", iconButton))
				{
					undo.RecordSnapshot("Reordenar componentes");
					selectedGameObject->SwapComponentOrder(compType, visibleComponents[compIdx + 1]);
					orderChangedOrRemoved = true;
				}
				IconTooltip("Mover abajo");
				ImGui::EndDisabled();

				ImGui::SameLine();
				ImGui::BeginDisabled(targetComp == nullptr);
				if (FlatButton(ICON_FA_COPY "##Copy", iconButton))
				{
					if (targetComp)
					{
						copiedComponent = targetComp->Clone(nullptr);
						LOG("[UI] Componente '%s' copiado al portapapeles", GetComponentTypeName(compType));
					}
				}
				IconTooltip("Copiar componente");
				ImGui::EndDisabled();

				if (canPasteHere)
				{
					ImGui::SameLine();
					if (FlatButton(ICON_FA_PASTE "##Paste", iconButton))
					{
						pasteComponentToSelected(copiedComponent.get());
						orderChangedOrRemoved = true;
					}
					IconTooltip("Pegar valores del componente");
				}

				if (canRemove)
				{
					ImGui::SameLine();
					ImGui::PushStyleColor(ImGuiCol_Text, EditorPalette::LEVEL_ERROR);
					const bool removeClicked = FlatButton(ICON_FA_TRASH_CAN "##Remove", iconButton);
					ImGui::PopStyleColor();
					if (removeClicked)
					{
						removeComponentFromSelected(compType);
						orderChangedOrRemoved = true;
					}
					IconTooltip("Eliminar componente");
				}

				ImGui::SameLine();
				if (FlatButton(ICON_FA_ELLIPSIS_VERTICAL "##ComponentMenu", iconButton))
				{
					ImGui::OpenPopup("ComponentHeaderContextMenu");
				}
				IconTooltip("Más opciones");
				ImGui::PopStyleVar(2);

				// El componente sigue debajo de la barra
				ImGui::SetCursorScreenPos(ImVec2(headerStartX, headerMax.y));
				ImGui::Dummy(ImVec2(0.0f, 0.0f));

				if (orderChangedOrRemoved)
				{
					ImGui::PopID();
					break;
				}

				if (headerOpen)
				{
					if (compType == COMPONENT_TRANSFORM)
					{
						DrawTransformInspector(selectedGameObject);
					}
					else if (compType == COMPONENT_MESH && !meshesToInspect.empty())
					{
						DrawMeshInspector(meshesToInspect);
					}
					else if (compType == COMPONENT_MATERIAL && !materialsToInspect.empty())
					{
						DrawMaterialInspector(materialsToInspect);
					}
					else if (compType == COMPONENT_CAMERA)
					{
						DrawCameraInspector(selectedGameObject);
					}
				}

				ImGui::PopID();
			}

			ImGui::Separator();

			DrawAddComponentButton(selectedGameObject);

			if (copiedComponent != nullptr)
			{
				std::string pasteBtnLabel = std::string("Paste Component (") + GetComponentTypeName(copiedComponent->GetType()) + ")";
				if (ImGui::Button(pasteBtnLabel.c_str(), ImVec2(-1.0f, 0.0f)))
				{
					pasteComponentToSelected(copiedComponent.get());
				}
			}
		}
		else
		{
			ImGui::TextDisabled("Selecciona un GameObject en Hierarchy o en Scene para inspeccionar sus componentes.");
		}
	}
	ImGui::End();
}

void ModuleUI::DrawTransformInspector(GameObject* selectedGameObject)
{
	Scene* scene = Engine::GetInstance().scene.get();
	TransformComponent* transform = selectedGameObject->GetComponent<TransformComponent>();
	if (transform == nullptr) return;

	// Se editan todos los seleccionados con Transform y se muestran los valores del activo. Arrastrando o tecleando, el
	// activo toma el valor nuevo y los demás se desplazan lo mismo: conservan su separación. La escala proporcional
	// multiplica la de cada uno por el mismo factor
	std::vector<GameObject*> targets;
	if (scene)
	{
		for (GameObject* object : scene->GetSelection())
		{
			if (object && object->GetComponent<TransformComponent>()) targets.push_back(object);
		}
	}
	if (std::find(targets.begin(), targets.end(), selectedGameObject) == targets.end()) targets.push_back(selectedGameObject);

	// ¿Algún eje es distinto entre los seleccionados? Se marca en la etiqueta
	auto differs = [&](auto getter)
	{
		const glm::vec3 reference = getter(transform);
		for (GameObject* object : targets)
		{
			if (getter(object->GetComponent<TransformComponent>()) != reference) return true;
		}
		return false;
	};
	const bool posMixed = differs([](const TransformComponent* t) { return t->GetPosition(); });
	const bool rotMixed = differs([](const TransformComponent* t) { return t->GetRotation(); });
	const bool sclMixed = differs([](const TransformComponent* t) { return t->GetScale(); });

	auto changedAxis = [](const glm::vec3& before, const glm::vec3& after)
	{
		for (int i = 0; i < 3; ++i) if (before[i] != after[i]) return i;
		return -1;
	};
	// Cada objeto suma la misma diferencia que el activo en ese eje (al teclear, ImGui aplica cada pulsación y la suma
	// de diferencias acaba igual que el número escrito)
	auto applyAxis = [](glm::vec3& value, int axis, float edited, float previous)
	{
		if (axis >= 0) value[axis] += edited - previous;
	};
	auto markMoved = [&]()
	{
		if (scene) for (GameObject* object : targets) scene->MarkSpacePartitioningDirty(object);
	};
	auto rowLabel = [](const char* label, bool mixed)
	{
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		ImGui::AlignTextToFramePadding();
		if (mixed)
		{
			ImGui::TextColored(EditorPalette::LEVEL_WARNING, "%s *", label);
			ImGui::SetItemTooltip("Valores distintos entre los seleccionados.\nAl editar se desplazan todos lo mismo y conservan su separación.");
		}
		else
		{
			ImGui::TextUnformatted(label);
		}
	};

	if (ImGui::BeginTable("TransformTable", 3, ImGuiTableFlags_SizingFixedFit))
	{
		ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, 75.0f);
		ImGui::TableSetupColumn("FixAllValue", ImGuiTableColumnFlags_WidthFixed, 25.0f);
		ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);

		// El valor tecleado se aplica al soltar el campo: la entrada de deshacer se cierra después de aplicarlo
		const glm::vec3 oldPos = transform->GetPosition();
		glm::vec3 pos = oldPos;
		rowLabel("Position", posMixed);
		ImGui::TableSetColumnIndex(2);
		ImGui::PushItemWidth(-1.0f);
		const bool posChanged = ImGui::DragFloat3("##Position", glm::value_ptr(pos), 0.1f);
		EditorWidgets::WrapMouseWhileDragging();
		ImGui::PopItemWidth();
		const bool posActivated = ImGui::IsItemActivated(), posDeactivated = ImGui::IsItemDeactivated();
		if (posActivated) undo.BeginTransform(targets, "Mover");
		if (posChanged)
		{
			const int axis = changedAxis(oldPos, pos);
			for (GameObject* object : targets)
			{
				TransformComponent* t = object->GetComponent<TransformComponent>();
				glm::vec3 value = t->GetPosition();
				if (axis >= 0) applyAxis(value, axis, pos[axis], oldPos[axis]);
				t->SetPosition(value);
			}
			markMoved();
		}
		if (posDeactivated) undo.EndTransform();

		const glm::vec3 oldRot = transform->GetRotation();
		glm::vec3 rot = oldRot;
		rowLabel("Rotation", rotMixed);
		ImGui::TableSetColumnIndex(2);
		ImGui::PushItemWidth(-1.0f);
		const bool rotChanged = ImGui::DragFloat3("##Rotation", glm::value_ptr(rot), 1.0f);
		EditorWidgets::WrapMouseWhileDragging();
		ImGui::PopItemWidth();
		const bool rotActivated = ImGui::IsItemActivated(), rotDeactivated = ImGui::IsItemDeactivated();
		if (rotActivated) undo.BeginTransform(targets, "Rotar");
		if (rotChanged)
		{
			const int axis = changedAxis(oldRot, rot);
			for (GameObject* object : targets)
			{
				TransformComponent* t = object->GetComponent<TransformComponent>();
				glm::vec3 value = t->GetRotation();
				if (axis >= 0) applyAxis(value, axis, rot[axis], oldRot[axis]);
				t->SetRotation(value);
			}
			markMoved();
		}
		if (rotDeactivated) undo.EndTransform();

		const glm::vec3 oldScale = transform->GetScale();
		glm::vec3 scl = oldScale;
		rowLabel("Scale", sclMixed);

		// Escala proporcional: el botón se ve pulsado mientras está activa
		ImGui::TableSetColumnIndex(1);
		// Se guarda antes del botón: si el clic lo cambia, el Pop debe seguir emparejado con el Push
		const bool linkHighlighted = scaleLinked;
		if (linkHighlighted) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
		if (ImGui::Button(scaleLinked ? ICON_FA_LINK : ICON_FA_LINK_SLASH, ImVec2(-1.0f, 0.0f))) scaleLinked = !scaleLinked;
		if (linkHighlighted) ImGui::PopStyleColor();
		IconTooltip(scaleLinked ? "Escala proporcional: activada" : "Escala proporcional: desactivada");

		ImGui::TableSetColumnIndex(2);
		ImGui::PushItemWidth(-1.0f);
		const bool sclChanged = ImGui::DragFloat3("##Scale", glm::value_ptr(scl), 0.01f);
		EditorWidgets::WrapMouseWhileDragging();
		ImGui::PopItemWidth();
		const bool sclActivated = ImGui::IsItemActivated(), sclDeactivated = ImGui::IsItemDeactivated();
		if (sclActivated) undo.BeginTransform(targets, "Escalar");
		if (sclChanged)
		{
			const int axis = changedAxis(oldScale, scl);
			for (GameObject* object : targets)
			{
				TransformComponent* t = object->GetComponent<TransformComponent>();
				glm::vec3 value = t->GetScale();
				if (axis >= 0 && scaleLinked)
				{
					// El eje editado marca el factor y los otros dos lo siguen; desde 0 no hay proporción que conservar
					if (std::abs(oldScale[axis]) > 1e-6f) value *= scl[axis] / oldScale[axis];
					else value = glm::vec3(scl[axis]);
				}
				else if (axis >= 0)
				{
					applyAxis(value, axis, scl[axis], oldScale[axis]);
				}
				t->SetScale(value);
			}
			markMoved();
		}
		if (sclDeactivated) undo.EndTransform();

		ImGui::EndTable();
	}

	if (ImGui::Button("Reset Transform", ImVec2(ImGui::GetItemRectSize().x, 0.0f)))
	{
		undo.BeginTransform(targets, "Reset Transform");
		for (GameObject* object : targets)
		{
			TransformComponent* t = object->GetComponent<TransformComponent>();
			t->SetPosition(glm::vec3(0.0f));
			t->SetRotation(glm::vec3(0.0f));
			t->SetScale(glm::vec3(1.0f));
		}
		undo.EndTransform();
		markMoved();
	}
}

void ModuleUI::DrawMeshInspector(const std::vector<MeshComponent*>& meshesToInspect)
{
	size_t totalVertices = 0;
	size_t totalTriangles = 0;
	size_t totalIndices = 0;
	glm::vec3 bMin(FLT_MAX);
	glm::vec3 bMax(-FLT_MAX);

	for (MeshComponent* m : meshesToInspect)
	{
		const Primitive* prim = m->GetPrimitive();
		if (prim)
		{
			totalVertices += prim->GetVertexCount();
			totalTriangles += prim->GetTriangleCount();
			totalIndices += prim->GetIndices().size();
			bMin = glm::min(bMin, prim->GetBoundsMin());
			bMax = glm::max(bMax, prim->GetBoundsMax());
		}
	}

	// Sin recurso (el asset se borró o la malla no se ha asignado): se dice y se puede soltar otra
	const bool hasPrimitive = meshesToInspect[0]->GetPrimitive() != nullptr;
	if (!hasPrimitive)
	{
		if (meshesToInspect[0]->GetMeshUID() != INVALID_UID)
		{
			ImGui::TextColored(EditorPalette::LEVEL_WARNING, ICON_FA_TRIANGLE_EXCLAMATION " Malla no encontrada (UID %llu)", (unsigned long long)meshesToInspect[0]->GetMeshUID());
			ImGui::TextDisabled("Su asset se borró o no se ha importado.");
		}
		else
		{
			ImGui::TextDisabled("Sin malla asignada.");
		}
	}
	else
	{
		ImGui::BulletText("Vértices: %zu", totalVertices);
		ImGui::BulletText("Triángulos (Caras): %zu", totalTriangles);
		ImGui::BulletText("Índices: %zu", totalIndices);
		ImGui::BulletText("AABB Min: (%.2f, %.2f, %.2f)", bMin.x, bMin.y, bMin.z);
		ImGui::BulletText("AABB Max: (%.2f, %.2f, %.2f)", bMax.x, bMax.y, bMax.z);
	}

	// Las opciones de importación son del asset: se editan en su Inspector
	const ResourceMesh* meshRes = meshesToInspect[0]->GetMeshResource();
	if (meshRes && !meshRes->IsBuiltIn() && !meshRes->GetAssetPath().empty())
	{
		ImGui::Spacing();
		ImGui::SeparatorText("Asset");
		ImGui::TextDisabled("%s", meshRes->GetAssetPath().c_str());
		if (ImGui::Button("Opciones de importación del modelo...")) ShowAssetInInspector(meshRes->GetAssetPath());
		ImGui::SetItemTooltip("Selecciona el modelo en Assets: sus opciones se editan en el Inspector del asset");
	}

	// Seleccionar cualquier malla registrada (primitivas o importadas) o soltarla desde Assets
	ImGui::Spacing();
	ImGui::SeparatorText("Malla asignada");
	auto assignMeshUID = [&](UID newMeshUID)
	{
		undo.RecordSnapshot("Cambiar malla");
		for (MeshComponent* m : meshesToInspect)
		{
			m->SetMesh(newMeshUID);
		}
		if (Scene* scene = Engine::GetInstance().scene.get())
		{
			scene->MarkSpacePartitioningDirty();
			scene->MarkSceneDirty();
		}
	};

	ResourceManager* resources = Engine::GetInstance().resources.get();
	std::string currentMeshLabel = "(Sin malla)";
	if (meshesToInspect.size() > 1)
	{
		const UID firstUID = meshesToInspect[0]->GetMeshUID();
		const bool mixedMesh = std::any_of(meshesToInspect.begin() + 1, meshesToInspect.end(),
			[firstUID](const MeshComponent* m) { return m->GetMeshUID() != firstUID; });
		if (mixedMesh) currentMeshLabel = "— Varias mallas —";
		else if (meshRes) currentMeshLabel = meshRes->GetName();
	}
	else if (meshRes)
	{
		currentMeshLabel = meshRes->IsBuiltIn()
			? (meshRes->GetName() + " (Primitiva)")
			: (meshRes->GetName() + "  [" + FileSystem::GetFileName(meshRes->GetAssetPath()) + "]");
	}
	else if (meshesToInspect[0]->GetMeshUID() != INVALID_UID)
	{
		currentMeshLabel = "(Malla no encontrada)";
	}

	const float meshComboWidth = ImGui::GetContentRegionAvail().x;
	SetSearchableComboConstraints(meshComboWidth, 120.0f, 10);
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (ImGui::BeginCombo("##MeshSelectorCombo", currentMeshLabel.c_str(), ImGuiComboFlags_PopupAlignLeft))
	{
		static ImGuiTextFilter meshFilter;
		DrawComboSearchFilter("##MeshFilter", meshFilter, meshComboWidth);

		const UID activeMeshUID = meshesToInspect[0]->GetMeshUID();
		if (meshFilter.PassFilter("Ninguna Sin malla"))
		{
			if (ImGui::Selectable("Ninguna (Sin malla)", activeMeshUID == INVALID_UID))
			{
				assignMeshUID(INVALID_UID);
			}
		}

		if (resources)
		{
			const std::vector<const Resource*> availableMeshes = resources->GetResourcesOfType(ResourceType::Mesh);
			for (const Resource* res : availableMeshes)
			{
				const std::string itemLabel = res->IsBuiltIn()
					? (res->GetName() + " (Primitiva)")
					: (res->GetName() + "  [" + FileSystem::GetFileName(res->GetAssetPath()) + "]");
				if (!meshFilter.PassFilter(itemLabel.c_str())) continue;

				ImGui::PushID((const void*)(uintptr_t)res->GetUID());
				if (ImGui::Selectable(itemLabel.c_str(), res->GetUID() == activeMeshUID))
				{
					assignMeshUID(res->GetUID());
				}
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s", itemLabel.c_str());
				}
				ImGui::PopID();
			}
		}
		ImGui::EndCombo();
	}

	ImGui::Button(ICON_FA_DRAW_POLYGON "  Arrastra aquí una malla de Assets", ImVec2(-FLT_MIN, 0.0f));
	if (ImGui::BeginDragDropTarget())
	{
		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(EditorDragDrop::ASSET_MESH))
		{
			const EditorDragDrop::AssetPayload asset = EditorDragDrop::ReadAssetPayload(payload->Data, payload->DataSize);
			assignMeshUID(asset.uid);
		}
		ImGui::EndDragDropTarget();
	}
	ImGui::SetItemTooltip("Selecciona una malla del desplegable superior o arrastra una malla desde Assets");

	ImGui::Spacing();
	ImGui::SeparatorText("Visualización de Normales");

	Render* render = Engine::GetInstance().render.get();
	if (render)
	{
		RenderSettings rs = render->GetSettings();
		bool vertexNormals = (rs.normals == NormalsMode::Vertex || rs.normals == NormalsMode::Both);
		bool faceNormals = (rs.normals == NormalsMode::Face || rs.normals == NormalsMode::Both);

		bool changed = false;
		changed |= ImGui::Checkbox("Mostrar Normales por Vértice (Amarillo)", &vertexNormals);
		changed |= ImGui::Checkbox("Mostrar Normales por Cara (Cian)", &faceNormals);
		changed |= ImGui::Checkbox("Aplicar a todos los objetos de la escena", &rs.normalsAllObjects);

		ImGui::Spacing();
		ImGui::SeparatorText("Visualización de Volúmenes (Space Partitioning)");
		changed |= ImGui::Checkbox("Dibujar AABB (Verde)", &rs.drawAABB);
		changed |= ImGui::Checkbox("Dibujar Octree (Cian)", &rs.drawOctree);

		if (changed)
		{
			if (vertexNormals && faceNormals) rs.normals = NormalsMode::Both;
			else if (vertexNormals) rs.normals = NormalsMode::Vertex;
			else if (faceNormals) rs.normals = NormalsMode::Face;
			else rs.normals = NormalsMode::None;

			render->SetSettings(rs);
		}
	}
}

void ModuleUI::DrawMaterialInspector(const std::vector<MaterialComponent*>& materialsToInspect)
{
	MaterialComponent* primaryMat = materialsToInspect[0];

	glm::vec4 color = primaryMat->GetColor();
	const bool colorChanged = ImGui::ColorEdit4("Color Base (Alpha)", glm::value_ptr(color), ImGuiColorEditFlags_PickerHueWheel);
	InspectorUndoGuard("Color del material");
	if (colorChanged)
	{
		for (MaterialComponent* m : materialsToInspect)
		{
			m->SetColor(color);
		}
	}

	ImGui::Spacing();
	bool usingTexture = primaryMat->GetUseTexture();
	if (ImGui::Checkbox("Usar Textura Difusa", &usingTexture))
	{
		undo.RecordSnapshot("Usar textura");
		for (MaterialComponent* m : materialsToInspect)
		{
			m->SetUseTexture(usingTexture);
		}
	}

	bool usingChecker = primaryMat->GetUseCheckerboard();
	if (ImGui::Checkbox("Textura Checkerboard (Blanco/Negro)", &usingChecker))
	{
		undo.RecordSnapshot("Checkerboard");
		for (MaterialComponent* m : materialsToInspect)
		{
			m->SetUseCheckerboard(usingChecker);
		}
	}

	ImGui::Spacing();
	ImGui::SeparatorText("Datos de Textura");
	const ResourceTexture* texRes = primaryMat->GetTexture();
	if (texRes)
	{
		ImGui::BulletText("Asset: %s", texRes->GetAssetPath().c_str());
		ImGui::BulletText("Tamaño: %d x %d px", texRes->GetWidth(), texRes->GetHeight());
		ImGui::BulletText("OpenGL Texture ID: %u", texRes->GetGLID());

		if (!texRes->GetAssetPath().empty())
		{
			if (ImGui::Button("Opciones de importación de la textura...")) ShowAssetInInspector(texRes->GetAssetPath());
			ImGui::SetItemTooltip("Selecciona la textura en Assets: sus opciones se editan en el Inspector del asset");
		}
	}
	else if (primaryMat->IsTextureMissing())
	{
		ImGui::TextDisabled("La textura asignada ya no existe: se muestra la textura missing.");
	}
	else
	{
		ImGui::TextDisabled("Sin textura difusa asignada (arrastra un PNG/JPG/DDS a la ventana).");
	}

	// Seleccionar cualquier textura importada o soltarla desde Assets la aplica a los materiales editados
	ImGui::Spacing();
	auto assignTextureUID = [&](UID newTexUID, bool enableTexture)
	{
		undo.RecordSnapshot("Cambiar textura");
		for (MaterialComponent* m : materialsToInspect)
		{
			m->SetTexture(newTexUID);
			m->SetUseTexture(enableTexture);
		}
		if (Scene* scene = Engine::GetInstance().scene.get()) scene->MarkSceneDirty();
	};

	ResourceManager* resources = Engine::GetInstance().resources.get();
	std::string currentTexLabel = "Ninguna (Sin textura)";
	if (materialsToInspect.size() > 1)
	{
		const UID firstUID = primaryMat->GetTextureUID();
		const bool mixedTex = std::any_of(materialsToInspect.begin() + 1, materialsToInspect.end(),
			[firstUID](const MaterialComponent* m) { return m->GetTextureUID() != firstUID; });
		if (mixedTex) currentTexLabel = "— Varias texturas —";
		else if (texRes) currentTexLabel = FileSystem::GetFileName(texRes->GetAssetPath());
	}
	else if (texRes)
	{
		currentTexLabel = FileSystem::GetFileName(texRes->GetAssetPath());
	}
	else if (primaryMat->IsTextureMissing())
	{
		currentTexLabel = "(Textura no encontrada)";
	}

	const float texComboWidth = ImGui::GetContentRegionAvail().x;
	SetSearchableComboConstraints(texComboWidth, 120.0f, 10);
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (ImGui::BeginCombo("##TextureSelectorCombo", currentTexLabel.c_str(), ImGuiComboFlags_PopupAlignLeft))
	{
		static ImGuiTextFilter texFilter;
		DrawComboSearchFilter("##TextureFilter", texFilter, texComboWidth);

		const UID activeTexUID = primaryMat->GetTextureUID();
		if (texFilter.PassFilter("Ninguna Sin textura"))
		{
			if (ImGui::Selectable("Ninguna (Sin textura)", activeTexUID == INVALID_UID))
			{
				assignTextureUID(INVALID_UID, false);
			}
		}

		if (resources)
		{
			const std::vector<const Resource*> availableTextures = resources->GetResourcesOfType(ResourceType::Texture);
			for (const Resource* res : availableTextures)
			{
				const std::string itemLabel = FileSystem::GetFileName(res->GetAssetPath());
				if (!texFilter.PassFilter(itemLabel.c_str()) && !texFilter.PassFilter(res->GetAssetPath().c_str())) continue;

				ImGui::PushID((const void*)(uintptr_t)res->GetUID());
				if (ImGui::Selectable(itemLabel.c_str(), res->GetUID() == activeTexUID))
				{
					assignTextureUID(res->GetUID(), true);
				}
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s", res->GetAssetPath().c_str());
				}
				ImGui::PopID();
			}
		}
		ImGui::EndCombo();
	}

	ImGui::Button(ICON_FA_IMAGE "  Arrastra aquí una textura de Assets", ImVec2(-FLT_MIN, 0.0f));
	if (ImGui::BeginDragDropTarget())
	{
		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(EditorDragDrop::ASSET_TEXTURE))
		{
			const EditorDragDrop::AssetPayload asset = EditorDragDrop::ReadAssetPayload(payload->Data, payload->DataSize);
			assignTextureUID(asset.uid, true);
		}
		ImGui::EndDragDropTarget();
	}
	ImGui::SetItemTooltip("Selecciona una textura del desplegable superior o arrastra una textura desde Assets");

	unsigned int activeId = primaryMat->GetActiveTextureID();
	if (activeId != 0)
	{
		ImGui::Spacing();
		ImGui::TextDisabled("Vista previa activa:");
		ImGui::Image((ImTextureID)(intptr_t)activeId, ImVec2(64, 64));
	}
}

void ModuleUI::DrawCameraInspector(GameObject* selectedGameObject)
{
	Scene* scene = Engine::GetInstance().scene.get();

	CameraComponent* cam = selectedGameObject->GetComponent<CameraComponent>();
	if (cam)
	{
		bool camModified = false;

		// Main Camera: la que dibuja la vista Game (Display 1) y la que guarda el .scene
		if (scene && scene->GetGameCameraObject() == selectedGameObject)
		{
			ImGui::TextDisabled("Main Camera de la escena");
		}
		else if (scene && ImGui::Button("Hacer Main Camera"))
		{
			undo.RecordSnapshot("Main Camera");
			scene->SetGameCamera(selectedGameObject);
		}

		static const char* projections[] = { "Perspectiva", "Ortográfica" };
		int projection = cam->IsOrthographic() ? 1 : 0;
		if (ImGui::Combo("Proyección", &projection, projections, IM_ARRAYSIZE(projections)))
		{
			undo.RecordSnapshot("Proyección");
			cam->SetOrthographic(projection == 1);
			camModified = true;
		}
		if (cam->IsOrthographic())
		{
			float orthoSize = cam->orthoSize;
			const bool orthoChanged = ImGui::DragFloat("Tamaño (mitad del alto)", &orthoSize, 0.05f, 0.01f, 1000.0f, "%.2f");
			EditorWidgets::WrapMouseWhileDragging();
			InspectorUndoGuard("Cámara");
			if (orthoChanged)
			{
				cam->orthoSize = orthoSize;
				camModified = true;
			}
		}
		else
		{
			float fov = cam->fov;
			const bool fovChanged = ImGui::SliderFloat("FOV (Grados)", &fov, 10.0f, 120.0f, "%.1f");
			InspectorUndoGuard("Cámara");
			if (fovChanged)
			{
				cam->fov = fov;
				camModified = true;
			}
		}
		float nearPlane = cam->nearPlane;
		const bool nearChanged = ImGui::DragFloat("Near Plane", &nearPlane, 0.01f, 0.01f, 10.0f, "%.2f");
		EditorWidgets::WrapMouseWhileDragging();
		InspectorUndoGuard("Cámara");
		if (nearChanged)
		{
			cam->nearPlane = nearPlane;
			camModified = true;
		}

		float farPlane = cam->farPlane;
		const bool farChanged = ImGui::DragFloat("Far Plane", &farPlane, 1.0f, 10.0f, 1000.0f, "%.1f");
		EditorWidgets::WrapMouseWhileDragging();
		InspectorUndoGuard("Cámara");
		if (farChanged)
		{
			cam->farPlane = farPlane;
			camModified = true;
		}

		char displayLabel[16];
		snprintf(displayLabel, sizeof(displayLabel), "Display %d", cam->targetDisplay + 1);
		if (ImGui::BeginCombo("Target Display", displayLabel))
		{
			for (int i = 0; i < CameraComponent::MAX_DISPLAYS; ++i)
			{
				char label[16];
				snprintf(label, sizeof(label), "Display %d", i + 1);
				if (ImGui::Selectable(label, i == cam->targetDisplay))
				{
					undo.RecordSnapshot("Target Display");
					cam->targetDisplay = i;
					camModified = true;
				}
			}
			ImGui::EndCombo();
		}

		ImGui::Spacing();
		ImGui::SeparatorText("Frustum Culling");
		bool frustumCulling = cam->frustumCulling;
		if (ImGui::Checkbox("Frustum Culling de esta cámara", &frustumCulling))
		{
			undo.RecordSnapshot("Frustum Culling");
			cam->frustumCulling = frustumCulling;
			camModified = true;
		}
		if (camModified)
		{
			selectedGameObject->NotifySceneModified();
		}

		if (Render* render = Engine::GetInstance().render.get())
		{
			RenderSettings rs = render->GetSettings();
			bool camCullChanged = false;
			camCullChanged |= ImGui::Checkbox("Ver en Scene el culling de la Main Camera", &rs.cullingPreview);
			camCullChanged |= ImGui::Checkbox("Dibujar Frustum", &rs.drawFrustum);
			if (camCullChanged)
			{
				render->SetSettings(rs);
			}
		}
	}
}

void ModuleUI::DrawAddComponentButton(GameObject* selectedGameObject)
{
	Scene* scene = Engine::GetInstance().scene.get();

	const char* components[] = {"COMPONENT_MESH","COMPONENT_MATERIAL","COMPONENT_CAMERA"};
	static int selected_component_idx = 0;
	const char* selectedComponent = components[selected_component_idx];
	const float componentComboWidth = ImGui::GetContentRegionAvail().x;
	SetSearchableComboConstraints(componentComboWidth, 40.0f, 8);
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (ImGui::BeginCombo("##SelectComponentType", selectedComponent, ImGuiComboFlags_PopupAlignLeft))
	{
		static ImGuiTextFilter addComponentFilter;
		DrawComboSearchFilter("##ComponentFilter", addComponentFilter, componentComboWidth);

		for (int n = 0; n < IM_COUNTOF(components); n++)
		{
			const bool is_selected = (selected_component_idx == n);
			if (addComponentFilter.PassFilter(components[n]))
				if (ImGui::Selectable(components[n], is_selected))
					selected_component_idx = n;
		}
		ImGui::EndCombo();
	}

	if (ImGui::Button("Add Component", ImVec2(-FLT_MIN, 0.0f)))
	{
		const ComponentType selectedType = ComponentType(selected_component_idx + 1);

		switch (selectedType)
		{
		case ComponentType::COMPONENT_MATERIAL:
			if (selectedGameObject->GetComponent<MaterialComponent>() != nullptr)
			{
				LOG_WARNING("This GameObject does already have this component");
			}
			else
			{
				ResourceManager* resources = Engine::GetInstance().resources.get();
				auto mat = std::make_unique<MaterialComponent>(selectedGameObject);
				mat->SetColor(glm::vec4(1.0f, 1.0f, 1.0f, 1.0f));
				const UID prevTexUID = selectedGameObject->GetLastTextureUID();
				if (prevTexUID != INVALID_UID && resources != nullptr && resources->GetResource(prevTexUID) != nullptr)
				{
					mat->SetTexture(prevTexUID);
					mat->SetUseTexture(true);
				}
				else
				{
					mat->SetUseTexture(false);
				}
				undo.RecordSnapshot("Añadir componente");
				selectedGameObject->AddComponent(std::move(mat));
			}
			break;
		case ComponentType::COMPONENT_MESH:
			if (selectedGameObject->GetComponent<MeshComponent>() != nullptr)
			{
				LOG_WARNING("This GameObject does already have this component");
			}
			else
			{
				ResourceManager* resources = Engine::GetInstance().resources.get();
				UID meshUID = selectedGameObject->GetLastMeshUID();
				if (meshUID == INVALID_UID || resources == nullptr || resources->GetResource(meshUID) == nullptr)
				{
					meshUID = ResourceManager::GetBuiltInMeshUID(PrimitiveType::Cube);
				}
				auto mesh = std::make_unique<MeshComponent>(selectedGameObject, meshUID);
				undo.RecordSnapshot("Añadir componente");
				selectedGameObject->AddComponent(std::move(mesh));
				if (scene) scene->MarkSpacePartitioningDirty();
			}
			break;
		case ComponentType::COMPONENT_CAMERA:
			if (selectedGameObject->GetComponent<CameraComponent>() != nullptr)
			{
				LOG_WARNING("This GameObject does already have this component");
			}
			else
			{
				auto gameCamComp = std::make_unique<CameraComponent>(selectedGameObject);
				undo.RecordSnapshot("Añadir componente");
				selectedGameObject->AddComponent(std::move(gameCamComp));
			}
			break;
		default:
			break;
		}
	}
}

void ModuleUI::InspectorUndoGuard(const char* name)
{
	// Copia al empezar a usar el widget; al soltarlo se guarda solo si cambió algo
	if (ImGui::IsItemActivated()) undo.BeginEdit(name);
	if (ImGui::IsItemDeactivated()) undo.EndEdit(ImGui::IsItemDeactivatedAfterEdit());
}
