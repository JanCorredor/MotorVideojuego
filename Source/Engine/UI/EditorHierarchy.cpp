// Ventana Hierarchy del editor
#include "ModuleUI.h"
#include "EditorIcons.h"
#include "EditorDragDrop.h"
#include "EditorWidgets.h"
#include "../Engine.h"
#include "../Render/Primitives/GeometryGenerator.h"
#include "../Scene/Scene.h"
#include "../Scene/GameObjects/GameObject.h"
#include "../Scene/GameObjects/Components/MeshComponent.h"
#include "../Scene/GameObjects/Components/CameraComponent.h"
#include "../FileSystem/FileSystem.h"
#include "../ResourceManagement/Importers/ImporterManager.h"
#include "../../Utils/Log.h"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <string>
#include <vector>

#ifdef _DEBUG
	#include <tracy/Tracy.hpp>
#endif

using EditorDragDrop::ComponentDragPayload;
using EditorWidgets::GetComponentTypeName;
using EditorWidgets::FlatButton;
using EditorWidgets::IconTooltip;

namespace
{
	// Icono según lo que es el objeto: cámara, grupo o modelo (sin malla y con hijos), vacío o malla
	void GetObjectIcon(const GameObject* node, const char*& icon, ImVec4& color)
	{
		icon = ICON_FA_CUBE;
		color = ImVec4(0.75f, 0.75f, 0.75f, 1.0f);
		if (node->GetComponent<CameraComponent>() != nullptr)
		{
			icon = ICON_FA_VIDEO;
			color = EditorPalette::ICON_CAMERA;
		}
		else if (node->GetComponent<MeshComponent>() == nullptr && !node->GetChildren().empty())
		{
			icon = ICON_FA_CUBES;
			color = ImVec4(0.55f, 0.75f, 0.95f, 1.0f);
		}
		else if (node->GetComponent<MeshComponent>() == nullptr)
		{
			color = ImVec4(0.60f, 0.60f, 0.60f, 1.0f);
		}
	}
}

