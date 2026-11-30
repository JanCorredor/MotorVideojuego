#include "Scene.h"
#include "GameObjects/Components/MeshComponent.h"
#include "GameObjects/Components/CameraComponent.h"
#include "../Render/Primitives/Primitive.h"
#include "../../Utils/PerfTimer.h"

#include <algorithm>
#include <cfloat>
#include <utility>

// Consultas del render (visibilidad) y del picking sobre los objetos activos con malla

namespace
{
	// Preorden con pila; una rama desactivada se salta entera. La pila se reutiliza: sin reservas por frame
	template <typename Visit>
	void ForEachRenderable(const GameObject& root, Visit&& visit)
	{
		static std::vector<GameObject*> stack;
		stack.assign(root.GetChildren().rbegin(), root.GetChildren().rend());
		while (!stack.empty())
		{
			GameObject* node = stack.back();
			stack.pop_back();
			if (!node->IsActive()) continue;
			if (node->HasWorldAABB()) visit(node);
			const std::vector<GameObject*>& children = node->GetChildren();
			stack.insert(stack.end(), children.rbegin(), children.rend());
		}
	}

	// Triángulos en el espacio local de la malla (se transforma el rayo, no los vértices).
	// La dirección local se normaliza para que el test no dependa de la escala; la distancia vuelve a la del mundo.
	bool RayHitsMesh(const Ray& worldRay, const GameObject& object, float& outDistance, int& trianglesTested)
	{
		const MeshComponent* mesh = object.GetComponent<MeshComponent>();
		const Primitive* primitive = mesh ? mesh->GetPrimitive() : nullptr;
		if (primitive == nullptr) return false;

		const glm::mat4 inverseWorld = glm::inverse(object.GetWorldMatrix());
		const glm::vec3 localDirection = glm::vec3(inverseWorld * glm::vec4(worldRay.direction, 0.0f));
		const float localLength = glm::length(localDirection);
		if (localLength < 1e-12f) return false;
		const Ray localRay(glm::vec3(inverseWorld * glm::vec4(worldRay.origin, 1.0f)), localDirection);

		const std::vector<Vertex>& vertices = primitive->GetVertices();
		const std::vector<unsigned int>& indices = primitive->GetIndices();
		const bool indexed = !indices.empty();
		const size_t count = indexed ? indices.size() : vertices.size();

		float closest = FLT_MAX;
		for (size_t i = 0; i + 2 < count; i += 3)
		{
			++trianglesTested;
			const glm::vec3& v0 = vertices[indexed ? indices[i] : i].position;
			const glm::vec3& v1 = vertices[indexed ? indices[i + 1] : i + 1].position;
			const glm::vec3& v2 = vertices[indexed ? indices[i + 2] : i + 2].position;
			float distance = 0.0f;
			if (Intersection::RayTriangle(localRay, v0, v1, v2, distance) && distance < closest) closest = distance;
		}

		if (closest == FLT_MAX) return false;
		outDistance = closest / localLength;
		return true;
	}
}

void Scene::CollectRenderables(std::vector<GameObject*>& outObjects) const
{
	ForEachRenderable(sceneRoot, [&](GameObject* object) { outObjects.push_back(object); });
}

void Scene::CollectVisible(const Frustum& frustum, std::vector<GameObject*>& outObjects, CullingStats* stats) const
{
	CullingStats result;

	// Con el árbol pendiente de reconstruir (lo hace Update) los Static se prueban uno a uno este frame
	const bool useTree = useOctree && !spacePartitioningDirty;
	if (useTree)
	{
		treeVisible.clear();
		OctreeQueryStats query;
		octree.CollectVisible(frustum, treeVisible, &query);
		std::sort(treeVisible.begin(), treeVisible.end()); // para buscarlos al recorrer la escena
		result.treeNodesVisited = query.nodesVisited;
		result.treeObjectsTested = query.objectsTested;
	}

	// Se recorre la escena igualmente: los dinámicos no están en el árbol y así solo sale lo que está activo
	ForEachRenderable(sceneRoot, [&](GameObject* object)
	{
		result.totalMeshObjects++;
		const bool visible = (useTree && object->IsStatic())
			? std::binary_search(treeVisible.begin(), treeVisible.end(), object)
			: frustum.IsVisible(object->GetWorldAABB());
		if (visible)
		{
			outObjects.push_back(object);
			result.visibleObjects++;
		}
		else
		{
			result.culledObjects++;
		}
	});

	if (stats) *stats = result;
}

