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

	// Helper para alinear etiquetas y campos vec3 uniformemente en tablas
	bool DrawVec3Control(const char* label, glm::vec3& values, float speed = 0.1f)
	{
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(label);

		ImGui::TableSetColumnIndex(2);
		ImGui::PushItemWidth(-1.0f);
		std::string id = std::string("##") + label;
		bool changed = ImGui::DragFloat3(id.c_str(), glm::value_ptr(values), speed);
		ImGui::PopItemWidth();
		return changed;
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

		if (selectedGameObject)
		{
			// Con varios seleccionados se edita solo el activo (el último en seleccionarse)
			const size_t selectionCount = scene->GetSelection().size();
			if (selectionCount > 1)
			{
				ImGui::TextDisabled("%zu objetos seleccionados: se edita '%s'", selectionCount, selectedGameObject->GetName().c_str());
				ImGui::Separator();
			}

			bool isActive = selectedGameObject->IsActive();
			if (ImGui::Checkbox("##ActiveGO", &isActive))
			{
				undo.RecordSnapshot(isActive ? "Activar objeto" : "Desactivar objeto");
				if (isActive) selectedGameObject->Enable();
				else selectedGameObject->Disable();
				if (scene) scene->MarkSpacePartitioningDirty();
			}
			ImGui::SameLine();

			char nameBuf[128] = "";
			strncpy_s(nameBuf, sizeof(nameBuf), selectedGameObject->GetName().c_str(), _TRUNCATE);
			ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 85.0f);
			if (ImGui::InputText("##GOName", nameBuf, sizeof(nameBuf), ImGuiInputTextFlags_EnterReturnsTrue))
			{
				if (nameBuf[0] != '\0')
				{
					undo.RecordSnapshot("Renombrar");
					selectedGameObject->SetName(nameBuf);
				}
			}
			ImGui::SameLine();

			bool isStatic = selectedGameObject->IsStatic();
			if (ImGui::Checkbox("Static", &isStatic))
			{
				undo.RecordSnapshot("Static");
				selectedGameObject->SetStatic(isStatic, true);
				if (scene)
				{
					scene->RebuildSpacePartitioning();
				}
			}

			ImGui::Separator();

			// Recolectar Meshes y Materials del subárbol usando std::stack (sin recursión)
			std::vector<MeshComponent*> meshesToInspect;
			std::vector<MaterialComponent*> materialsToInspect;
			{
				std::stack<GameObject*> stack;
				stack.push(selectedGameObject);
				while (!stack.empty())
				{
					GameObject* node = stack.top();
					stack.pop();
					if (!node) continue;

					if (MeshComponent* m = node->GetComponent<MeshComponent>())
					{
						if (m->GetPrimitive()) meshesToInspect.push_back(m);
					}
					if (MaterialComponent* mat = node->GetComponent<MaterialComponent>())
					{
						materialsToInspect.push_back(mat);
					}

					const std::vector<GameObject*>& children = node->GetChildren();
					for (size_t i = children.size(); i > 0; --i)
					{
						stack.push(children[i - 1]);
					}
				}
			}

			// Construir lista ordenada de componentes visibles según el orden del GameObject
			std::vector<ComponentType> visibleComponents;
			const std::array<ComponentType, COMPONENT_COUNT>& order = selectedGameObject->GetComponentOrder();
			for (ComponentType type : order)
			{
				bool present = (selectedGameObject->GetComponentByType(type) != nullptr);
				if (!present && type == COMPONENT_MESH && !meshesToInspect.empty()) present = true;
				if (!present && type == COMPONENT_MATERIAL && !materialsToInspect.empty()) present = true;
				if (present)
				{
					visibleComponents.push_back(type);
				}
			}

			auto resolveTargetComponent = [&](ComponentType type) -> Component*
			{
				if (Component* direct = selectedGameObject->GetComponentByType(type))
				{
					return direct;
				}
				if (type == COMPONENT_MESH && !meshesToInspect.empty()) return meshesToInspect[0];
				if (type == COMPONENT_MATERIAL && !materialsToInspect.empty()) return materialsToInspect[0];
				return nullptr;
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
					return;
				}
				// Si es un objeto contenedor padre cuyas partes hijas poseen el componente, eliminarlo de los hijos con un stack
				bool removedFromChildren = false;
				std::stack<GameObject*> stack;
				stack.push(selectedGameObject);
				while (!stack.empty())
				{
					GameObject* node = stack.top();
					stack.pop();
					if (!node) continue;
					if (node->RemoveComponent(type))
					{
						removedFromChildren = true;
					}
					const std::vector<GameObject*>& children = node->GetChildren();
					for (size_t i = children.size(); i > 0; --i)
					{
						stack.push(children[i - 1]);
					}
				}
				if (removedFromChildren)
				{
					if (scene) scene->MarkSpacePartitioningDirty();
					LOG("[UI] Componente '%s' eliminado de las sub-partes de '%s'", GetComponentTypeName(type), selectedGameObject->GetName().c_str());
				}
			};

			auto pasteComponentToSelected = [&](const Component* sourceComp)
			{
				if (!sourceComp) return;
				undo.RecordSnapshot("Pegar componente");
				ComponentType cType = sourceComp->GetType();
				if (cType == COMPONENT_MATERIAL && selectedGameObject->GetComponent<MaterialComponent>() == nullptr && !materialsToInspect.empty())
				{
					for (MaterialComponent* m : materialsToInspect)
					{
						if (GameObject* ownerNode = m->GetOwner())
						{
							ownerNode->AddComponent(sourceComp->Clone(ownerNode));
						}
					}
				}
				else
				{
					selectedGameObject->AddComponent(sourceComp->Clone(selectedGameObject));
				}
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
					ComponentDragPayload payload{ selectedGameObject, compType };
					ImGui::SetDragDropPayload("INSPECTOR_COMPONENT", &payload, sizeof(ComponentDragPayload));
					ImGui::Text("Mover / Copiar '%s'", GetComponentTypeName(compType));
					ImGui::EndDragDropSource();
				}

				// Drag & Drop Target en la cabecera del componente (reordenar soltando encima de otro componente)
				if (ImGui::BeginDragDropTarget())
				{
					if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("INSPECTOR_COMPONENT"))
					{
						const ComponentDragPayload* data = static_cast<const ComponentDragPayload*>(payload->Data);
						if (data)
						{
							if (data->sourceObject == selectedGameObject && data->type != compType)
							{
								undo.RecordSnapshot("Reordenar componentes");
								selectedGameObject->SwapComponentOrder(data->type, compType);
								orderChangedOrRemoved = true;
							}
							else if (data->sourceObject && data->sourceObject != selectedGameObject)
							{
								if (const Component* foreignComp = data->sourceObject->GetComponentByType(data->type))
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
	if (transform)
	{
		const bool isObjectStatic = selectedGameObject->IsStatic();
		if (isObjectStatic)
		{
			ImGui::TextDisabled("Objeto Static: Transform bloqueado.");
		}

		ImGui::BeginDisabled(isObjectStatic);
		if (ImGui::BeginTable("TransformTable", 3, ImGuiTableFlags_SizingFixedFit))
		{
			ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, 75.0f);
			ImGui::TableSetupColumn("FixAllValue", ImGuiTableColumnFlags_WidthFixed, 25.0f);
			ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);

			glm::vec3 pos = transform->GetPosition();
			const bool posChanged = DrawVec3Control("Position", pos, 0.1f);
			InspectorTransformGuard(selectedGameObject, "Mover");
			if (posChanged)
			{
				transform->SetPosition(pos);
				if (scene) scene->MarkSpacePartitioningDirty();
			}

			glm::vec3 rot = transform->GetRotation();
			const bool rotChanged = DrawVec3Control("Rotation", rot, 1.0f);
			InspectorTransformGuard(selectedGameObject, "Rotar");
			if (rotChanged)
			{
				transform->SetRotation(rot);
				if (scene) scene->MarkSpacePartitioningDirty();
			}

			////////////////////Scale
			glm::vec3 scl = transform->GetScale();
			glm::vec3 ogscl = transform->GetScale();

			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::AlignTextToFramePadding();
			ImGui::TextUnformatted("Scale");

			ImGui::TableSetColumnIndex(1);

			static bool ScaleFixed = false;

			if (ImGui::Button("&", ImVec2(ImGui::GetItemRectSize().x, 0.0f)))
			{
				ScaleFixed = !ScaleFixed;
			}

			ImGui::TableSetColumnIndex(2);

			ImGui::PushItemWidth(-1.0f);
			const bool sclChanged = ImGui::DragFloat3("", glm::value_ptr(scl), 0.01f);
			InspectorTransformGuard(selectedGameObject, "Escalar");
			if (sclChanged)
			{
				if (ScaleFixed)
				{
					if (scl.x != ogscl.x)
					{
						transform->SetScale(glm::vec3(scl.x, scl.x, scl.x));
					}
					else if (scl.y != ogscl.y)
					{
						transform->SetScale(glm::vec3(scl.y, scl.y, scl.y));
					}
					else
					{
						transform->SetScale(glm::vec3(scl.z, scl.z, scl.z));
					}
				}
				else
				{
					transform->SetScale(scl);
				}
				if (scene) scene->MarkSpacePartitioningDirty();
			}
			ImGui::PopItemWidth();

			ImGui::EndTable();
		}

		if (ImGui::Button("Reset Transform", ImVec2(ImGui::GetItemRectSize().x, 0.0f)))
		{
			undo.BeginTransform({ selectedGameObject }, "Reset Transform");
			transform->SetPosition(glm::vec3(0.0f));
			transform->SetRotation(glm::vec3(0.0f));
			transform->SetScale(glm::vec3(1.0f));
			undo.EndTransform();
			if (scene) scene->MarkSpacePartitioningDirty();
		}
		ImGui::EndDisabled();
	}
}