void ModuleUI::DrawHierarchyPanel()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	if (!showHierarchy) return;

	if (ImGui::Begin(EditorWindows::HIERARCHY, &showHierarchy))
	{
		if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
		{
			sceneOrHierarchyFocused = true;
			hierarchyFocused = true;
		}

		Scene* scene = Engine::GetInstance().scene.get();
		GameObject* selected = scene ? scene->GetSelected() : nullptr;

		// Barra: crear (+) y buscador
		if (FlatButton(ICON_FA_PLUS " " ICON_FA_CARET_DOWN "##HierarchyCreate")) ImGui::OpenPopup("HierarchyCreatePopup");
		IconTooltip("Crear un GameObject");
		if (ImGui::BeginPopup("HierarchyCreatePopup"))
		{
			DrawCreateMenuItems(nullptr);
			ImGui::EndPopup();
		}
		ImGui::SameLine();
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##HierarchySearch", ICON_FA_MAGNIFYING_GLASS " Buscar", hierarchySearch, sizeof(hierarchySearch));
		ImGui::SetItemTooltip("Sin distinguir mayúsculas. Varias palabras separadas por comas; \"-texto\" excluye.");
		ImGui::Separator();
		// Mismo formato que el filtro de Add Component: "casa,-ventana"
		const ImGuiTextFilter searchFilter(hierarchySearch);

		if (scene)
		{
			// Shift + clic usa el orden de filas del frame anterior (el actual aún se está dibujando)
			previousHierarchyRows.swap(hierarchyRows);
			hierarchyRows.clear();

			const uint64_t currentSelectionRev = scene->GetSelectionRevision();
			if (currentSelectionRev != lastHierarchySelectionRevision)
			{
				lastHierarchySelectionRevision = currentSelectionRev;
				expandToSelectedInHierarchy = (selected != nullptr);
				scrollToSelectedInHierarchy = (selected != nullptr);
			}

			GameObject* root = scene->GetRoot();
			const bool searching = searchFilter.IsActive();

			// Abrir / cerrar de las flechas y desplegar hasta el seleccionado: se aplican al conjunto de abiertos
			// (única fuente de verdad) antes de aplanar, así valen también para filas fuera de la vista
			for (const auto& [pendingUID, pendingOpen] : pendingOpenState)
			{
				if (pendingOpen) openHierarchyNodes.insert(pendingUID);
				else openHierarchyNodes.erase(pendingUID);
			}
			pendingOpenState.clear();
			if (root && expandToSelectedInHierarchy && selected != nullptr && !searching)
			{
				for (const GameObject* ancestor = selected->GetParent(); ancestor && ancestor != root; ancestor = ancestor->GetParent())
					openHierarchyNodes.insert((uint64_t)ancestor->GetUUID());
			}

			// Aplanado barato de las filas visibles (pila y vectores reutilizados entre frames)
			hierarchyFlat.clear();
			hierarchyStack.clear();
			int selectedRow = -1, renamingRow = -1, clickRow = -1;
			if (root)
			{
				const std::vector<GameObject*>& top = root->GetChildren();
				for (size_t i = top.size(); i > 0; --i)
				{
					if (top[i - 1] && (searching || top[i - 1]->GetParent() == root)) hierarchyStack.push_back({ top[i - 1], 0 });
				}
			}
			while (!hierarchyStack.empty())
			{
				const auto [node, depth] = hierarchyStack.back();
				hierarchyStack.pop_back();

				const std::vector<GameObject*>& children = node->GetChildren();
				const uint64_t uid = (uint64_t)node->GetUUID();
				// En la búsqueda la lista es plana: todo son hojas
				const bool hasChildren = !searching && !children.empty();
				const bool open = hasChildren && openHierarchyNodes.count(uid) > 0;

				if (!searching || searchFilter.PassFilter(node->GetName().c_str()))
				{
					const int row = (int)hierarchyFlat.size();
					if (node == selected) selectedRow = row;
					if (uid == renamingUID) renamingRow = row;
					if (uid == pendingHierarchyClickUID) clickRow = row;
					hierarchyFlat.push_back({ node, depth, hasChildren, open });
					hierarchyRows.push_back(uid);
				}

				if (searching || open)
				{
					const int childDepth = searching ? 0 : depth + 1;
					for (size_t i = children.size(); i > 0; --i)
					{
						GameObject* child = children[i - 1];
						if (child && (searching || child->GetParent() == node)) hierarchyStack.push_back({ child, childDepth });
					}
				}
			}

			// Solo se dibujan las filas visibles; las que necesitan seguir vivas (seleccionada al hacer scroll,
			// renombrando o con clic pendiente) se fuerzan
			ImGuiListClipper clipper;
			clipper.Begin((int)hierarchyFlat.size());
			if (scrollToSelectedInHierarchy && selectedRow >= 0) clipper.IncludeItemByIndex(selectedRow);
			if (renamingRow >= 0) clipper.IncludeItemByIndex(renamingRow);
			if (clickRow >= 0) clipper.IncludeItemByIndex(clickRow);
			while (clipper.Step())
			{
				for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
				{
					const HierarchyFlatRow& row = hierarchyFlat[i];
					DrawHierarchyNode(row.node, selected, row.hasChildren, row.open, row.depth);
				}
			}

			// A14: los desplegados de objetos borrados se purgan solo cuando el conjunto crece mucho
			if (openHierarchyNodes.size() > hierarchyPruneThreshold)
			{
				for (auto it = openHierarchyNodes.begin(); it != openHierarchyNodes.end();)
				{
					if (scene->FindByUID(*it) == nullptr) it = openHierarchyNodes.erase(it);
					else ++it;
				}
				hierarchyPruneThreshold = std::max<size_t>(256, openHierarchyNodes.size() * 2);
			}

			expandToSelectedInHierarchy = false;
			scrollToSelectedInHierarchy = false;
		}

		// Zona vacía inferior: soltar aquí reemparenta al nodo raíz de la escena
		ImVec2 avail = ImGui::GetContentRegionAvail();
		{
			ImGui::InvisibleButton("##HierarchyEmpty", ImVec2(std::max(avail.x, 1.0f), std::max(avail.y, 40.0f)));
			if (scene && ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift)
			{
				scene->ClearSelection();
				CommitRename();
			}
			if (ImGui::BeginPopupContextItem("HierarchyEmptyContext"))
			{
				DrawCreateMenuItems(nullptr);
				ImGui::EndPopup();
			}
			if (ImGui::BeginDragDropTarget())
			{
				if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("HIERARCHY_GAMEOBJECT"))
				{
					GameObject* droppedNode = (scene && payload->DataSize == sizeof(uint64_t)) ? scene->FindByUID(*(const uint64_t*)payload->Data) : nullptr;
					if (droppedNode)
					{
						undo.RecordSnapshot("Quitar padre");
						for (GameObject* object : DraggedHierarchyObjects(droppedNode, true)) object->SetParent(scene->GetRoot());
					}
				}
				if (const ImGuiPayload* modelPayload = ImGui::AcceptDragDropPayload(EditorDragDrop::ASSET_MODEL))
				{
					const EditorDragDrop::AssetPayload asset = EditorDragDrop::ReadAssetPayload(modelPayload->Data, modelPayload->DataSize);
					if (scene)
					{
						undo.RecordSnapshot("Instanciar modelo");
						if (GameObject* instance = scene->InstantiateModel(asset.uid)) scene->Select(instance);
					}
				}
				ImGui::EndDragDropTarget();
			}
		}

		HandleHierarchyKeyboard();
	}
	ImGui::End();
}