GameObject* Scene::PickObject(const Ray& ray, float maxDistance, float* outDistance)
{
	PerfTimer timer;
	lastPickStats = PickStats();

	// 1) Candidatos: objetos cuya AABB atraviesa el rayo; los Static, por los nodos del Octree que toca
	const bool useTree = useOctree && !spacePartitioningDirty;
	std::vector<std::pair<float, GameObject*>> treeHits;
	if (useTree)
	{
		OctreeQueryStats query;
		octree.CollectRayHits(ray, treeHits, &query);
		lastPickStats.nodesVisited = query.nodesVisited;
		std::sort(treeHits.begin(), treeHits.end(),
			[](const std::pair<float, GameObject*>& a, const std::pair<float, GameObject*>& b) { return a.second < b.second; });
	}

	std::vector<std::pair<float, GameObject*>> candidates;
	ForEachRenderable(sceneRoot, [&](GameObject* object)
	{
		float distance = 0.0f;
		if (useTree && object->IsStatic())
		{
			const auto it = std::lower_bound(treeHits.begin(), treeHits.end(), object,
				[](const std::pair<float, GameObject*>& hit, const GameObject* target) { return hit.second < target; });
			if (it == treeHits.end() || it->second != object) return;
			distance = it->first;
		}
		else if (!Intersection::RayAABB(ray, object->GetWorldAABB(), distance))
		{
			return;
		}
		if (distance <= maxDistance) candidates.emplace_back(distance, object);
	});
	lastPickStats.candidates = static_cast<int>(candidates.size());

	// 2) Por distancia a su AABB: en cuanto la siguiente AABB empieza más lejos que el mejor impacto, no hay nada más cerca
	std::sort(candidates.begin(), candidates.end(),
		[](const std::pair<float, GameObject*>& a, const std::pair<float, GameObject*>& b) { return a.first < b.first; });

	GameObject* best = nullptr;
	float bestDistance = maxDistance;
	for (const auto& candidate : candidates)
	{
		if (candidate.first > bestDistance) break;

		lastPickStats.meshesTested++;
		float distance = 0.0f;
		if (RayHitsMesh(ray, *candidate.second, distance, lastPickStats.trianglesTested) && distance < bestDistance)
		{
			bestDistance = distance;
			best = candidate.second;
		}
	}

	lastPickStats.milliseconds = timer.ReadMs();
	lastPickRay = ray;
	lastPickRayLength = bestDistance;
	hasLastPickRay = true;
	if (outDistance) *outDistance = best ? bestDistance : 0.0f;
	return best;
}

std::vector<GameObject*> Scene::GetCameras() const
{
	// Preorden por toda la jerarquía (también las ramas desactivadas): el orden de la Hierarchy
	std::vector<GameObject*> cameras;
	std::vector<GameObject*> stack(sceneRoot.GetChildren().rbegin(), sceneRoot.GetChildren().rend());
	while (!stack.empty())
	{
		GameObject* node = stack.back();
		stack.pop_back();
		if (node->GetComponent<CameraComponent>() != nullptr) cameras.push_back(node);
		const std::vector<GameObject*>& children = node->GetChildren();
		stack.insert(stack.end(), children.rbegin(), children.rend());
	}
	return cameras;
}

GameObject* Scene::GetCameraForDisplay(int display) const
{
	const auto renders = [display](const GameObject* object)
	{
		const CameraComponent* camera = object ? object->GetComponent<CameraComponent>() : nullptr;
		return camera && camera->IsActive() && object->IsActiveInHierarchy() && camera->targetDisplay == display;
	};
	if (renders(gameCameraPtr)) return gameCameraPtr;
	for (GameObject* camera : GetCameras())
	{
		if (renders(camera)) return camera;
	}
	return nullptr;
}
