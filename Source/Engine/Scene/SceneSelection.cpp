#include "Scene.h"
#include "../../Utils/Log.h"
#include "../../Utils/PerfTimer.h"

#include <algorithm>

#ifdef _DEBUG
#include <tracy/Tracy.hpp>
#endif

// Selección de la escena y pertenencia de los GameObjects

bool Scene::OwnsObject(const GameObject* object) const
{
	if (!object || object == &sceneRoot) return false;

	// Los objetos encolados para destruirse ya han salido del mapa
	const auto it = objectsByUID.find((uint64_t)object->GetUUID());
	return it != objectsByUID.end() && it->second == object;
}

GameObject* Scene::FindByUID(uint64_t uid) const
{
	if (uid == 0) return nullptr;
	const auto it = objectsByUID.find(uid);
	return it != objectsByUID.end() ? it->second : nullptr;
}

bool Scene::IsInSelectedHierarchy(const GameObject* object) const
{
	if (selection.empty()) return false;
	for (const GameObject* node = object; node != nullptr; node = node->GetParent())
	{
		if (IsSelected(node)) return true;
	}
	return false;
}

void Scene::Select(GameObject* object)
{
	#ifdef _DEBUG
		ZoneScoped;
	#endif
	const bool valid = OwnsObject(object);
	if (!valid && selection.empty()) return;

	selection.clear();
	selectionSet.clear();
	selected = nullptr;
	if (valid)
	{
		selection.push_back(object);
		selectionSet.insert(object);
		selected = object;
	}
	// Sube aunque se repita el mismo objeto: la Hierarchy vuelve a desplegarse hasta él
	selectionRevision++;
}

void Scene::AddToSelection(GameObject* object)
{
	if (!OwnsObject(object)) return;
	if (selectionSet.insert(object).second) selection.push_back(object);
	selected = object;
	selectionRevision++;
}

void Scene::RemoveFromSelection(GameObject* object)
{
	if (selectionSet.erase(object) == 0) return;
	selection.erase(std::remove(selection.begin(), selection.end(), object), selection.end());
	if (selected == object) selected = selection.empty() ? nullptr : selection.back();
	selectionRevision++;
}

void Scene::ToggleSelection(GameObject* object)
{
	if (IsSelected(object)) RemoveFromSelection(object);
	else AddToSelection(object);
}

void Scene::SetSelection(const std::vector<GameObject*>& objects, GameObject* active)
{
	selection.clear();
	selectionSet.clear();
	for (GameObject* object : objects)
	{
		if (OwnsObject(object) && selectionSet.insert(object).second) selection.push_back(object);
	}
	selected = (active != nullptr && IsSelected(active)) ? active : (selection.empty() ? nullptr : selection.back());
	selectionRevision++;
}

void Scene::SelectAll()
{
	std::vector<GameObject*> all;
	all.reserve(sceneEntities.size());
	for (const std::unique_ptr<GameObject>& entity : sceneEntities)
	{
		if (OwnsObject(entity.get())) all.push_back(entity.get());
	}
	SetSelection(all, selected);
}

std::vector<GameObject*> Scene::GetTopLevelSelection() const
{
	std::vector<GameObject*> result;
	result.reserve(selection.size());
	for (GameObject* object : selection)
	{
		bool hasSelectedAncestor = false;
		for (const GameObject* node = object->GetParent(); node != nullptr; node = node->GetParent())
		{
			if (IsSelected(node))
			{
				hasSelectedAncestor = true;
				break;
			}
		}
		if (!hasSelectedAncestor) result.push_back(object);
	}
	return result;
}

std::vector<uint64_t> Scene::GetSelectionUIDs() const
{
	std::vector<uint64_t> uids;
	uids.reserve(selection.size());
	for (const GameObject* object : selection) uids.push_back((uint64_t)object->GetUUID());
	return uids;
}

void Scene::SelectByUIDs(const std::vector<uint64_t>& uids, uint64_t activeUID)
{
	std::vector<GameObject*> objects;
	objects.reserve(uids.size());
	for (uint64_t uid : uids)
	{
		if (GameObject* object = FindByUID(uid)) objects.push_back(object);
	}
	SetSelection(objects, FindByUID(activeUID));
}

std::vector<GameObject*> Scene::DuplicateSelection()
{
	#ifdef _DEBUG
		ZoneScoped;
	#endif
	PerfTimer timer;
	const size_t countBefore = sceneEntities.size();
	const std::vector<GameObject*> originals = GetTopLevelSelection();
	std::vector<GameObject*> copies;
	copies.reserve(originals.size());
	GameObject* activeCopy = nullptr;
	const GameObject* firstOriginal = nullptr;
	for (GameObject* original : originals)
	{
		// Sin tocar la selección por el camino: 'selected' sigue siendo el original activo
		GameObject* copy = DuplicateHierarchy(original, nullptr);
		if (!copy) continue;
		if (copies.empty()) firstOriginal = original;
		copies.push_back(copy);
		if (original == selected) activeCopy = copy;
	}
	if (copies.empty()) return copies;

	SetSelection(copies, activeCopy);
	// Un solo LOG por acción: uno por objeto llenaba la Console al duplicar cientos
	if (copies.size() == 1)
	{
		LOG("[Scene] GameObject '%.64s' duplicado como '%.64s' (%zu GameObjects) en %.2f ms (Total entidades: %zu)",
			firstOriginal->GetName().c_str(), copies.front()->GetName().c_str(), sceneEntities.size() - countBefore,
			timer.ReadMs(), sceneEntities.size());
	}
	else
	{
		LOG("[Scene] %zu objetos duplicados (%zu GameObjects) en %.2f ms (Total entidades: %zu)",
			copies.size(), sceneEntities.size() - countBefore, timer.ReadMs(), sceneEntities.size());
	}
	return copies;
}

void Scene::DestroySelection()
{
#ifdef _DEBUG
	ZoneScoped;
#endif
	PerfTimer timer;
	const std::vector<GameObject*> targets = GetTopLevelSelection();
	if (targets.empty()) return;

	// Todo lo seleccionado cuelga de algún objetivo: la selección se vacía de una vez y no objeto a objeto
	ClearSelection();

	std::vector<GameObject*> marked;
	marked.reserve(targets.size());
	size_t destroyed = 0;
	for (GameObject* target : targets)
	{
		const size_t count = MarkHierarchyForDestruction(target);
		if (count == 0) continue;
		destroyed += count;
		marked.push_back(target);
	}
	if (marked.empty()) return;

	// Se sueltan de su padre en lote: una pasada por los hijos de cada padre y no una por objetivo.
	// Tras la primera, los demás objetivos del mismo padre ya no lo tienen y se saltan
	const GameObject* firstTarget = marked.front(); // su memoria sigue viva hasta ProcessPendingDestructions
	std::sort(marked.begin(), marked.end());
	for (GameObject* target : marked)
	{
		if (GameObject* parent = target->GetParent()) parent->RemoveChildren(marked);
	}

	MarkSceneDirty();
	if (marked.size() == 1)
	{
		LOG("[Scene] GameObject '%.64s' y %zu descendiente(s) marcados para eliminación segura (%.2f ms)",
			firstTarget->GetName().c_str(), destroyed - 1, timer.ReadMs());
	}
	else
	{
		LOG("[Scene] %zu objetos (%zu GameObjects con sus descendientes) marcados para eliminación segura (%.2f ms)",
			marked.size(), destroyed, timer.ReadMs());
	}
}