// Dibuja una fila ya aplanada: 'isOpen' manda sobre el estado de ImGui y 'depth' pone la sangría (sin TreePush)
bool ModuleUI::DrawHierarchyNode(GameObject* node, GameObject* selected, bool hasChildren, bool isOpen, int depth)
{
	if (!node) return false;

	Scene* currentScene = Engine::GetInstance().scene.get();
	const float rowIndent = (float)depth * ImGui::GetStyle().IndentSpacing;
	if (depth > 0) ImGui::Indent(rowIndent);

	ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_NoTreePushOnOpen;
	if (currentScene && currentScene->IsSelected(node))
	{
		flags |= ImGuiTreeNodeFlags_Selected;
	}

	if (!hasChildren)
	{
		flags |= ImGuiTreeNodeFlags_Leaf;
	}

	// La fila se crea sin texto y el icono + nombre se pintan encima (el último item sigue siendo la fila)
	const uint64_t uid = (uint64_t)node->GetUUID();
	if (hasChildren) ImGui::SetNextItemOpen(isOpen, ImGuiCond_Always);
	const ImVec2 rowPos = ImGui::GetCursorScreenPos();
	// El ID es el UID y no el puntero: deshacer recrea los objetos y así no se pliegan
	bool nodeOpen = ImGui::TreeNodeEx((void*)(uintptr_t)uid, flags, "%s", "");
	// Un clic en la flecha ya lo ha cambiado: se anota para aplanar el siguiente frame
	if (hasChildren)
	{
		if (nodeOpen) openHierarchyNodes.insert(uid);
		else openHierarchyNodes.erase(uid);
	}
	const bool renaming = (renamingUID == uid);

	const char* icon = ICON_FA_CUBE;
	ImVec4 iconColor;
	GetObjectIcon(node, icon, iconColor);
	ImVec4 nameColor = ImGui::GetStyleColorVec4(ImGuiCol_Text);
	if (!node->IsActive())
	{
		nameColor = ImVec4(0.5f, 0.5f, 0.5f, 1.0f);
		iconColor = ImVec4(iconColor.x * 0.6f, iconColor.y * 0.6f, iconColor.z * 0.6f, 1.0f);
	}
	const ImVec2 labelPos(rowPos.x + ImGui::GetTreeNodeToLabelSpacing(), rowPos.y + ImGui::GetStyle().FramePadding.y);
	EditorIcons::DrawIconLabel(labelPos, icon, iconColor, renaming ? "" : node->GetName().c_str(), nameColor);

	// Si acabamos de seleccionar este objeto (por ejemplo haciendo clic en él en la vista 3D Scene), asegurar que sea visible en Hierarchy
	if (scrollToSelectedInHierarchy && selected == node)
	{
		if (!ImGui::IsItemVisible())
		{
			ImGui::SetScrollHereY(0.5f);
		}
		scrollToSelectedInHierarchy = false;
	}

	// 1. Selección con clic izquierdo (si no se ha pulsado únicamente la flecha para plegar/desplegar).
	// Un clic sin modificadores sobre una fila ya seleccionada entre varias se decide al soltar: así se puede arrastrar
	// toda la selección; si no se arrastró, queda solo esa fila
	Scene* rowScene = Engine::GetInstance().scene.get();
	const ImGuiIO& rowIO = ImGui::GetIO();
	bool selectRow = false;
	if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
	{
		const bool keepForDrag = rowScene && !rowIO.KeyCtrl && !rowIO.KeyShift && rowScene->IsSelected(node) && rowScene->GetSelection().size() > 1;
		if (keepForDrag) pendingHierarchyClickUID = uid;
		else selectRow = true;
	}
	if (pendingHierarchyClickUID == uid && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
	{
		const float threshold = rowIO.MouseDragThreshold;
		selectRow = rowIO.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < threshold * threshold;
		pendingHierarchyClickUID = 0;
	}
	if (selectRow)
	{
		if (Engine::GetInstance().scene)
		{
			HierarchyRowClicked(node);
			lastHierarchySelectionRevision = Engine::GetInstance().scene->GetSelectionRevision();
			expandToSelectedInHierarchy = false;
			scrollToSelectedInHierarchy = false;
		}
		if (renamingUID != 0 && renamingUID != uid) CommitRename();
	}
	// Doble clic: encuadrar en la vista Scene (desplegar es la flecha)
	if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
	{
		if (Scene* scene = Engine::GetInstance().scene.get())
		{
			if (!scene->IsSelected(node)) scene->Select(node);
			GameObject* cameraObject = scene->GetEditorCameraObject();
			if (CameraComponent* camera = cameraObject ? cameraObject->GetComponent<CameraComponent>() : nullptr) camera->FrameSelection();
		}
	}

	// 2. Drag & Drop: Origen de arrastre
	if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None))
	{
		// Se lleva el UID y no el puntero: si el objeto se borra o se deshace durante el arrastre no hay uso tras liberar
		ImGui::SetDragDropPayload("HIERARCHY_GAMEOBJECT", &uid, sizeof(uint64_t));
		const size_t draggedCount = DraggedHierarchyObjects(node, false).size();
		if (draggedCount > 1) ImGui::Text("Mover %zu objetos", draggedCount);
		else ImGui::Text("Mover '%s'", node->GetName().c_str());
		ImGui::EndDragDropSource();
	}

	// 3. Drag & Drop: Destino de soltado (reemparentar, reordenar entre hermanos o copiar componente)
	if (ImGui::BeginDragDropTarget())
	{
		// Cuarto superior / inferior de la fila = antes / después de 'node'; centro = hijo de 'node'.
		// Abajo de un nodo desplegado con hijos se trata como centro, para no confundirlo con su primer hijo.
		const ImVec2 rowMin = ImGui::GetItemRectMin();
		const ImVec2 rowMax = ImGui::GetItemRectMax();
		const float rowHeight = rowMax.y - rowMin.y;
		const float mouseY = ImGui::GetMousePos().y;
		int dropZone = 0;
		if (hierarchySearch[0] != '\0') dropZone = 0; // en la lista plana de búsqueda solo se puede hacer hijo
		else if (mouseY < rowMin.y + rowHeight * 0.25f) dropZone = -1;
		else if (mouseY > rowMax.y - rowHeight * 0.25f && !(nodeOpen && hasChildren)) dropZone = 1;

		ImGuiDragDropFlags dropFlags = ImGuiDragDropFlags_AcceptBeforeDelivery;
		if (dropZone != 0) dropFlags |= ImGuiDragDropFlags_AcceptNoDrawDefaultRect;
		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("HIERARCHY_GAMEOBJECT", dropFlags))
		{
			GameObject* droppedNode = (currentScene && payload->DataSize == sizeof(uint64_t)) ? currentScene->FindByUID(*(const uint64_t*)payload->Data) : nullptr;
			// Solo se ordena al soltar; mientras se arrastra basta con saber cuáles y cuántos son
			const std::vector<GameObject*> moved = droppedNode ? DraggedHierarchyObjects(droppedNode, payload->IsDelivery()) : std::vector<GameObject*>();
			bool validDrop = !moved.empty();
			for (const GameObject* object : moved) validDrop = validDrop && object != node && !node->IsDescendantOf(object);

			if (validDrop && dropZone != 0)
			{
				const float lineY = (dropZone < 0) ? rowMin.y : rowMax.y;
				ImGui::GetWindowDrawList()->AddLine(ImVec2(rowMin.x, lineY), ImVec2(rowMax.x, lineY), ImGui::GetColorU32(ImGuiCol_DragDropTarget), 2.0f);
			}

			if (validDrop && payload->IsDelivery())
			{
				undo.RecordSnapshot(dropZone == 0 ? "Reparentar" : "Reordenar");
				if (dropZone == 0)
				{
					for (GameObject* object : moved) object->SetParent(node);
				}
				else
				{
					// Cada uno va justo detrás del anterior, conservando el orden de las filas
					const GameObject* anchor = node;
					int side = dropZone;
					for (GameObject* object : moved)
					{
						if (!object->SetParent(node->GetParent())) continue;
						// Al sacarlo de su posición, los hermanos que tenía detrás suben un puesto
						const int droppedIndex = object->GetSiblingIndex();
						int insertIndex = anchor->GetSiblingIndex() + (side > 0 ? 1 : 0);
						if (droppedIndex < insertIndex) insertIndex -= 1;
						object->SetSiblingIndex(insertIndex);
						anchor = object;
						side = 1;
					}
				}
			}
		}
		if (const ImGuiPayload* modelPayload = ImGui::AcceptDragDropPayload(EditorDragDrop::ASSET_MODEL))
		{
			const EditorDragDrop::AssetPayload asset = EditorDragDrop::ReadAssetPayload(modelPayload->Data, modelPayload->DataSize);
			if (Scene* scene = Engine::GetInstance().scene.get())
			{
				undo.RecordSnapshot("Instanciar modelo");
				GameObject* parent = (dropZone == 0) ? node : node->GetParent();
				if (GameObject* instance = scene->InstantiateModel(asset.uid, parent)) scene->Select(instance);
			}
		}
		if (const ImGuiPayload* texturePayload = ImGui::AcceptDragDropPayload(EditorDragDrop::ASSET_TEXTURE))
		{
			const EditorDragDrop::AssetPayload asset = EditorDragDrop::ReadAssetPayload(texturePayload->Data, texturePayload->DataSize);
			undo.RecordSnapshot("Asignar textura");
			if (ImporterManager::AssignTextureToHierarchy(asset.uid, node))
			{
				if (Scene* scene = Engine::GetInstance().scene.get()) scene->MarkSceneDirty();
			}
		}
		if (const ImGuiPayload* compPayload = ImGui::AcceptDragDropPayload("INSPECTOR_COMPONENT"))
		{
			const ComponentDragPayload* data = (compPayload->DataSize == sizeof(ComponentDragPayload)) ? static_cast<const ComponentDragPayload*>(compPayload->Data) : nullptr;
			GameObject* sourceObject = (data && currentScene) ? currentScene->FindByUID(data->sourceUID) : nullptr;
			if (sourceObject)
			{
				const Component* srcComp = sourceObject->GetComponentByType(data->type);
				if (srcComp)
				{
					undo.RecordSnapshot("Copiar componente");
					node->AddComponent(srcComp->Clone(node));
					LOG("[UI] Componente '%s' copiado a '%s'", GetComponentTypeName(data->type), node->GetName().c_str());
				}
			}
		}
		ImGui::EndDragDropTarget();
	}

	// 4. Menú contextual con clic derecho
	if (ImGui::BeginPopupContextItem())
	{
		Scene* scene = Engine::GetInstance().scene.get();

		if (ImGui::MenuItem("Rename", "F2")) BeginRename(node);
		ImGui::Separator();
		if (ImGui::MenuItem("Create Empty Child"))
		{
			if (scene)
			{
				undo.RecordSnapshot("Crear Empty");
				GameObject* child = scene->CreateEmptyGameObject(node);
				scene->SetSelected(child);
			}
		}
		// Click Izquierdo en un objeto
		if (ImGui::BeginMenu("Create Primitive Child"))
		{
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
						GameObject* child = scene->CreatePrimitive(type, node);
						scene->SetSelected(child);
					}
				}
			}
			ImGui::EndMenu();
		}

		// Sobre un objeto seleccionado actúan sobre toda la selección; si no, solo sobre él
		if (ImGui::MenuItem("Duplicate", "Ctrl+D"))
		{
			if (scene)
			{
				undo.RecordSnapshot("Duplicar");
				if (scene->IsSelected(node)) scene->DuplicateSelection();
				else scene->DuplicateGameObject(node);
			}
		}

		if (copiedComponent != nullptr && ImGui::MenuItem("Paste Component"))
		{
			undo.RecordSnapshot("Pegar componente");
			node->AddComponent(copiedComponent->Clone(node));
			LOG("[UI] Componente '%s' pegado en '%s'", GetComponentTypeName(copiedComponent->GetType()), node->GetName().c_str());
		}

		ImGui::Separator();

		if (ImGui::MenuItem("Delete", "Supr"))
		{
			if (scene)
			{
				undo.RecordSnapshot("Borrar");
				if (scene->IsSelected(node)) scene->DestroySelection();
				else scene->DestroyGameObject(node);
			}
		}

		ImGui::EndPopup();
	}

	// Renombrar en la propia fila: Enter o perder el foco aceptan, Escape cancela
	if (renaming)
	{
		const ImVec2 rowMin = ImGui::GetItemRectMin();
		const ImVec2 rowMax = ImGui::GetItemRectMax();
		const float fontSize = ImGui::GetFontSize();
		const float textX = labelPos.x + (float)(int)(fontSize * 1.25f) + (float)(int)(fontSize * 0.30f) - 2.0f;
		const ImVec2 cursorAfter = ImGui::GetCursorScreenPos();
		ImGui::SetCursorScreenPos(ImVec2(textX, rowMin.y));
		ImGui::SetNextItemWidth(std::max(rowMax.x - textX - 4.0f, 60.0f));
		if (renameFocusPending)
		{
			ImGui::SetKeyboardFocusHere();
			renameFocusPending = false;
		}
		const bool enter = ImGui::InputText("##Rename", renameBuffer, sizeof(renameBuffer), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
		const bool cancel = ImGui::IsItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape);
		const bool deactivated = ImGui::IsItemDeactivated();
		if (cancel)
		{
			renamingUID = 0;
		}
		else if (enter || deactivated)
		{
			CommitRename();
		}
		ImGui::SetCursorScreenPos(cursorAfter);
		ImGui::Dummy(ImVec2(0.0f, 0.0f));
	}

	if (depth > 0) ImGui::Unindent(rowIndent);
	return nodeOpen;
}