void ModuleUI::DrawMeshInspector(const std::vector<MeshComponent*>& meshesToInspect)
{
	Scene* scene = Engine::GetInstance().scene.get();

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

	if (meshesToInspect.size() > 1)
	{
		ImGui::BulletText("Sub-mallas (Partes): %zu", meshesToInspect.size());
	}
	ImGui::BulletText("Vértices: %zu", totalVertices);
	ImGui::BulletText("Triángulos (Caras): %zu", totalTriangles);
	ImGui::BulletText("Índices: %zu", totalIndices);
	ImGui::BulletText("AABB Min: (%.2f, %.2f, %.2f)", bMin.x, bMin.y, bMin.z);
	ImGui::BulletText("AABB Max: (%.2f, %.2f, %.2f)", bMax.x, bMax.y, bMax.z);

	// Las opciones son del asset (su .meta): al reimportar cambian todas sus instancias
	ResourceManager* resources = Engine::GetInstance().resources.get();
	const ResourceMesh* meshRes = meshesToInspect[0]->GetMeshResource();
	if (resources && meshRes && !meshRes->IsBuiltIn() && !meshRes->GetAssetPath().empty())
	{
		const std::string& assetPath = meshRes->GetAssetPath();
		ImGui::Spacing();
		ImGui::SeparatorText("Opciones de Importado (Modelo)");
		ImGui::TextDisabled("%s", assetPath.c_str());

		static ModelImportSettings editModelOpts;
		static std::string lastModelAsset;
		if (lastModelAsset != assetPath)
		{
			editModelOpts = ModelImportSettings();
			resources->GetModelImportSettings(assetPath, editModelOpts);
			lastModelAsset = assetPath;
		}

		ImGui::DragFloat("Escala Global", &editModelOpts.globalScale, 0.01f, 0.001f, 100.0f, "%.3f");
		ImGui::Checkbox("Convertir unidades del FBX a metros", &editModelOpts.convertUnits);

		static const char* upAxes[] = { "+Y arriba", "+Z arriba", "+X arriba", "-Z arriba", "-X arriba", "-Y arriba" };
		ImGui::Combo("Eje vertical", &editModelOpts.upAxis, upAxes, IM_ARRAYSIZE(upAxes));
		ImGui::Checkbox("Espejo X", &editModelOpts.mirrorX);
		ImGui::SameLine();
		ImGui::Checkbox("Espejo Z", &editModelOpts.mirrorZ);

		ImGui::Checkbox("Ignorar Camaras", &editModelOpts.ignoreCameras);
		ImGui::SameLine();
		ImGui::Checkbox("Ignorar Luces", &editModelOpts.ignoreLights);

		ImGui::TextDisabled("Afecta a todas las instancias del modelo.\nEscala y ejes se aplican al volver a colocarlo en la escena.");
		if (ImGui::Button("Reimportar Modelo"))
		{
			resources->SetModelImportSettings(assetPath, editModelOpts);
			if (scene) scene->MarkSpacePartitioningDirty();
		}
	}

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
	ResourceManager* resources = Engine::GetInstance().resources.get();
	if (texRes)
	{
		ImGui::BulletText("Asset: %s", texRes->GetAssetPath().c_str());
		ImGui::BulletText("Tamaño: %d x %d px", texRes->GetWidth(), texRes->GetHeight());
		ImGui::BulletText("OpenGL Texture ID: %u", texRes->GetGLID());

		if (resources && !texRes->GetAssetPath().empty())
		{
			const std::string& assetPath = texRes->GetAssetPath();
			ImGui::Spacing();
			ImGui::SeparatorText("Opciones de Importado (Textura)");

			static TextureImportSettings editTexOpts;
			static std::string lastTextureAsset;
			if (lastTextureAsset != assetPath)
			{
				editTexOpts = TextureImportSettings();
				resources->GetTextureImportSettings(assetPath, editTexOpts);
				lastTextureAsset = assetPath;
			}
			bool importChanged = false;

			static const char* minFilters[] = {
				"GL_NEAREST (Vecino más cercano)",
				"GL_LINEAR (Bilineal)",
				"GL_LINEAR_MIPMAP_LINEAR (Trilineal)"
			};
			importChanged |= ImGui::Combo("Filtro Minificación", &editTexOpts.minFilter, minFilters, IM_ARRAYSIZE(minFilters));

			static const char* magFilters[] = {
				"GL_NEAREST (Pixelado)",
				"GL_LINEAR (Suave)"
			};
			importChanged |= ImGui::Combo("Filtro Magnificación", &editTexOpts.magFilter, magFilters, IM_ARRAYSIZE(magFilters));

			static const char* wrapModes[] = {
				"GL_REPEAT (Repetición)",
				"GL_CLAMP_TO_EDGE (Abrazar bordes)",
				"GL_MIRRORED_REPEAT (Espejado)"
			};
			importChanged |= ImGui::Combo("Modo Wrap (S/T)", &editTexOpts.wrapMode, wrapModes, IM_ARRAYSIZE(wrapModes));

			importChanged |= ImGui::Checkbox("Flip Horizontal (X)", &editTexOpts.flipX);
			ImGui::SameLine();
			importChanged |= ImGui::Checkbox("Flip Vertical (Y)", &editTexOpts.flipY);

			static const int maxSizes[] = { 256, 512, 1024, 2048, 4096, 8192 };
			static const char* maxSizeNames[] = { "256", "512", "1024", "2048", "4096", "8192" };
			int sizeIndex = 3;
			for (int i = 0; i < IM_ARRAYSIZE(maxSizes); ++i) if (maxSizes[i] == editTexOpts.maxSize) sizeIndex = i;
			if (ImGui::Combo("Tamaño máximo", &sizeIndex, maxSizeNames, IM_ARRAYSIZE(maxSizeNames)))
			{
				editTexOpts.maxSize = maxSizes[sizeIndex];
				importChanged = true;
			}

			ImGui::TextDisabled("Afecta a todos los materiales que usan esta textura.");
			if (importChanged)
			{
				resources->SetTextureImportSettings(assetPath, editTexOpts);
			}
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
			camModified |= ImGui::DragFloat("Tamaño (mitad del alto)", &cam->orthoSize, 0.05f, 0.01f, 1000.0f, "%.2f");
			InspectorUndoGuard("Cámara");
		}
		else
		{
			camModified |= ImGui::SliderFloat("FOV (Grados)", &cam->fov, 10.0f, 120.0f, "%.1f");
			InspectorUndoGuard("Cámara");
		}
		camModified |= ImGui::DragFloat("Near Plane", &cam->nearPlane, 0.01f, 0.01f, 10.0f, "%.2f");
		InspectorUndoGuard("Cámara");
		camModified |= ImGui::DragFloat("Far Plane", &cam->farPlane, 1.0f, 10.0f, 1000.0f, "%.1f");
		InspectorUndoGuard("Cámara");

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
		camModified |= ImGui::Checkbox("Frustum Culling de esta cámara", &cam->frustumCulling);
		InspectorUndoGuard("Cámara");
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
	if (ImGui::BeginCombo("Select ComponentType", selectedComponent))
	{
		static ImGuiTextFilter addComponentFilter;
		if (ImGui::IsWindowAppearing())
		{
			ImGui::SetKeyboardFocusHere();
			addComponentFilter.Clear();
		}
		addComponentFilter.Draw();

		for (int n = 0; n < IM_COUNTOF(components); n++)
		{
			const bool is_selected = (selected_component_idx == n);
			if (addComponentFilter.PassFilter(components[n]))
				if (ImGui::Selectable(components[n], is_selected))
					selected_component_idx = n;
		}
		ImGui::EndCombo();
	}

	if (ImGui::Button("Add Component", ImVec2(ImGui::GetItemRectSize().x, 0.0f)))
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
				auto mat = std::make_unique<MaterialComponent>(selectedGameObject);
				mat->SetColor(glm::vec4(1.0f, 1.0f, 1.0f, 1.0f));
				mat->SetUseTexture(false);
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
				auto mesh = std::make_unique<MeshComponent>(selectedGameObject, ResourceManager::GetBuiltInMeshUID(PrimitiveType::Cube));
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

void ModuleUI::InspectorTransformGuard(GameObject* object, const char* name)
{
	if (ImGui::IsItemActivated()) undo.BeginTransform({ object }, name);
	if (ImGui::IsItemDeactivated()) undo.EndTransform();
}