void ModuleUI::HierarchyRowClicked(GameObject* node)
{
	Scene* scene = Engine::GetInstance().scene.get();
	if (!scene || !node) return;

	const ImGuiIO& io = ImGui::GetIO();
	const uint64_t uid = (uint64_t)node->GetUUID();

	if (io.KeyShift)
	{
		// Rango entre el ancla (último clic sin Shift) y esta fila; con Ctrl se suma a la selección
		const auto anchorIt = std::find(previousHierarchyRows.begin(), previousHierarchyRows.end(), hierarchyRangeAnchorUID);
		const auto nodeIt = std::find(previousHierarchyRows.begin(), previousHierarchyRows.end(), uid);
		if (anchorIt != previousHierarchyRows.end() && nodeIt != previousHierarchyRows.end())
		{
			std::vector<GameObject*> range;
			if (io.KeyCtrl) range = scene->GetSelection();
			for (auto it = std::min(anchorIt, nodeIt); it <= std::max(anchorIt, nodeIt); ++it)
			{
				if (GameObject* object = scene->FindByUID(*it)) range.push_back(object);
			}
			scene->SetSelection(range, node);
			return;
		}
	}

	if (io.KeyCtrl) scene->ToggleSelection(node);
	else scene->Select(node);
	hierarchyRangeAnchorUID = uid;
}

void ModuleUI::DrawCreateMenuItems(GameObject* parent)
{
	Scene* scene = Engine::GetInstance().scene.get();
	if (scene == nullptr) return;

	GameObject* created = nullptr;
	if (ImGui::MenuItem("Create Empty"))
	{
		undo.RecordSnapshot("Crear Empty");
		created = scene->CreateEmptyGameObject(parent);
	}
	if (ImGui::MenuItem("Camera"))
	{
		undo.RecordSnapshot("Crear Camera");
		created = scene->CreateCamera(parent);
	}
	if (ImGui::BeginMenu("3D Object"))
	{
		const PrimitiveType types[] = { PrimitiveType::Cube, PrimitiveType::Sphere, PrimitiveType::Plane, PrimitiveType::Cylinder, PrimitiveType::Pyramid };
		for (PrimitiveType type : types)
		{
			if (ImGui::MenuItem(GeometryGenerator::GetName(type)))
			{
				undo.RecordSnapshot(std::string("Crear ") + GeometryGenerator::GetName(type));
				created = scene->CreatePrimitive(type, parent);
			}
		}
		ImGui::EndMenu();
	}
	if (created != nullptr) scene->SetSelected(created);
}

void ModuleUI::BeginRename(GameObject* object)
{
	if (object == nullptr) return;
	renamingUID = (uint64_t)object->GetUUID();
	strncpy_s(renameBuffer, sizeof(renameBuffer), object->GetName().c_str(), _TRUNCATE);
	renameFocusPending = true;
	showHierarchy = true;
}

// Lo que se arrastra en la Hierarchy: toda la selección (sin los que ya van dentro de otro seleccionado) si la fila
// arrastrada está seleccionada; si no, solo esa fila. En el orden en que se ven las filas
std::vector<GameObject*> ModuleUI::DraggedHierarchyObjects(GameObject* dropped, bool sortRows) const
{
	Scene* scene = Engine::GetInstance().scene.get();
	if (scene == nullptr || dropped == nullptr || !scene->IsSelected(dropped) || scene->GetSelection().size() < 2) return { dropped };

	if (!sortRows) return scene->GetTopLevelSelection();

	// UID -> fila, una vez por frame (previousHierarchyRows no cambia mientras se dibuja el panel)
	const int frame = ImGui::GetFrameCount();
	if (hierarchyRowIndexFrame != frame)
	{
		hierarchyRowIndex.clear();
		hierarchyRowIndex.reserve(previousHierarchyRows.size());
		for (size_t i = 0; i < previousHierarchyRows.size(); ++i) hierarchyRowIndex.emplace(previousHierarchyRows[i], i);
		hierarchyRowIndexFrame = frame;
	}

	const std::vector<GameObject*> topLevel = scene->GetTopLevelSelection();
	std::vector<std::pair<size_t, GameObject*>> keyed;
	keyed.reserve(topLevel.size());
	for (GameObject* object : topLevel)
	{
		const auto it = hierarchyRowIndex.find((uint64_t)object->GetUUID());
		keyed.emplace_back(it != hierarchyRowIndex.end() ? it->second : previousHierarchyRows.size(), object);
	}
	std::stable_sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

	std::vector<GameObject*> objects;
	objects.reserve(keyed.size());
	for (const auto& entry : keyed) objects.push_back(entry.second);
	return objects;
}

// Aplica el nombre escrito (Enter, perder el foco o clic en otra fila) y termina el renombrado
void ModuleUI::CommitRename()
{
	if (renamingUID == 0) return;
	Scene* scene = Engine::GetInstance().scene.get();
	GameObject* object = scene ? scene->FindByUID(renamingUID) : nullptr;
	if (object && renameBuffer[0] != '\0' && object->GetName() != renameBuffer)
	{
		undo.RecordSnapshot("Renombrar");
		object->SetName(renameBuffer);
	}
	renamingUID = 0;
}

// Flechas: arriba / abajo cambian de fila (Shift amplía); derecha despliega o baja al primer hijo; izquierda pliega o
// sube al padre. F2 renombra el objeto activo
void ModuleUI::HandleHierarchyKeyboard()
{
	if (!hierarchyFocused || ImGui::GetIO().WantTextInput || renamingUID != 0) return;
	Scene* scene = Engine::GetInstance().scene.get();
	if (scene == nullptr) return;

	GameObject* active = scene->GetSelected();
	if (active != nullptr && ImGui::IsKeyPressed(ImGuiKey_F2, false))
	{
		BeginRename(active);
		return;
	}

	const std::vector<uint64_t>& rows = hierarchyRows;
	if (rows.empty()) return;

	int index = -1;
	if (active != nullptr)
	{
		const uint64_t activeUID = (uint64_t)active->GetUUID();
		for (int i = 0; i < (int)rows.size(); ++i)
		{
			if (rows[i] == activeUID) { index = i; break; }
		}
	}

	const auto selectRow = [&](int row)
	{
		row = std::clamp(row, 0, (int)rows.size() - 1);
		GameObject* target = scene->FindByUID(rows[row]);
		if (target == nullptr) return;
		if (ImGui::GetIO().KeyShift && active) scene->AddToSelection(target);
		else
		{
			scene->Select(target);
			hierarchyRangeAnchorUID = rows[row];
		}
	};

	if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) selectRow(index < 0 ? 0 : index + 1);
	if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) selectRow(index < 0 ? 0 : index - 1);
	if (active == nullptr) return;

	GameObject* parent = active->GetParent();
	const bool hasParent = parent != nullptr && parent != scene->GetRoot();
	if (!active->GetChildren().empty() && hierarchySearch[0] == '\0')
	{
		const uint64_t uid = (uint64_t)active->GetUUID();
		const bool isOpen = openHierarchyNodes.count(uid) > 0;
		if (ImGui::IsKeyPressed(ImGuiKey_RightArrow))
		{
			if (!isOpen) pendingOpenState[uid] = true;
			else scene->Select(active->GetChildren().front());
		}
		if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow))
		{
			if (isOpen) pendingOpenState[uid] = false;
			else if (hasParent) scene->Select(parent);
		}
	}
	else if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) && hasParent)
	{
		scene->Select(parent);
	}
}

